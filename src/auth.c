/*
 * auth.c — nomes, senhas (Argon2i/PHC), índice users.json, cadastro, login com limitação de
 * tentativas, sessões e cookies. Contratos em auth.h; decisões em
 * specs/002-storage-auth/research.md (R6–R10, R14).
 */
#include "auth.h"

#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "monocypher.h"

#define SALT_LEN 16
#define HASH_LEN 32
#define TOKEN_LEN 32
#define SESSION_BUCKETS 1024
#define PHC_M_MAX 262144u
#define PHC_T_MAX 10u
#define PHC_SALT_MIN 8
#define PHC_SALT_MAX 64
#define CREATED_AT_LEN 20 /* YYYY-MM-DDTHH:MM:SSZ */

typedef struct {
    char id[STORAGE_ID_LEN + 1];
    char username[AUTH_USERNAME_MAX + 1];
    char phc[AUTH_PHC_MAX];
    char created_at[CREATED_AT_LEN + 1];
} account;

typedef struct session {
    uint8_t token_hash[32];
    auth_user user;
    double created_at, expires_at; /* ms do relógio monotônico */
    struct session *next;
} session;

typedef struct {
    bool used;
    char username[AUTH_USERNAME_MAX + 1];
    unsigned failures;
    double blocked_until;
    bool in_flight;
    double last_used;
} throttle_entry;

struct auth {
    auth_config cfg;
    storage *st;
    char ghost_phc[AUTH_PHC_MAX];

    pthread_mutex_t index_mu; /* accounts, n_accounts, cap_accounts, gravação de users.json */
    account *accounts;
    size_t n_accounts, cap_accounts;

    pthread_mutex_t sess_mu; /* buckets, n_sessions */
    session *buckets[SESSION_BUCKETS];
    size_t n_sessions;

    pthread_mutex_t thr_mu; /* thr */
    throttle_entry *thr;
};

/* ------------------------------------------------------------------------------------ */
/* Locks com verificação (hooks de teste)                                                */

#ifdef NOTCHLOG_TEST_HOOKS
static _Thread_local int locks_held = 0;
static atomic_ulong lock_violations;

unsigned long auth_test_lock_violations(void) { return atomic_load(&lock_violations); }

static void lock(pthread_mutex_t *m) {
    pthread_mutex_lock(m);
    locks_held++;
}
static void unlock(pthread_mutex_t *m) {
    locks_held--;
    pthread_mutex_unlock(m);
}
static void check_no_lock(void) {
    if (locks_held != 0) atomic_fetch_add(&lock_violations, 1);
}
#else
static void lock(pthread_mutex_t *m) { pthread_mutex_lock(m); }
static void unlock(pthread_mutex_t *m) { pthread_mutex_unlock(m); }
static void check_no_lock(void) {}
#endif

/* ------------------------------------------------------------------------------------ */
/* Config, relógio                                                                       */

void auth_config_default(auth_config *cfg) {
    memset(cfg, 0, sizeof *cfg);
    cfg->allow_signup = false;
    cfg->secure_cookie = false;
    cfg->kdf_blocks = 65536;
    cfg->kdf_passes = 3;
    cfg->session_ttl_s = 2592000u;
    cfg->max_sessions_per_user = 32;
    cfg->max_sessions_total = 10000;
    cfg->throttle_after = 5;
    cfg->throttle_base_ms = 1000;
    cfg->throttle_max_ms = 300000;
    cfg->throttle_capacity = 4096;
    cfg->clock = NULL;
    cfg->clock_ctx = NULL;
}

const auth_config *auth_get_config(const auth *a) { return &a->cfg; }

static double now_ms(const auth *a) {
    if (a->cfg.clock != NULL) return a->cfg.clock(a->cfg.clock_ctx);
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

/* ------------------------------------------------------------------------------------ */
/* Nomes e senhas                                                                        */

int auth_normalize_username(const char *in, size_t len, char out[AUTH_USERNAME_MAX + 1]) {
    if (in == NULL || len < AUTH_USERNAME_MIN || len > AUTH_USERNAME_MAX) return -1;
    for (size_t i = 0; i < len; i++) {
        char c = in[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return -1;
        out[i] = c;
    }
    out[len] = '\0';
    return 0;
}

bool auth_password_len_ok(size_t len) {
    return len >= AUTH_PASSWORD_MIN && len <= AUTH_PASSWORD_MAX;
}

/* ------------------------------------------------------------------------------------ */
/* Base64 padrão sem padding                                                             */

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

/* Codifica in[0..n) em out (terminado em NUL). Retorna o tamanho (sem NUL). */
static size_t b64_encode(const uint8_t *in, size_t n, char *out) {
    size_t o = 0, i = 0;
    for (; i + 3 <= n; i += 3) {
        uint32_t v = (uint32_t)in[i] << 16 | (uint32_t)in[i + 1] << 8 | in[i + 2];
        out[o++] = B64[v >> 18];
        out[o++] = B64[(v >> 12) & 63];
        out[o++] = B64[(v >> 6) & 63];
        out[o++] = B64[v & 63];
    }
    if (n - i == 1) {
        uint32_t v = (uint32_t)in[i] << 16;
        out[o++] = B64[v >> 18];
        out[o++] = B64[(v >> 12) & 63];
    } else if (n - i == 2) {
        uint32_t v = (uint32_t)in[i] << 16 | (uint32_t)in[i + 1] << 8;
        out[o++] = B64[v >> 18];
        out[o++] = B64[(v >> 12) & 63];
        out[o++] = B64[(v >> 6) & 63];
    }
    out[o] = '\0';
    return o;
}

static int b64_val(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

/* Decodifica in[0..n) (sem '=', bits finais zerados) em out[cap]. Retorna bytes ou −1. */
static long b64_decode(const char *in, size_t n, uint8_t *out, size_t cap) {
    if (n % 4 == 1) return -1;
    size_t o = 0;
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < n; i++) {
        int v = b64_val(in[i]);
        if (v < 0) return -1;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (o >= cap) return -1;
            out[o++] = (uint8_t)(acc >> bits);
            acc &= (1u << bits) - 1;
        }
    }
    if (acc != 0) return -1; /* bits que sobram precisam ser zero (forma canônica) */
    return (long)o;
}

/* ------------------------------------------------------------------------------------ */
/* Argon2i + PHC                                                                         */

typedef struct {
    uint32_t m, t;
    uint8_t salt[PHC_SALT_MAX];
    size_t salt_len;
    uint8_t hash[HASH_LEN];
} phc_parts;

/* Lê um inteiro decimal sem zeros à esquerda, até max. Avança *p. */
static int parse_u32(const char **p, uint32_t max, uint32_t *out) {
    const char *s = *p;
    if (*s < '0' || *s > '9' || (s[0] == '0' && s[1] >= '0' && s[1] <= '9')) return -1;
    uint64_t v = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (uint64_t)(*s - '0');
        if (v > max) return -1;
        s++;
    }
    *out = (uint32_t)v;
    *p = s;
    return 0;
}

static int expect(const char **p, const char *lit) {
    size_t n = strlen(lit);
    if (strncmp(*p, lit, n) != 0) return -1;
    *p += n;
    return 0;
}

static int phc_parse(const char *phc, phc_parts *out) {
    if (phc == NULL || strnlen(phc, AUTH_PHC_MAX) >= AUTH_PHC_MAX) return -1;
    const char *p = phc;
    uint32_t pl;
    if (expect(&p, "$argon2i$v=19$m=") || parse_u32(&p, PHC_M_MAX, &out->m) ||
        expect(&p, ",t=") || parse_u32(&p, PHC_T_MAX, &out->t) || expect(&p, ",p=") ||
        parse_u32(&p, 1, &pl) || expect(&p, "$"))
        return -1;
    if (out->m < 8 || out->t < 1 || pl != 1) return -1;
    const char *salt = p;
    const char *dollar = strchr(salt, '$');
    if (dollar == NULL) return -1;
    long sl = b64_decode(salt, (size_t)(dollar - salt), out->salt, sizeof out->salt);
    if (sl < PHC_SALT_MIN || sl > PHC_SALT_MAX) return -1;
    out->salt_len = (size_t)sl;
    const char *hash = dollar + 1;
    uint8_t hbuf[HASH_LEN + 1];
    long hl = b64_decode(hash, strlen(hash), hbuf, sizeof hbuf);
    if (hl != HASH_LEN) return -1;
    memcpy(out->hash, hbuf, HASH_LEN);
    return 0;
}

/* Argon2i com área de trabalho no heap (apagada antes do free). 0 / −1 (ENOMEM). */
static int argon2i(uint8_t hash[HASH_LEN], uint32_t m, uint32_t t, const uint8_t *pw,
                   size_t plen, const uint8_t *salt, size_t slen) {
    check_no_lock();
    if (plen > UINT32_MAX) {
        errno = EINVAL;
        return -1;
    }
    size_t work_len = (size_t)m * 1024u;
    void *work = malloc(work_len);
    if (work == NULL) {
        errno = ENOMEM;
        return -1;
    }
    crypto_argon2_config cfg = {
        .algorithm = CRYPTO_ARGON2_I, .nb_blocks = m, .nb_passes = t, .nb_lanes = 1};
    crypto_argon2_inputs in = {
        .pass = pw, .salt = salt, .pass_size = (uint32_t)plen, .salt_size = (uint32_t)slen};
    crypto_argon2(hash, HASH_LEN, work, cfg, in, crypto_argon2_no_extras);
    crypto_wipe(work, work_len);
    free(work);
    return 0;
}

/* Gera o PHC (sal sempre de SALT_LEN bytes: cabe com folga em AUTH_PHC_MAX). */
static void phc_format(char out[AUTH_PHC_MAX], uint32_t m, uint32_t t,
                       const uint8_t salt[SALT_LEN], const uint8_t hash[HASH_LEN]) {
    char s64[32], h64[48];
    b64_encode(salt, SALT_LEN, s64);
    b64_encode(hash, HASH_LEN, h64);
    snprintf(out, AUTH_PHC_MAX, "$argon2i$v=19$m=%u,t=%u,p=1$%s$%s", (unsigned)m, (unsigned)t,
             s64, h64);
}

int auth_hash_password(const auth *a, const uint8_t *pw, size_t len, char out[AUTH_PHC_MAX]) {
    uint8_t salt[SALT_LEN], hash[HASH_LEN];
    if (storage_random(salt, sizeof salt) != 0) return -1;
    if (argon2i(hash, a->cfg.kdf_blocks, a->cfg.kdf_passes, pw, len, salt, sizeof salt) != 0)
        return -1;
    phc_format(out, a->cfg.kdf_blocks, a->cfg.kdf_passes, salt, hash);
    crypto_wipe(hash, sizeof hash);
    return 0;
}

int auth_verify_password(const char *phc, const uint8_t *pw, size_t len) {
    phc_parts parts;
    if (phc_parse(phc, &parts) != 0) {
        check_no_lock(); /* a regra vale mesmo para PHC inválido */
        return -1;
    }
    uint8_t hash[HASH_LEN];
    if (argon2i(hash, parts.m, parts.t, pw, len, parts.salt, parts.salt_len) != 0) return -1;
    int ok = crypto_verify32(hash, parts.hash) == 0;
    crypto_wipe(hash, sizeof hash);
    crypto_wipe(&parts, sizeof parts);
    return ok ? 1 : 0;
}

/* ------------------------------------------------------------------------------------ */
/* Índice users.json                                                                     */

static const char *str_field(const json_value *obj, const char *key, size_t *len) {
    const json_value *v = json_object_get(obj, key);
    if (v == NULL || json_type_of(v) != JSON_STRING) return NULL;
    return json_string(v, len);
}

static bool valid_created_at(const char *s, size_t len) {
    static const char pat[] = "dddd-dd-ddTdd:dd:ddZ";
    if (len != CREATED_AT_LEN) return false;
    for (size_t i = 0; i < len; i++) {
        if (pat[i] == 'd' ? !(s[i] >= '0' && s[i] <= '9') : s[i] != pat[i]) return false;
    }
    return true;
}

static int push_account(auth *a, const account *acc) {
    if (a->n_accounts == a->cap_accounts) {
        size_t nc = a->cap_accounts ? a->cap_accounts * 2 : 16;
        account *na = realloc(a->accounts, nc * sizeof *na);
        if (na == NULL) {
            errno = ENOMEM;
            return -1;
        }
        a->accounts = na;
        a->cap_accounts = nc;
    }
    a->accounts[a->n_accounts++] = *acc;
    return 0;
}

static const account *find_account(const auth *a, const char *username) {
    for (size_t i = 0; i < a->n_accounts; i++)
        if (strcmp(a->accounts[i].username, username) == 0) return &a->accounts[i];
    return NULL;
}

static bool id_in_use(const auth *a, const char *id) {
    for (size_t i = 0; i < a->n_accounts; i++)
        if (strcmp(a->accounts[i].id, id) == 0) return true;
    return false;
}

/* Valida e carrega o índice. Mensagem do motivo em err. */
static int load_index(auth *a, const json_value *doc, char *err, size_t errcap) {
    const json_value *users = json_object_get(doc, "users");
    if (users == NULL || json_type_of(users) != JSON_ARRAY) {
        snprintf(err, errcap, "campo \"users\" ausente ou não é array");
        return -1;
    }
    size_t n = json_array_len(users);
    for (size_t i = 0; i < n; i++) {
        const json_value *u = json_array_get(users, i);
        if (json_type_of(u) != JSON_OBJECT) {
            snprintf(err, errcap, "conta %zu não é objeto", i + 1);
            return -1;
        }
        size_t il, nl, pl, cl;
        const char *id = str_field(u, "id", &il), *name = str_field(u, "username", &nl);
        const char *pw = str_field(u, "password", &pl), *ca = str_field(u, "created_at", &cl);
        if (id == NULL || name == NULL || pw == NULL || ca == NULL) {
            snprintf(err, errcap, "conta %zu sem campo obrigatório (id, username, password, "
                                  "created_at)", i + 1);
            return -1;
        }
        account acc;
        memset(&acc, 0, sizeof acc);
        if (il != STORAGE_ID_LEN || memchr(id, '\0', il) != NULL) {
            snprintf(err, errcap, "conta %zu com id inválido", i + 1);
            return -1;
        }
        memcpy(acc.id, id, il);
        if (!storage_valid_id(acc.id)) {
            snprintf(err, errcap, "conta %zu com id inválido", i + 1);
            return -1;
        }
        if (memchr(name, '\0', nl) != NULL ||
            auth_normalize_username(name, nl, acc.username) != 0 ||
            memcmp(acc.username, name, nl) != 0) {
            snprintf(err, errcap, "conta %zu com username inválido", i + 1);
            return -1;
        }
        phc_parts parts;
        if (pl >= AUTH_PHC_MAX || memchr(pw, '\0', pl) != NULL || phc_parse(pw, &parts) != 0) {
            snprintf(err, errcap, "conta '%s' com password em formato inválido", acc.username);
            return -1;
        }
        memcpy(acc.phc, pw, pl);
        if (!valid_created_at(ca, cl)) {
            snprintf(err, errcap, "conta '%s' com created_at inválido", acc.username);
            return -1;
        }
        memcpy(acc.created_at, ca, cl);
        if (find_account(a, acc.username) != NULL) {
            snprintf(err, errcap, "nome duplicado: %s", acc.username);
            return -1;
        }
        if (id_in_use(a, acc.id)) {
            snprintf(err, errcap, "id duplicado: %s", acc.id);
            return -1;
        }
        if (push_account(a, &acc) != 0) {
            snprintf(err, errcap, "sem memória");
            return -1;
        }
    }
    return 0;
}

static bool config_ok(const auth_config *c) {
    return c->kdf_blocks >= 8 && c->kdf_blocks <= PHC_M_MAX && c->kdf_passes >= 1 &&
           c->kdf_passes <= PHC_T_MAX && c->session_ttl_s > 0 && c->max_sessions_per_user > 0 &&
           c->max_sessions_total > 0 && c->throttle_capacity > 0 && c->throttle_base_ms > 0 &&
           c->throttle_max_ms >= c->throttle_base_ms;
}

int auth_open(const auth_config *cfg, storage *st, auth **out, char *err, size_t errcap) {
    char dummy[8];
    if (err == NULL || errcap == 0) {
        err = dummy;
        errcap = sizeof dummy;
    }
    err[0] = '\0';
    if (out != NULL) *out = NULL;
    if (cfg == NULL || st == NULL || out == NULL || !config_ok(cfg)) {
        snprintf(err, errcap, "configuração de autenticação inválida");
        errno = EINVAL;
        return -1;
    }
    auth *a = calloc(1, sizeof *a);
    if (a == NULL) {
        snprintf(err, errcap, "sem memória");
        return -1;
    }
    a->cfg = *cfg;
    a->st = st;
    a->thr = calloc(cfg->throttle_capacity, sizeof *a->thr);
    if (a->thr == NULL) {
        free(a);
        snprintf(err, errcap, "sem memória");
        errno = ENOMEM;
        return -1;
    }

    /* PHC fantasma: sal e hash aleatórios com os parâmetros configurados. Verificar contra ele
     * custa o mesmo que contra uma conta real e nunca confere. */
    uint8_t salt[SALT_LEN], hash[HASH_LEN];
    if (storage_random(salt, sizeof salt) != 0 || storage_random(hash, sizeof hash) != 0) {
        int saved = errno;
        snprintf(err, errcap, "getrandom: %s", strerror(saved));
        free(a->thr);
        free(a);
        errno = saved;
        return -1;
    }
    phc_format(a->ghost_phc, cfg->kdf_blocks, cfg->kdf_passes, salt, hash);

    json_value *doc = NULL;
    if (storage_doc_read(st, NULL, "users.json", &doc) != 0) {
        int saved = errno;
        if (saved != ENOENT) {
            if (saved == EINVAL)
                snprintf(err, errcap, "%s", storage_last_error());
            else
                snprintf(err, errcap, "users.json: %s", strerror(saved));
            free(a->thr);
            free(a);
            errno = saved;
            return -1;
        }
    } else {
        int rc = load_index(a, doc, err, errcap);
        json_free(doc);
        if (rc != 0) {
            free(a->accounts);
            free(a->thr);
            free(a);
            errno = EINVAL;
            return -1;
        }
    }

    pthread_mutex_init(&a->index_mu, NULL);
    pthread_mutex_init(&a->sess_mu, NULL);
    pthread_mutex_init(&a->thr_mu, NULL);
    *out = a;
    return 0;
}

void auth_close(auth *a) {
    if (a == NULL) return;
    for (size_t b = 0; b < SESSION_BUCKETS; b++) {
        session *s = a->buckets[b];
        while (s != NULL) {
            session *next = s->next;
            crypto_wipe(s, sizeof *s);
            free(s);
            s = next;
        }
    }
    pthread_mutex_destroy(&a->index_mu);
    pthread_mutex_destroy(&a->sess_mu);
    pthread_mutex_destroy(&a->thr_mu);
    if (a->accounts != NULL) crypto_wipe(a->accounts, a->cap_accounts * sizeof *a->accounts);
    free(a->accounts);
    free(a->thr);
    free(a);
}

bool auth_user_exists(auth *a, const char *normalized) {
    lock(&a->index_mu);
    bool r = find_account(a, normalized) != NULL;
    unlock(&a->index_mu);
    return r;
}

/* Monta {"v":1,"users":[...]} a partir da memória + extra (pode ser NULL). */
static json_value *build_index(const auth *a, const account *extra) {
    json_value *doc = json_new_object();
    json_value *users = json_new_array();
    json_value *v = json_new_number(1);
    if (doc == NULL || users == NULL || v == NULL) goto fail;
    if (json_object_set(doc, "v", 1, v) != 0) goto fail;
    v = NULL;
    if (json_object_set(doc, "users", 5, users) != 0) goto fail;
    json_value *list = users;
    users = NULL;
    size_t total = a->n_accounts + (extra != NULL);
    for (size_t i = 0; i < total; i++) {
        const account *acc = i < a->n_accounts ? &a->accounts[i] : extra;
        json_value *o = json_new_object();
        if (o == NULL) goto fail;
        const struct {
            const char *k;
            const char *val;
        } fields[] = {{"id", acc->id},
                      {"username", acc->username},
                      {"password", acc->phc},
                      {"created_at", acc->created_at}};
        for (size_t f = 0; f < 4; f++) {
            json_value *s = json_new_string(fields[f].val, strlen(fields[f].val));
            if (s == NULL || json_object_set(o, fields[f].k, strlen(fields[f].k), s) != 0) {
                json_free(s);
                json_free(o);
                goto fail;
            }
        }
        if (json_array_append(list, o) != 0) {
            json_free(o);
            goto fail;
        }
    }
    return doc;
fail:
    json_free(v);
    json_free(users);
    json_free(doc);
    errno = ENOMEM;
    return NULL;
}

static void utc_now(char out[CREATED_AT_LEN + 1]) {
    time_t t = time(NULL);
    struct tm tm;
    if (gmtime_r(&t, &tm) == NULL ||
        strftime(out, CREATED_AT_LEN + 1, "%Y-%m-%dT%H:%M:%SZ", &tm) != CREATED_AT_LEN)
        strcpy(out, "1970-01-01T00:00:00Z");
}

auth_result auth_create_user(auth *a, const char *username, size_t ulen, const uint8_t *pw,
                             size_t plen, bool via_cli, auth_user *out) {
    if (!via_cli && !a->cfg.allow_signup) return AUTH_ERR_SIGNUP_DISABLED;
    account acc;
    memset(&acc, 0, sizeof acc);
    if (auth_normalize_username(username, ulen, acc.username) != 0)
        return AUTH_ERR_INVALID_USERNAME;
    if (pw == NULL || !auth_password_len_ok(plen)) return AUTH_ERR_INVALID_PASSWORD;

    /* Checagem rápida (evita um Argon2i inútil). */
    if (auth_user_exists(a, acc.username)) return AUTH_ERR_USERNAME_TAKEN;

    /* Argon2i fora de qualquer lock. */
    if (auth_hash_password(a, pw, plen, acc.phc) != 0) return AUTH_ERR_INTERNAL;
    utc_now(acc.created_at);

    auth_result res = AUTH_OK;
    lock(&a->index_mu);
    if (find_account(a, acc.username) != NULL) {
        res = AUTH_ERR_USERNAME_TAKEN; /* outro cadastro venceu enquanto calculávamos */
        goto out_unlock;
    }
    do {
        if (storage_new_id(acc.id) != 0) {
            res = AUTH_ERR_INTERNAL;
            goto out_unlock;
        }
    } while (id_in_use(a, acc.id));

    if (storage_user_create(a->st, acc.id) != 0) {
        res = AUTH_ERR_INTERNAL;
        goto out_unlock;
    }
    json_value *doc = build_index(a, &acc);
    int rc = doc != NULL ? storage_doc_write(a->st, NULL, "users.json", doc) : -1;
    int saved = errno;
    json_free(doc);
    if (rc != 0 || push_account(a, &acc) != 0) {
        /* Se a gravação deu certo mas a memória não, o arquivo já tem a conta; o push só falha
         * sem memória e o índice em memória continua coerente com o que existia antes. */
        if (rc != 0) storage_user_remove_empty(a->st, acc.id);
        if (rc == 0) saved = errno;
        res = AUTH_ERR_INTERNAL;
        errno = saved;
        goto out_unlock;
    }
    if (out != NULL) {
        memcpy(out->id, acc.id, sizeof out->id);
        memcpy(out->username, acc.username, sizeof out->username);
    }
out_unlock:
    unlock(&a->index_mu);
    {
        int saved2 = errno;
        crypto_wipe(acc.phc, sizeof acc.phc);
        errno = saved2;
    }
    return res;
}

/* ------------------------------------------------------------------------------------ */
/* Sessões                                                                               */

static int hex_decode(const char *hex, uint8_t *out, size_t n) {
    for (size_t i = 0; i < n; i++) {
        int hi, lo;
        char c = hex[2 * i], d = hex[2 * i + 1];
        hi = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
        lo = (d >= '0' && d <= '9') ? d - '0' : (d >= 'a' && d <= 'f') ? d - 'a' + 10 : -1;
        if (hi < 0 || lo < 0) return -1;
        out[i] = (uint8_t)(hi << 4 | lo);
    }
    return 0;
}

/* Valida o token (64 hex minúsculos + NUL) e devolve BLAKE2b-256 dos 32 bytes. */
static int token_hash(const char *token_hex, uint8_t hash[32]) {
    if (token_hex == NULL || strnlen(token_hex, AUTH_TOKEN_HEX_LEN + 1) != AUTH_TOKEN_HEX_LEN)
        return -1;
    uint8_t raw[TOKEN_LEN];
    if (hex_decode(token_hex, raw, TOKEN_LEN) != 0) return -1;
    crypto_blake2b(hash, 32, raw, sizeof raw);
    crypto_wipe(raw, sizeof raw);
    return 0;
}

static size_t bucket_of(const uint8_t hash[32]) {
    return ((size_t)hash[0] | (size_t)hash[1] << 8) % SESSION_BUCKETS;
}

/* Remove *pp da tabela. Exige sess_mu. */
static void sess_unlink(auth *a, session **pp) {
    session *s = *pp;
    *pp = s->next;
    crypto_wipe(s, sizeof *s);
    free(s);
    a->n_sessions--;
}

/* Varre expiradas e conta as do usuário. Exige sess_mu. */
static size_t sess_sweep(auth *a, double now, const char *user_id) {
    size_t mine = 0;
    for (size_t b = 0; b < SESSION_BUCKETS; b++) {
        session **pp = &a->buckets[b];
        while (*pp != NULL) {
            if (now >= (*pp)->expires_at) {
                sess_unlink(a, pp);
                continue;
            }
            if (user_id != NULL && strcmp((*pp)->user.id, user_id) == 0) mine++;
            pp = &(*pp)->next;
        }
    }
    return mine;
}

/* Remove a sessão mais antiga (do usuário, se user_id != NULL). Exige sess_mu. */
static void sess_evict_oldest(auth *a, const char *user_id) {
    session **best = NULL;
    for (size_t b = 0; b < SESSION_BUCKETS; b++) {
        for (session **pp = &a->buckets[b]; *pp != NULL; pp = &(*pp)->next) {
            if (user_id != NULL && strcmp((*pp)->user.id, user_id) != 0) continue;
            if (best == NULL || (*pp)->created_at < (*best)->created_at) best = pp;
        }
    }
    if (best != NULL) sess_unlink(a, best);
}

/* Cria uma sessão para user. 0 e token_hex, ou −1. */
static int session_create(auth *a, const auth_user *user, char token_hex[AUTH_TOKEN_HEX_LEN + 1]) {
    uint8_t raw[TOKEN_LEN];
    if (storage_random(raw, sizeof raw) != 0) return -1;
    session *s = calloc(1, sizeof *s);
    if (s == NULL) {
        crypto_wipe(raw, sizeof raw);
        errno = ENOMEM;
        return -1;
    }
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < TOKEN_LEN; i++) {
        token_hex[2 * i] = hex[raw[i] >> 4];
        token_hex[2 * i + 1] = hex[raw[i] & 15];
    }
    token_hex[AUTH_TOKEN_HEX_LEN] = '\0';
    crypto_blake2b(s->token_hash, 32, raw, sizeof raw);
    crypto_wipe(raw, sizeof raw);
    s->user = *user;

    lock(&a->sess_mu);
    double now = now_ms(a);
    s->created_at = now;
    s->expires_at = now + (double)a->cfg.session_ttl_s * 1000.0;
    size_t mine = sess_sweep(a, now, user->id);
    while (mine >= a->cfg.max_sessions_per_user) {
        sess_evict_oldest(a, user->id);
        mine--;
    }
    while (a->n_sessions >= a->cfg.max_sessions_total) sess_evict_oldest(a, NULL);
    size_t b = bucket_of(s->token_hash);
    s->next = a->buckets[b];
    a->buckets[b] = s;
    a->n_sessions++;
    unlock(&a->sess_mu);
    return 0;
}

/* Procura a sessão; remove se expirada. Exige sess_mu. Devolve o ponteiro para o elo. */
static session **sess_find(auth *a, const uint8_t hash[32], double now) {
    session **pp = &a->buckets[bucket_of(hash)];
    while (*pp != NULL) {
        if (crypto_verify32((*pp)->token_hash, hash) == 0) {
            if (now >= (*pp)->expires_at) {
                sess_unlink(a, pp);
                return NULL;
            }
            return pp;
        }
        pp = &(*pp)->next;
    }
    return NULL;
}

bool auth_session_get(auth *a, const char *token_hex, auth_user *out) {
    uint8_t hash[32];
    if (token_hash(token_hex, hash) != 0) return false;
    lock(&a->sess_mu);
    session **pp = sess_find(a, hash, now_ms(a));
    if (pp != NULL && out != NULL) *out = (*pp)->user;
    unlock(&a->sess_mu);
    return pp != NULL;
}

void auth_logout(auth *a, const char *token_hex) {
    uint8_t hash[32];
    if (token_hash(token_hex, hash) != 0) return;
    lock(&a->sess_mu);
    session **pp = sess_find(a, hash, now_ms(a));
    if (pp != NULL) sess_unlink(a, pp);
    unlock(&a->sess_mu);
}

size_t auth_session_count(auth *a) {
    lock(&a->sess_mu);
    size_t n = a->n_sessions;
    unlock(&a->sess_mu);
    return n;
}

/* ------------------------------------------------------------------------------------ */
/* Limitação de tentativas                                                               */

/* Reserva a entrada do nome. 0 e *idx, ou AUTH_ERR_THROTTLED com *retry. Exige thr_mu. */
static auth_result thr_begin(auth *a, const char *name, double now, size_t *idx,
                             unsigned *retry) {
    size_t cap = a->cfg.throttle_capacity, found = cap, free_slot = cap, lru = cap;
    for (size_t i = 0; i < cap; i++) {
        throttle_entry *e = &a->thr[i];
        if (!e->used) {
            if (free_slot == cap) free_slot = i;
            continue;
        }
        if (strcmp(e->username, name) == 0) {
            found = i;
            break;
        }
        if (!e->in_flight && (lru == cap || e->last_used < a->thr[lru].last_used)) lru = i;
    }
    if (found < cap) {
        throttle_entry *e = &a->thr[found];
        if (e->in_flight) {
            *retry = 1;
            return AUTH_ERR_THROTTLED;
        }
        if (now < e->blocked_until) {
            double secs = (e->blocked_until - now) / 1000.0;
            unsigned r = (unsigned)secs;
            if ((double)r < secs) r++;
            *retry = r < 1 ? 1 : r;
            return AUTH_ERR_THROTTLED;
        }
    } else {
        found = free_slot < cap ? free_slot : lru;
        if (found == cap) { /* todas em andamento: não há como acompanhar mais um nome */
            *retry = 1;
            return AUTH_ERR_THROTTLED;
        }
        throttle_entry *e = &a->thr[found];
        memset(e, 0, sizeof *e);
        e->used = true;
        memcpy(e->username, name, strlen(name) + 1);
    }
    a->thr[found].in_flight = true;
    a->thr[found].last_used = now;
    *idx = found;
    return AUTH_OK;
}

/* Registra o resultado da verificação. Exige thr_mu. ok: 1 sucesso, 0 falha, −1 erro. */
static void thr_end(auth *a, size_t idx, int ok, double now) {
    throttle_entry *e = &a->thr[idx];
    e->in_flight = false;
    e->last_used = now;
    if (ok < 0) return;
    if (ok == 1) {
        memset(e, 0, sizeof *e); /* sucesso zera e libera a entrada */
        return;
    }
    e->failures++;
    if (e->failures >= a->cfg.throttle_after) {
        unsigned exp = e->failures - a->cfg.throttle_after;
        double wait = (double)a->cfg.throttle_base_ms;
        for (unsigned i = 0; i < exp && wait < (double)a->cfg.throttle_max_ms; i++) wait *= 2;
        if (wait > (double)a->cfg.throttle_max_ms) wait = (double)a->cfg.throttle_max_ms;
        e->blocked_until = now + wait;
    }
}

/* ------------------------------------------------------------------------------------ */
/* Login                                                                                 */

auth_result auth_login(auth *a, const char *username, size_t ulen, const uint8_t *pw,
                       size_t plen, auth_user *out, char token_hex[AUTH_TOKEN_HEX_LEN + 1],
                       unsigned *retry_after_s) {
    if (retry_after_s != NULL) *retry_after_s = 0;
    char name[AUTH_USERNAME_MAX + 1];
    if (auth_normalize_username(username, ulen, name) != 0 || pw == NULL ||
        !auth_password_len_ok(plen))
        return AUTH_ERR_INVALID_CREDENTIALS;

    size_t idx = 0;
    unsigned retry = 0;
    lock(&a->thr_mu);
    auth_result tr = thr_begin(a, name, now_ms(a), &idx, &retry);
    unlock(&a->thr_mu);
    if (tr != AUTH_OK) {
        if (retry_after_s != NULL) *retry_after_s = retry;
        return tr;
    }

    char phc[AUTH_PHC_MAX];
    auth_user user;
    memset(&user, 0, sizeof user);
    bool exists;
    lock(&a->index_mu);
    const account *acc = find_account(a, name);
    exists = acc != NULL;
    if (exists) {
        memcpy(phc, acc->phc, sizeof phc);
        memcpy(user.id, acc->id, sizeof user.id);
        memcpy(user.username, acc->username, sizeof user.username);
    } else {
        memcpy(phc, a->ghost_phc, sizeof phc);
    }
    unlock(&a->index_mu);

    /* Argon2i fora de qualquer lock. */
    int v = auth_verify_password(phc, pw, plen);
    int saved = errno;
    crypto_wipe(phc, sizeof phc);
    int ok = v < 0 ? -1 : (v == 1 && exists) ? 1 : 0;

    lock(&a->thr_mu);
    thr_end(a, idx, ok, now_ms(a));
    unlock(&a->thr_mu);

    if (ok < 0) {
        errno = saved;
        return AUTH_ERR_INTERNAL;
    }
    if (ok == 0) return AUTH_ERR_INVALID_CREDENTIALS;
    if (session_create(a, &user, token_hex) != 0) return AUTH_ERR_INTERNAL;
    if (out != NULL) *out = user;
    return AUTH_OK;
}

/* ------------------------------------------------------------------------------------ */
/* Cookies                                                                               */

static size_t fit(int n, char *out, size_t cap) {
    if (n < 0 || (size_t)n >= cap) {
        if (cap > 0) out[0] = '\0';
        return 0;
    }
    return (size_t)n;
}

size_t auth_format_set_cookie(const auth *a, const char *token_hex, char *out, size_t cap) {
    int n = snprintf(out, cap,
                     "Set-Cookie: " AUTH_COOKIE_NAME "=%s; Path=/; Max-Age=%u; HttpOnly; "
                     "SameSite=Strict%s\r\n",
                     token_hex, (unsigned)a->cfg.session_ttl_s,
                     a->cfg.secure_cookie ? "; Secure" : "");
    return fit(n, out, cap);
}

size_t auth_format_clear_cookie(const auth *a, char *out, size_t cap) {
    int n = snprintf(out, cap,
                     "Set-Cookie: " AUTH_COOKIE_NAME "=; Path=/; Max-Age=0; HttpOnly; "
                     "SameSite=Strict%s\r\n",
                     a->cfg.secure_cookie ? "; Secure" : "");
    return fit(n, out, cap);
}
