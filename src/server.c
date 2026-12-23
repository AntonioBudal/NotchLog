/*
 * server.c — socket de escuta, fila + pool de pthreads, leitura com prazo, roteamento,
 * envio de arquivos estáticos, log e parada limpa. Contratos em server.h.
 */
#include "server.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "config.h"
#include "json.h"
#include "monocypher.h"
#include "quiz.h"

#define QUEUE_CAP 64
#define MAX_THREADS 8
#define MIN_THREADS 4
#define FILE_CHUNK 16384
#define LOG_PATH_MAX 256
#define DRAIN_MAX_MS 1000
#define DRAIN_MAX_BYTES (4u * 1024u * 1024u)

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

typedef struct {
    struct server *s;
    unsigned idx;
} worker_arg;

struct server {
    server_config cfg;
    char *bind_addr;
    char *web_real;
    char *vendor_real;
    size_t web_len, vendor_len;
    int listen_fd, pipe_r, pipe_w;
    uint16_t port;

    pthread_t acceptor;
    bool acceptor_started;
    bool sync_inited; /* mu e condvars inicializados */
    pthread_t workers[MAX_THREADS];
    worker_arg args[MAX_THREADS];
    unsigned workers_started;

    /* Protegidos por mu. */
    pthread_mutex_t mu;
    pthread_cond_t not_empty, not_full;
    int queue[QUEUE_CAP];
    size_t qhead, qcount;
    bool closed;
    int active_fd[MAX_THREADS]; /* conexão em atendimento por worker, ou −1 */
};

/* ------------------------------------------------------------------------------------ */
/* Utilitários                                                                           */

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static void set_timeout(int fd, int opt, long ms) {
    if (ms < 1) ms = 1; /* 0 significaria "sem timeout" */
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, opt, &tv, sizeof tv);
}

static int send_all(int fd, const void *buf, size_t n) {
    const char *p = buf;
    while (n > 0) {
        ssize_t w = send(fd, p, n, MSG_NOSIGNAL);
        if (w < 0) {
            if (errno == EINTR) continue;
            return -1; /* EPIPE, ECONNRESET, EAGAIN (timeout de envio)… */
        }
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

static void set_cloexec(int fd) {
    int f = fcntl(fd, F_GETFD);
    if (f >= 0) fcntl(fd, F_SETFD, f | FD_CLOEXEC);
}

static void set_nonblock(int fd, bool on) {
    int f = fcntl(fd, F_GETFL);
    if (f < 0) return;
    fcntl(fd, F_SETFL, on ? (f | O_NONBLOCK) : (f & ~O_NONBLOCK));
}

/* ------------------------------------------------------------------------------------ */
/* Resposta e log                                                                        */

typedef struct {
    server *s;
    int fd;
    double t0;
    bool head_only;    /* requisição HEAD: cabeçalhos sem corpo */
    int status;        /* 0 = nenhuma resposta enviada */
    size_t body_bytes; /* bytes de corpo efetivamente enviados */
    bool aborted;      /* falha de envio: só fechar */
} conn;

static void send_response(conn *c, int status, const char *ctype, const char *body,
                          size_t blen, const char *extra) {
    char head[1024];
    size_t hl = http_format_head(head, sizeof head, status, ctype, blen, extra);
    c->status = status;
    if (hl == 0 || send_all(c->fd, head, hl) != 0) {
        c->aborted = true;
        return;
    }
    if (c->head_only || blen == 0) return;
    if (send_all(c->fd, body, blen) != 0) {
        c->aborted = true;
        return;
    }
    c->body_bytes = blen;
}

static void send_error(conn *c, int status, const char *extra) {
    char body[96];
    int n = snprintf(body, sizeof body, "{\"error\":\"%s\",\"v\":1}", http_error_code(status));
    send_response(c, status, "application/json", body, (size_t)n, extra);
}

static void log_request(const conn *c, const char *method, const char *target, size_t tlen) {
    FILE *log = c->s->cfg.log;
    if (log == NULL || c->status == 0) return;

    char path[LOG_PATH_MAX * 3 + 8];
    size_t o = 0;
    if (target == NULL || tlen == 0) {
        path[o++] = '-';
    } else {
        size_t lim = tlen > LOG_PATH_MAX ? LOG_PATH_MAX : tlen;
        for (size_t i = 0; i < lim; i++) {
            unsigned char b = (unsigned char)target[i];
            if (b >= 0x21 && b <= 0x7e) {
                path[o++] = (char)b;
            } else {
                static const char hex[] = "0123456789ABCDEF";
                path[o++] = '%';
                path[o++] = hex[b >> 4];
                path[o++] = hex[b & 15];
            }
        }
        if (tlen > LOG_PATH_MAX) {
            memcpy(path + o, "\xe2\x80\xa6", 3); /* … */
            o += 3;
        }
    }
    path[o] = '\0';

    char when[32];
    time_t t = time(NULL);
    struct tm tm;
    if (gmtime_r(&t, &tm) == NULL || strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%SZ", &tm) == 0)
        strcpy(when, "-");

    fprintf(log, "%s %s %s %d %zu %.1fms\n", when, method ? method : "-", path, c->status,
            c->body_bytes, now_ms() - c->t0);
}

/* ------------------------------------------------------------------------------------ */
/* Leitura com prazo                                                                     */

#define RECV_TIMEOUT (-2)
#define RECV_CLOSED (-1)

/* recv com SO_RCVTIMEO = min(read_timeout, restante do prazo total). Retorna bytes lidos
 * (> 0), RECV_TIMEOUT ou RECV_CLOSED (EOF ou erro). */
static ssize_t recv_deadline(conn *c, char *p, size_t n) {
    for (;;) {
        double remaining = (double)c->s->cfg.request_deadline_ms - (now_ms() - c->t0);
        if (remaining <= 0) return RECV_TIMEOUT;
        long to = c->s->cfg.read_timeout_ms;
        if (remaining < (double)to) to = (long)remaining + 1;
        set_timeout(c->fd, SO_RCVTIMEO, to);
        ssize_t r = recv(c->fd, p, n, 0);
        if (r > 0) return r;
        if (r == 0) return RECV_CLOSED;
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            if ((double)c->s->cfg.request_deadline_ms - (now_ms() - c->t0) <= 0 ||
                to >= c->s->cfg.read_timeout_ms)
                return RECV_TIMEOUT;
            continue; /* acordou um pouco antes do prazo por arredondamento */
        }
        return RECV_CLOSED;
    }
}

/* Depois da resposta: fecha a escrita e descarta o que o cliente ainda mandar, por pouco
 * tempo, para o close não gerar RST e apagar a resposta no cliente. */
static void linger_drain(int fd, int read_timeout_ms) {
    shutdown(fd, SHUT_WR);
    long limit = read_timeout_ms < DRAIN_MAX_MS ? read_timeout_ms : DRAIN_MAX_MS;
    double start = now_ms();
    size_t total = 0;
    char tmp[4096];
    while (total < DRAIN_MAX_BYTES) {
        double left = (double)limit - (now_ms() - start);
        if (left <= 0) break;
        set_timeout(fd, SO_RCVTIMEO, (long)left + 1);
        ssize_t r = recv(fd, tmp, sizeof tmp, 0);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        total += (size_t)r;
    }
}

/* ------------------------------------------------------------------------------------ */
/* Rotas                                                                                 */

static const char HEALTH_BODY[] = "{\"status\":\"ok\",\"v\":1}";

static bool under_root(const char *path, const char *root, size_t root_len) {
    if (root_len == 1 && root[0] == '/') return path[0] == '/';
    return strncmp(path, root, root_len) == 0 && (path[root_len] == '\0' || path[root_len] == '/');
}

static void serve_static(conn *c, const char *method, const char *path) {
    if (strcmp(method, "GET") != 0 && strcmp(method, "HEAD") != 0) {
        send_error(c, 405, "Allow: GET, HEAD\r\n");
        return;
    }
    server *s = c->s;
    const char *root, *rel;
    size_t root_len;
    if (strncmp(path, "/vendor/", 8) == 0) {
        root = s->vendor_real;
        root_len = s->vendor_len;
        rel = path + 7;
    } else {
        root = s->web_real;
        root_len = s->web_len;
        rel = strcmp(path, "/") == 0 ? "/index.html" : path;
    }

    char full[PATH_MAX];
    int n = snprintf(full, sizeof full, "%s%s", root, rel);
    if (n < 0 || (size_t)n >= sizeof full) {
        send_error(c, 404, NULL);
        return;
    }
    char resolved[PATH_MAX];
    if (realpath(full, resolved) == NULL || !under_root(resolved, root, root_len)) {
        send_error(c, 404, NULL); /* inexistente ou symlink que sai da raiz: não abre */
        return;
    }
    int ffd = open(resolved, O_RDONLY | O_CLOEXEC);
    if (ffd < 0) {
        send_error(c, 404, NULL);
        return;
    }
    struct stat st;
    if (fstat(ffd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0) {
        close(ffd);
        send_error(c, 404, NULL);
        return;
    }
    char *chunk = c->head_only ? NULL : malloc(FILE_CHUNK);
    if (!c->head_only && chunk == NULL) {
        close(ffd);
        send_error(c, 500, NULL);
        return;
    }

    size_t size = (size_t)st.st_size;
    char head[1024];
    size_t hl = http_format_head(head, sizeof head, 200, http_mime_for_path(rel), size, NULL);
    c->status = 200;
    if (hl == 0 || send_all(c->fd, head, hl) != 0) {
        c->aborted = true;
    } else if (!c->head_only) {
        size_t left = size;
        while (left > 0) {
            ssize_t r = read(ffd, chunk, left < FILE_CHUNK ? left : FILE_CHUNK);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0 || send_all(c->fd, chunk, (size_t)r) != 0) {
                c->aborted = true; /* cabeça já enviada: só resta fechar */
                break;
            }
            left -= (size_t)r;
            c->body_bytes += (size_t)r;
        }
    }
    free(chunk);
    close(ffd);
}

/* ------------------------------------------------------------------------------------ */
/* API: erros, sessão e rotas                                                            */

/* Erro com código específico (ex.: "invalid_credentials"). */
static void send_error_code(conn *c, int status, const char *code, const char *extra) {
    char body[128];
    int n = snprintf(body, sizeof body, "{\"error\":\"%s\",\"v\":1}", code);
    send_response(c, status, "application/json", body, (size_t)n, extra);
}

/* Erro com detalhe: {"error":"<code>","<key>":"<value>","v":1}. value NULL → sem detalhe.
 * O valor passa pelo gerador JSON (escape correto, UTF-8 validado). */
static void send_error_detail(conn *c, int status, const char *code, const char *key,
                              const char *value) {
    if (value == NULL) {
        send_error_code(c, status, code, NULL);
        return;
    }
    json_value *o = json_new_object();
    json_value *e = json_new_string(code, strlen(code));
    json_value *d = json_new_string(value, strlen(value));
    json_value *v = json_new_number(1);
    char *text = NULL;
    size_t len = 0;
    if (o != NULL && e != NULL && json_object_set(o, "error", 5, e) == 0) {
        e = NULL;
        if (d != NULL && json_object_set(o, key, strlen(key), d) == 0) {
            d = NULL;
            if (v != NULL && json_object_set(o, "v", 1, v) == 0) {
                v = NULL;
                text = json_serialize(o, &len);
            }
        }
    }
    json_free(e);
    json_free(d);
    json_free(v);
    json_free(o);
    if (text == NULL) {
        send_error_code(c, status, code, NULL); /* ex.: detalhe com UTF-8 inválido */
        return;
    }
    send_response(c, status, "application/json", text, len, NULL);
    free(text);
}

/* Serializa e envia doc (que é liberado). NULL → 500 internal. */
static void send_json(conn *c, int status, json_value *doc) {
    size_t len = 0;
    char *text = doc ? json_serialize(doc, &len) : NULL;
    json_free(doc);
    if (text == NULL) {
        send_error_code(c, 500, "internal", NULL);
        return;
    }
    send_response(c, status, "application/json", text, len, NULL);
    free(text);
}

/* Responde 200/201 com {"id","username","v":1}. */
static void send_user(conn *c, int status, const auth_user *u, const char *extra) {
    json_value *o = json_new_object();
    json_value *id = json_new_string(u->id, strlen(u->id));
    json_value *name = json_new_string(u->username, strlen(u->username));
    json_value *v = json_new_number(1);
    char *text = NULL;
    size_t len = 0;
    if (o != NULL && id != NULL && name != NULL && v != NULL &&
        json_object_set(o, "id", 2, id) == 0) {
        id = NULL;
        if (json_object_set(o, "username", 8, name) == 0) {
            name = NULL;
            if (json_object_set(o, "v", 1, v) == 0) {
                v = NULL;
                text = json_serialize(o, &len);
            }
        }
    }
    json_free(id);
    json_free(name);
    json_free(v);
    json_free(o);
    if (text == NULL) {
        send_error(c, 500, NULL);
        return;
    }
    send_response(c, status, "application/json", text, len, extra);
    free(text);
}

/*
 * Middleware de sessão: o usuário vem só do cookie notchlog_session (exatamente uma
 * ocorrência, 64 hex). Sem sessão válida responde 401 unauthenticated e devolve false.
 */
static bool require_session(conn *c, const http_request *req, auth_user *out) {
    char token[AUTH_TOKEN_HEX_LEN + 1];
    bool ok = c->s->cfg.auth != NULL &&
              http_cookie_get(req, AUTH_COOKIE_NAME, token, sizeof token) == 1 &&
              strlen(token) == AUTH_TOKEN_HEX_LEN && auth_session_get(c->s->cfg.auth, token, out);
    crypto_wipe(token, sizeof token);
    if (!ok) send_error_code(c, 401, "unauthenticated", NULL);
    return ok;
}

/* Corpo {"username": string, "password": string}. Devolve a árvore (json_free) ou NULL. */
static json_value *parse_credentials(const char *body, size_t blen, const char **user,
                                     size_t *ulen, const char **pw, size_t *plen) {
    json_value *v = json_parse(body ? body : "", blen, NULL, NULL);
    if (v == NULL) return NULL;
    const json_value *u = json_object_get(v, "username"), *p = json_object_get(v, "password");
    if (json_type_of(v) != JSON_OBJECT || u == NULL || p == NULL ||
        json_type_of(u) != JSON_STRING || json_type_of(p) != JSON_STRING) {
        json_free(v);
        return NULL;
    }
    *user = json_string(u, ulen);
    *pw = json_string(p, plen);
    return v;
}

/* Apaga a senha guardada na árvore antes de liberá-la. */
static void free_credentials(json_value *v, const char *pw, size_t plen) {
    if (pw != NULL) crypto_wipe((void *)pw, plen);
    json_free(v);
}

typedef struct {
    const http_request *req;
    const char *body;
    size_t body_len;
    const auth_user *user; /* só em rotas autenticadas */
    const char *id;        /* segmento casado por `:id` ("" se longo demais); NULL sem `:id` */
} api_ctx;

static void api_health(conn *c, const api_ctx *x) {
    (void)x;
    send_response(c, 200, "application/json", HEALTH_BODY, sizeof HEALTH_BODY - 1, NULL);
}

static void api_register(conn *c, const api_ctx *x) {
    const char *user = NULL, *pw = NULL;
    size_t ulen = 0, plen = 0;
    json_value *v = parse_credentials(x->body, x->body_len, &user, &ulen, &pw, &plen);
    if (v == NULL) {
        send_error_code(c, 400, "invalid_body", NULL);
        return;
    }
    auth_user u;
    auth_result r =
        auth_create_user(c->s->cfg.auth, user, ulen, (const uint8_t *)pw, plen, false, &u);
    free_credentials(v, pw, plen);
    switch (r) {
    case AUTH_OK: send_user(c, 201, &u, NULL); break;
    case AUTH_ERR_SIGNUP_DISABLED: send_error_code(c, 403, "signup_disabled", NULL); break;
    case AUTH_ERR_INVALID_USERNAME: send_error_code(c, 400, "invalid_username", NULL); break;
    case AUTH_ERR_INVALID_PASSWORD: send_error_code(c, 400, "invalid_password", NULL); break;
    case AUTH_ERR_USERNAME_TAKEN: send_error_code(c, 409, "username_taken", NULL); break;
    default: send_error(c, 500, NULL); break;
    }
}

static void api_login(conn *c, const api_ctx *x) {
    const char *user = NULL, *pw = NULL;
    size_t ulen = 0, plen = 0;
    json_value *v = parse_credentials(x->body, x->body_len, &user, &ulen, &pw, &plen);
    if (v == NULL) {
        send_error_code(c, 400, "invalid_body", NULL);
        return;
    }
    auth_user u;
    char token[AUTH_TOKEN_HEX_LEN + 1];
    unsigned retry = 0;
    auth *a = c->s->cfg.auth;
    auth_result r = auth_login(a, user, ulen, (const uint8_t *)pw, plen, &u, token, &retry);
    free_credentials(v, pw, plen);
    if (r == AUTH_OK) {
        char cookie[256];
        if (auth_format_set_cookie(a, token, cookie, sizeof cookie) == 0) {
            auth_logout(a, token);
            send_error(c, 500, NULL);
        } else {
            send_user(c, 200, &u, cookie);
        }
        crypto_wipe(cookie, sizeof cookie);
        crypto_wipe(token, sizeof token);
    } else if (r == AUTH_ERR_THROTTLED) {
        char extra[48];
        snprintf(extra, sizeof extra, "Retry-After: %u\r\n", retry < 1 ? 1u : retry);
        send_error_code(c, 429, "too_many_attempts", extra);
    } else if (r == AUTH_ERR_INVALID_CREDENTIALS) {
        send_error_code(c, 401, "invalid_credentials", NULL);
    } else {
        send_error(c, 500, NULL);
    }
}

static void api_logout(conn *c, const api_ctx *x) {
    auth *a = c->s->cfg.auth;
    char token[AUTH_TOKEN_HEX_LEN + 1];
    if (http_cookie_get(x->req, AUTH_COOKIE_NAME, token, sizeof token) == 1)
        auth_logout(a, token); /* token mal formado é ignorado */
    crypto_wipe(token, sizeof token);
    char cookie[160];
    if (auth_format_clear_cookie(a, cookie, sizeof cookie) == 0) {
        send_error(c, 500, NULL);
        return;
    }
    send_response(c, 204, NULL, NULL, 0, cookie);
}

static void api_me(conn *c, const api_ctx *x) { send_user(c, 200, x->user, NULL); }

#ifdef NOTCHLOG_TEST_HOOKS
/* Rota de teste da US4: grava {"v":1,"by":<id>} em users/<id da sessão>/probe.json. O ID vem
 * só de x->user (sessão); corpo, query e cabeçalhos são ignorados de propósito. */
static void api_test_whoami_write(conn *c, const api_ctx *x) {
    storage *st = c->s->cfg.storage;
    const char *id = x->user->id;
    json_value *doc = json_new_object();
    json_value *v = json_new_number(1), *by = json_new_string(id, strlen(id));
    int rc = -1;
    if (doc != NULL && v != NULL && by != NULL && json_object_set(doc, "v", 1, v) == 0) {
        v = NULL;
        if (json_object_set(doc, "by", 2, by) == 0) {
            by = NULL;
            if (storage_user_lock(st, id) == 0) {
                rc = storage_doc_write(st, id, "probe.json", doc);
                storage_user_unlock(st, id);
            }
        }
    }
    json_free(v);
    json_free(by);
    json_free(doc);
    if (rc != 0) {
        send_error(c, 500, NULL);
        return;
    }
    send_user(c, 200, x->user, NULL);
}

static void api_test_mutable(conn *c, const api_ctx *x) { send_user(c, 200, x->user, NULL); }
#endif


/* ------------------------------------------------------------------------------------ */
/* Conteúdo, quiz e configuração (003)                                                   */

#define NO_CACHE "Cache-Control: no-cache\r\n"

static void send_content(conn *c, content_json_kind k) {
    size_t len;
    const char *body = content_json(c->s->cfg.content, k, &len);
    send_response(c, 200, "application/json", body, len, NO_CACHE);
}

static void api_content_all(conn *c, const api_ctx *x) {
    (void)x;
    send_content(c, CONTENT_JSON_ALL);
}

static void api_content_themes(conn *c, const api_ctx *x) {
    (void)x;
    send_content(c, CONTENT_JSON_THEMES);
}

static void api_content_strings(conn *c, const api_ctx *x) {
    (void)x;
    send_content(c, CONTENT_JSON_STRINGS);
}

static void api_content_presets(conn *c, const api_ctx *x) {
    (void)x;
    send_content(c, CONTENT_JSON_PRESETS);
}

static void api_quiz(conn *c, const api_ctx *x) {
    (void)x;
    send_content(c, CONTENT_JSON_QUIZ);
}

/* Erros de config_result que podem sair de config_load/config_save. */
static void send_config_failure(conn *c, config_result r) {
    send_error_code(c, 500, r == CONFIG_ERR_UNREADABLE ? "config_unreadable" : "internal", NULL);
}

/* {"v":1,"config":cfg[,"sobrescritas":sobr]} — sobr é consumido. */
static json_value *wrap_config(const content *ct, const user_config *cfg, json_value *sobr) {
    json_value *o = json_new_object();
    json_value *v = json_new_number(1);
    json_value *doc = config_to_json(ct, cfg);
    bool ok = o != NULL && v != NULL && doc != NULL && json_object_set(o, "v", 1, v) == 0;
    if (ok) v = NULL;
    ok = ok && json_object_set(o, "config", 6, doc) == 0;
    if (ok) doc = NULL;
    if (ok && sobr != NULL) {
        ok = json_object_set(o, "sobrescritas", 12, sobr) == 0;
        if (ok) sobr = NULL;
    }
    json_free(v);
    json_free(doc);
    json_free(sobr);
    if (!ok) {
        json_free(o);
        return NULL;
    }
    return o;
}

/*
 * preview (save = false) e submit (save = true): corpo e respostas validados FORA do lock;
 * depois, sob storage_user_lock(id da sessão): config_load → quiz_apply → quiz_concluido e
 * quiz_respostas → (config_save) → unlock.
 */
static void quiz_run(conn *c, const api_ctx *x, bool save) {
    const content *ct = c->s->cfg.content;
    storage *st = c->s->cfg.storage;
    const char *id = x->user->id;

    json_value *body = json_parse(x->body ? x->body : "", x->body_len, NULL, NULL);
    quiz_answers ans;
    const char *pergunta = NULL;
    quiz_result qr = body ? quiz_parse_answers(ct, body, &ans, &pergunta) : QUIZ_ERR_INVALID_BODY;
    if (qr == QUIZ_ERR_INVALID_ANSWERS) {
        send_error_detail(c, 400, "invalid_answers", "pergunta", pergunta);
        json_free(body);
        return;
    }
    json_free(body);
    if (qr != QUIZ_OK) {
        send_error_code(c, 400, "invalid_body", NULL);
        return;
    }
    json_value *norm = quiz_answers_to_json(ct, &ans);
    if (norm == NULL) {
        send_error_code(c, 500, "internal", NULL);
        return;
    }

    if (storage_user_lock(st, id) != 0) {
        json_free(norm);
        send_error_code(c, 500, "internal", NULL);
        return;
    }
    user_config cur, res;
    bool exists = false;
    uint32_t touched = 0;
    json_value *out = NULL;
    int status = 200;
    const char *code = NULL;
    config_result cr = config_load(ct, st, id, storage_log(st), &cur, &exists);
    if (cr != CONFIG_OK) {
        status = 500;
        code = cr == CONFIG_ERR_UNREADABLE ? "config_unreadable" : "internal";
    } else {
        qr = quiz_apply(ct, &ans, &cur, &res, &touched);
        if (qr == QUIZ_ERR_INVALID_RESULT) {
            status = 422;
            code = "invalid_quiz_result";
        } else if (qr != QUIZ_OK) {
            status = 500;
            code = "internal";
        } else {
            res.quiz_concluido = true;
            json_free(res.quiz_respostas);
            res.quiz_respostas = norm;
            norm = NULL;
            if (save) {
                if (config_save(ct, st, id, &res) != CONFIG_OK) {
                    status = 500;
                    code = "internal";
                } else {
                    out = wrap_config(ct, &res, NULL);
                }
            } else {
                out = wrap_config(ct, &res,
                                  quiz_overwrites(ct, &cur, &res, touched, exists));
            }
            config_clear(&res);
        }
        config_clear(&cur);
    }
    storage_user_unlock(st, id);
    json_free(norm);

    if (code != NULL) send_error_code(c, status, code, NULL);
    else send_json(c, 200, out);
}

static void api_quiz_preview(conn *c, const api_ctx *x) { quiz_run(c, x, false); }

static void api_quiz_submit(conn *c, const api_ctx *x) { quiz_run(c, x, true); }

static void api_config_get(conn *c, const api_ctx *x) {
    const content *ct = c->s->cfg.content;
    storage *st = c->s->cfg.storage;
    const char *id = x->user->id;
    if (storage_user_lock(st, id) != 0) {
        send_error_code(c, 500, "internal", NULL);
        return;
    }
    user_config cur;
    config_result r = config_load(ct, st, id, storage_log(st), &cur, NULL);
    storage_user_unlock(st, id);
    if (r != CONFIG_OK) {
        send_config_failure(c, r);
        return;
    }
    json_value *doc = config_to_json(ct, &cur);
    config_clear(&cur);
    send_json(c, 200, doc);
}

static void api_config_put(conn *c, const api_ctx *x) {
    const content *ct = c->s->cfg.content;
    storage *st = c->s->cfg.storage;
    const char *id = x->user->id;

    json_value *body = json_parse(x->body ? x->body : "", x->body_len, NULL, NULL);
    if (body == NULL) {
        send_error_code(c, 400, "invalid_body", NULL);
        return;
    }
    user_config next;
    char fbuf[96];
    const char *campo = NULL;
    config_result r = config_from_put(ct, body, &next, fbuf, sizeof fbuf, &campo);
    if (r != CONFIG_OK) {
        /* campo pode apontar para fbuf ou texto estático, nunca para body. */
        json_free(body);
        if (r == CONFIG_ERR_INTERNAL) send_error_code(c, 500, "internal", NULL);
        else send_error_detail(c, 400, config_result_code(r), "campo", campo);
        return;
    }
    json_free(body);

    if (storage_user_lock(st, id) != 0) {
        config_clear(&next);
        send_error_code(c, 500, "internal", NULL);
        return;
    }
    user_config cur;
    json_value *doc = NULL;
    r = config_load(ct, st, id, storage_log(st), &cur, NULL);
    if (r == CONFIG_OK) {
        /* Os campos do quiz só mudam pelo quiz: preserva os gravados. */
        next.quiz_concluido = cur.quiz_concluido;
        json_free(next.quiz_respostas);
        next.quiz_respostas = cur.quiz_respostas;
        cur.quiz_respostas = NULL;
        config_clear(&cur);
        r = config_save(ct, st, id, &next);
        if (r == CONFIG_OK) doc = config_to_json(ct, &next);
    }
    storage_user_unlock(st, id);
    config_clear(&next);
    if (r != CONFIG_OK) {
        send_config_failure(c, r);
        return;
    }
    send_json(c, 200, doc);
}

/* ------------------------------------------------------------------------------------ */
/* Hábitos e registros (contracts/http-habits.md). Nenhum lock é tomado aqui: habits.c toma
 * storage_user_lock por operação, e a resposta (independente do estado) é enviada sem lock. */

/* Erro de hábitos: código e status de habits.h; campo vazio ou NULL → sem detalhe. */
static void send_habits_error(conn *c, habits_result r, const char *campo) {
    const char *code = habits_result_code(r);
    int status = habits_result_status(r);
    if (campo != NULL && campo[0] != '\0') send_error_detail(c, status, code, "campo", campo);
    else send_error_code(c, status, code, NULL);
}

/* Envia out com ok_status se r == HABITS_OK; senão o erro (out é liberado em qualquer caso). */
static void habits_reply(conn *c, habits_result r, json_value *out, const habits_error *e,
                         int ok_status) {
    if (r == HABITS_OK) {
        send_json(c, ok_status, out);
        return;
    }
    json_free(out);
    send_habits_error(c, r, e != NULL ? e->campo : NULL);
}

/* `:id` com formato de ID? Senão responde 404 com nf e devolve false. */
static bool habits_id_ok(conn *c, const api_ctx *x, habits_result nf) {
    if (x->id != NULL && storage_valid_id(x->id)) return true;
    send_habits_error(c, nf, NULL);
    return false;
}

/* Corpo JSON da requisição; NULL → já respondeu 400 invalid_body. */
static json_value *json_body(conn *c, const api_ctx *x) {
    json_value *v = json_parse(x->body ? x->body : "", x->body_len, NULL, NULL);
    if (v == NULL) send_habits_error(c, HABITS_ERR_INVALID_BODY, NULL);
    return v;
}

/* Parâmetro de query. Devolve 1 (presente, em out), 0 (ausente) ou −1 (já respondeu
 * invalid_query: repetido, malformado ou longo demais). */
static int query_param(conn *c, const api_ctx *x, const char *name, char *out, size_t cap) {
    int n = http_query_get(x->req->target, x->req->target_len, name, out, cap);
    if (n == 0) return 0;
    if (n == 1) return 1;
    send_habits_error(c, HABITS_ERR_INVALID_QUERY, name);
    return -1;
}

/* Data na query. required: ausente → invalid_range. Devolve 1 (em *out), 0 (ausente e
 * opcional) ou −1 (erro já respondido: invalid_query, invalid_range ou invalid_date). */
static int query_date(conn *c, const api_ctx *x, const char *name, bool required,
                      cal_day *out) {
    char buf[32];
    int n = query_param(c, x, name, buf, sizeof buf);
    if (n < 0) return -1;
    if (n == 0) {
        if (!required) return 0;
        send_habits_error(c, HABITS_ERR_INVALID_RANGE, name);
        return -1;
    }
    if (!cal_parse(buf, strlen(buf), out)) {
        send_habits_error(c, HABITS_ERR_INVALID_DATE, name);
        return -1;
    }
    return 1;
}

static void api_habits_list(conn *c, const api_ctx *x) {
    json_value *out = NULL;
    habits_result r = habits_list(c->s->cfg.habits, x->user->id, &out);
    habits_reply(c, r, out, NULL, 200);
}

static void api_habits_create(conn *c, const api_ctx *x) {
    json_value *body = json_body(c, x);
    if (body == NULL) return;
    json_value *out = NULL;
    habits_error e = {{0}};
    habits_result r = habits_create(c->s->cfg.habits, x->user->id, body, &out, &e);
    json_free(body);
    habits_reply(c, r, out, &e, 201);
}

static void api_habit_get(conn *c, const api_ctx *x) {
    if (!habits_id_ok(c, x, HABITS_ERR_HABIT_NOT_FOUND)) return;
    json_value *out = NULL;
    habits_result r = habits_get(c->s->cfg.habits, x->user->id, x->id, &out);
    habits_reply(c, r, out, NULL, 200);
}

static void api_habit_put(conn *c, const api_ctx *x) {
    if (!habits_id_ok(c, x, HABITS_ERR_HABIT_NOT_FOUND)) return;
    json_value *body = json_body(c, x);
    if (body == NULL) return;
    json_value *out = NULL;
    habits_error e = {{0}};
    habits_result r = habits_update(c->s->cfg.habits, x->user->id, x->id, body, &out, &e);
    json_free(body);
    habits_reply(c, r, out, &e, 200);
}

static void api_habit_archive(conn *c, const api_ctx *x) {
    if (!habits_id_ok(c, x, HABITS_ERR_HABIT_NOT_FOUND)) return;
    json_value *out = NULL; /* corpo ignorado */
    habits_result r = habits_archive(c->s->cfg.habits, x->user->id, x->id, &out);
    habits_reply(c, r, out, NULL, 200);
}

static void api_entries_list(conn *c, const api_ctx *x) {
    if (!habits_id_ok(c, x, HABITS_ERR_HABIT_NOT_FOUND)) return;
    cal_day from = 0, to = 0;
    int hf = query_date(c, x, "from", false, &from);
    if (hf < 0) return;
    int ht = query_date(c, x, "to", false, &to);
    if (ht < 0) return;
    json_value *out = NULL;
    habits_result r = habits_entries(c->s->cfg.habits, x->user->id, x->id, hf ? &from : NULL,
                                     ht ? &to : NULL, &out);
    habits_reply(c, r, out, NULL, 200);
}

static void api_entry_add(conn *c, const api_ctx *x) {
    if (!habits_id_ok(c, x, HABITS_ERR_HABIT_NOT_FOUND)) return;
    json_value *body = json_body(c, x);
    if (body == NULL) return;
    json_value *out = NULL;
    habits_error e = {{0}};
    habits_result r = habits_entry_add(c->s->cfg.habits, x->user->id, x->id, body, &out, &e);
    json_free(body);
    habits_reply(c, r, out, &e, 201);
}

static void api_entry_put(conn *c, const api_ctx *x) {
    if (!habits_id_ok(c, x, HABITS_ERR_ENTRY_NOT_FOUND)) return;
    json_value *body = json_body(c, x);
    if (body == NULL) return;
    json_value *out = NULL;
    habits_error e = {{0}};
    habits_result r = habits_entry_update(c->s->cfg.habits, x->user->id, x->id, body, &out, &e);
    json_free(body);
    habits_reply(c, r, out, &e, 200);
}

static void api_entry_delete(conn *c, const api_ctx *x) {
    if (!habits_id_ok(c, x, HABITS_ERR_ENTRY_NOT_FOUND)) return;
    habits_result r = habits_entry_delete(c->s->cfg.habits, x->user->id, x->id);
    if (r == HABITS_OK) send_response(c, 204, NULL, NULL, 0, NULL);
    else send_habits_error(c, r, NULL);
}

static void api_habit_calendar(conn *c, const api_ctx *x) {
    if (!habits_id_ok(c, x, HABITS_ERR_HABIT_NOT_FOUND)) return;
    cal_day from, to, ref;
    if (query_date(c, x, "from", true, &from) < 0) return;
    if (query_date(c, x, "to", true, &to) < 0) return;
    int hr = query_date(c, x, "ref", false, &ref);
    if (hr < 0) return;
    if (hr == 0) ref = to;
    json_value *out = NULL;
    habits_result r = habits_calendar(c->s->cfg.habits, x->user->id, x->id, from, to, ref, &out);
    habits_reply(c, r, out, NULL, 200);
}

static void api_habit_series(conn *c, const api_ctx *x) {
    if (!habits_id_ok(c, x, HABITS_ERR_HABIT_NOT_FOUND)) return;
    cal_day from, to;
    if (query_date(c, x, "from", true, &from) < 0) return;
    if (query_date(c, x, "to", true, &to) < 0) return;
    char bucket[16], op[16], field[512], item[512];
    int hb = query_param(c, x, "bucket", bucket, sizeof bucket);
    if (hb < 0) return;
    cal_period p;
    if (hb == 1 && strcmp(bucket, "week") == 0) {
        p = CAL_WEEK;
    } else if (hb == 1 && strcmp(bucket, "month") == 0) {
        p = CAL_MONTH;
    } else {
        send_habits_error(c, HABITS_ERR_INVALID_QUERY, "bucket");
        return;
    }
    int hf = query_param(c, x, "field", field, sizeof field);
    if (hf < 0) return;
    int ho = query_param(c, x, "op", op, sizeof op);
    if (ho < 0) return;
    int hi = query_param(c, x, "item", item, sizeof item);
    if (hi < 0) return;
    measure_query q = {0};
    if (ho == 1) {
        if (strcmp(op, "sum") == 0) {
            q.op = MEASURE_OP_SUM;
        } else if (strcmp(op, "max") == 0) {
            q.op = MEASURE_OP_MAX;
        } else {
            send_habits_error(c, HABITS_ERR_INVALID_QUERY, "op");
            return;
        }
    }
    if (hf == 0 && (ho == 1 || hi == 1)) {
        send_habits_error(c, HABITS_ERR_INVALID_QUERY, ho == 1 ? "op" : "item");
        return;
    }
    if (hf == 1) q.field = field;
    if (hi == 1) q.item = item;
    json_value *out = NULL;
    habits_result r =
        habits_series(c->s->cfg.habits, x->user->id, x->id, p, from, to, &q, &out);
    habits_reply(c, r, out, NULL, 200);
}

/* ------------------------------------------------------------------------------------ */
/* Projetos e tarefas (specs/005-projects-tasks/contracts/http-projects.md). Como nos hábitos,
 * nenhum lock é tomado aqui: projects.c toma storage_user_lock por operação. */

static void send_projects_error(conn *c, projects_result r, const char *campo) {
    const char *code = projects_result_code(r);
    int status = projects_result_status(r);
    if (campo != NULL && campo[0] != '\0') send_error_detail(c, status, code, "campo", campo);
    else send_error_code(c, status, code, NULL);
}

/* Envia out com ok_status se r == PROJECTS_OK; senão o erro (out é liberado em qualquer caso). */
static void projects_reply(conn *c, projects_result r, json_value *out, const projects_error *e,
                           int ok_status) {
    if (r == PROJECTS_OK) {
        send_json(c, ok_status, out);
        return;
    }
    json_free(out);
    send_projects_error(c, r, e != NULL ? e->campo : NULL);
}

/* `:id` com formato de ID? Senão responde 404 com nf e devolve false. */
static bool projects_id_ok(conn *c, const api_ctx *x, projects_result nf) {
    if (x->id != NULL && storage_valid_id(x->id)) return true;
    send_projects_error(c, nf, NULL);
    return false;
}

static void api_projects_list(conn *c, const api_ctx *x) {
    json_value *out = NULL;
    projects_result r = projects_list(c->s->cfg.projects, x->user->id, &out);
    projects_reply(c, r, out, NULL, 200);
}

static void api_projects_create(conn *c, const api_ctx *x) {
    json_value *body = json_body(c, x);
    if (body == NULL) return;
    json_value *out = NULL;
    projects_error e = {{0}};
    projects_result r = projects_create(c->s->cfg.projects, x->user->id, body, &out, &e);
    json_free(body);
    projects_reply(c, r, out, &e, 201);
}

/* Projeto e tarefas de projects.c, hábitos vinculados de habits.c: duas leituras (research R3 da
 * 005), sem corpo parcial se uma falhar. */
static void api_project_get(conn *c, const api_ctx *x) {
    if (!projects_id_ok(c, x, PROJECTS_ERR_PROJECT_NOT_FOUND)) return;
    json_value *out = NULL;
    projects_result r = projects_get(c->s->cfg.projects, x->user->id, x->id, &out);
    if (r != PROJECTS_OK) {
        projects_reply(c, r, out, NULL, 200);
        return;
    }
    json_value *vinculados = NULL;
    habits_result hr = habits_linked(c->s->cfg.habits, x->user->id, x->id, &vinculados);
    if (hr == HABITS_OK) json_object_put(&out, "habitos", vinculados);
    habits_reply(c, hr, out, NULL, 200);
}

static void api_project_put(conn *c, const api_ctx *x) {
    if (!projects_id_ok(c, x, PROJECTS_ERR_PROJECT_NOT_FOUND)) return;
    json_value *body = json_body(c, x);
    if (body == NULL) return;
    json_value *out = NULL;
    projects_error e = {{0}};
    projects_result r = projects_update(c->s->cfg.projects, x->user->id, x->id, body, &out, &e);
    json_free(body);
    projects_reply(c, r, out, &e, 200);
}

/* Valor do filtro `status` da query como task_status, ou −1. */
static int task_status_from(const char *v) {
    static const char *const names[] = {
        [TASK_ABERTA] = "aberta", [TASK_CONCLUIDA] = "concluida", [TASK_DESCARTADA] = "descartada"};
    for (int i = 0; i < 3; i++)
        if (strcmp(v, names[i]) == 0) return i;
    return -1;
}

static void api_tasks_list(conn *c, const api_ctx *x) {
    char pid[64], un[8], st[16];
    int hp = query_param(c, x, "project_id", pid, sizeof pid);
    if (hp < 0) return;
    int hu = query_param(c, x, "unassigned", un, sizeof un);
    if (hu < 0) return;
    int hs = query_param(c, x, "status", st, sizeof st);
    if (hs < 0) return;
    int status = hs == 1 ? task_status_from(st) : 0;
    const char *bad = NULL;
    if (hp == 1 && !storage_valid_id(pid)) bad = "project_id";
    else if (hu == 1 && (hp == 1 || strcmp(un, "1") != 0)) bad = "unassigned";
    else if (status < 0) bad = "status";
    if (bad != NULL) {
        send_projects_error(c, PROJECTS_ERR_INVALID_QUERY, bad);
        return;
    }
    task_status wanted = (task_status)status;
    tasks_filter f = {.projeto_id = hp == 1 ? pid : NULL,
                      .avulsas = hu == 1,
                      .status = hs == 1 ? &wanted : NULL};
    json_value *out = NULL;
    projects_result r = tasks_list(c->s->cfg.projects, x->user->id, &f, &out);
    projects_reply(c, r, out, NULL, 200);
}

static void api_tasks_create(conn *c, const api_ctx *x) {
    json_value *body = json_body(c, x);
    if (body == NULL) return;
    json_value *out = NULL;
    projects_error e = {{0}};
    projects_result r = tasks_create(c->s->cfg.projects, x->user->id, body, &out, &e);
    json_free(body);
    projects_reply(c, r, out, &e, 201);
}

static void api_task_put(conn *c, const api_ctx *x) {
    if (!projects_id_ok(c, x, PROJECTS_ERR_TASK_NOT_FOUND)) return;
    json_value *body = json_body(c, x);
    if (body == NULL) return;
    json_value *out = NULL;
    projects_error e = {{0}};
    projects_result r = tasks_update(c->s->cfg.projects, x->user->id, x->id, body, &out, &e);
    json_free(body);
    projects_reply(c, r, out, &e, 200);
}

static void api_project_history(conn *c, const api_ctx *x) {
    if (!projects_id_ok(c, x, PROJECTS_ERR_PROJECT_NOT_FOUND)) return;
    cal_day date;
    if (query_date(c, x, "date", true, &date) < 0) return;
    json_value *out = NULL;
    projects_result r = projects_history(c->s->cfg.projects, x->user->id, x->id, date, &out);
    projects_reply(c, r, out, NULL, 200);
}

/* Hábitos e tarefas do dia: duas leituras, cada uma consistente em si (research R3 da 005). Se uma
 * falhar, a resposta é o erro dela, sem corpo parcial. */
static void api_today(conn *c, const api_ctx *x) {
    cal_day date;
    if (query_date(c, x, "date", true, &date) < 0) return;
    json_value *out = NULL;
    habits_result r = habits_today(c->s->cfg.habits, x->user->id, date, &out);
    if (r != HABITS_OK) {
        habits_reply(c, r, out, NULL, 200);
        return;
    }
    json_value *tarefas = NULL;
    projects_result pr = projects_today(c->s->cfg.projects, x->user->id, date, &tarefas);
    if (pr == PROJECTS_OK) json_object_put(&out, "tarefas", tarefas);
    projects_reply(c, pr, out, NULL, 200);
}

typedef enum {
    NEEDS_NOTHING,
    NEEDS_AUTH,
    NEEDS_AUTH_AND_STORAGE,
    NEEDS_CONTENT, /* só cfg.content */
    NEEDS_ALL,     /* cfg.content + cfg.auth + cfg.storage */
    NEEDS_HABITS,  /* cfg.auth + cfg.habits */
    NEEDS_PROJECTS /* cfg.auth + cfg.habits + cfg.projects */
} route_needs;

typedef struct {
    const char *path;
    const char *method;
    route_needs needs;   /* contexto que precisa estar configurado; senão a rota não existe */
    bool session;        /* exige sessão (401 antes de ler o corpo) */
    bool signup_gate;    /* 403 signup_disabled logo após o 415 */
    void (*fn)(conn *c, const api_ctx *x);
} api_route;

static const api_route api_routes[] = {
    {"/api/health", "GET", NEEDS_NOTHING, false, false, api_health},
    {"/api/auth/register", "POST", NEEDS_AUTH, false, true, api_register},
    {"/api/auth/login", "POST", NEEDS_AUTH, false, false, api_login},
    {"/api/auth/logout", "POST", NEEDS_AUTH, false, false, api_logout},
    {"/api/auth/me", "GET", NEEDS_AUTH, true, false, api_me},
    {"/api/content", "GET", NEEDS_CONTENT, false, false, api_content_all},
    {"/api/content/themes", "GET", NEEDS_CONTENT, false, false, api_content_themes},
    {"/api/content/strings", "GET", NEEDS_CONTENT, false, false, api_content_strings},
    {"/api/content/presets", "GET", NEEDS_CONTENT, false, false, api_content_presets},
    {"/api/quiz", "GET", NEEDS_ALL, true, false, api_quiz},
    {"/api/quiz/preview", "POST", NEEDS_ALL, true, false, api_quiz_preview},
    {"/api/quiz/submit", "POST", NEEDS_ALL, true, false, api_quiz_submit},
    {"/api/config", "GET", NEEDS_ALL, true, false, api_config_get},
    {"/api/config", "PUT", NEEDS_ALL, true, false, api_config_put},
    {"/api/habits", "GET", NEEDS_HABITS, true, false, api_habits_list},
    {"/api/habits", "POST", NEEDS_HABITS, true, false, api_habits_create},
    {"/api/habits/:id", "GET", NEEDS_HABITS, true, false, api_habit_get},
    {"/api/habits/:id", "PUT", NEEDS_HABITS, true, false, api_habit_put},
    {"/api/habits/:id/archive", "POST", NEEDS_HABITS, true, false, api_habit_archive},
    {"/api/habits/:id/entries", "GET", NEEDS_HABITS, true, false, api_entries_list},
    {"/api/habits/:id/entries", "POST", NEEDS_HABITS, true, false, api_entry_add},
    {"/api/habits/:id/calendar", "GET", NEEDS_HABITS, true, false, api_habit_calendar},
    {"/api/habits/:id/series", "GET", NEEDS_HABITS, true, false, api_habit_series},
    {"/api/entries/:id", "PUT", NEEDS_HABITS, true, false, api_entry_put},
    {"/api/entries/:id", "DELETE", NEEDS_HABITS, true, false, api_entry_delete},
    {"/api/projects", "GET", NEEDS_PROJECTS, true, false, api_projects_list},
    {"/api/projects", "POST", NEEDS_PROJECTS, true, false, api_projects_create},
    {"/api/projects/:id", "GET", NEEDS_PROJECTS, true, false, api_project_get},
    {"/api/projects/:id", "PUT", NEEDS_PROJECTS, true, false, api_project_put},
    {"/api/projects/:id/history", "GET", NEEDS_PROJECTS, true, false, api_project_history},
    {"/api/tasks", "GET", NEEDS_PROJECTS, true, false, api_tasks_list},
    {"/api/tasks", "POST", NEEDS_PROJECTS, true, false, api_tasks_create},
    {"/api/tasks/:id", "PUT", NEEDS_PROJECTS, true, false, api_task_put},
    {"/api/today", "GET", NEEDS_PROJECTS, true, false, api_today},
#ifdef NOTCHLOG_TEST_HOOKS
    {"/api/_test/whoami-write", "POST", NEEDS_AUTH_AND_STORAGE, true, false,
     api_test_whoami_write},
    {"/api/_test/mutable", "PUT", NEEDS_AUTH_AND_STORAGE, true, false, api_test_mutable},
    {"/api/_test/mutable", "PATCH", NEEDS_AUTH_AND_STORAGE, true, false, api_test_mutable},
    {"/api/_test/mutable", "DELETE", NEEDS_AUTH_AND_STORAGE, true, false, api_test_mutable},
#endif
};

static bool route_available(const server *s, const api_route *r) {
    switch (r->needs) {
    case NEEDS_AUTH: return s->cfg.auth != NULL;
    case NEEDS_AUTH_AND_STORAGE: return s->cfg.auth != NULL && s->cfg.storage != NULL;
    case NEEDS_CONTENT: return s->cfg.content != NULL;
    case NEEDS_ALL:
        return s->cfg.content != NULL && s->cfg.auth != NULL && s->cfg.storage != NULL;
    case NEEDS_HABITS: return s->cfg.auth != NULL && s->cfg.habits != NULL;
    case NEEDS_PROJECTS:
        return s->cfg.auth != NULL && s->cfg.habits != NULL && s->cfg.projects != NULL;
    default: return true;
    }
}

static bool is_mutating(const char *m) {
    return strcmp(m, "POST") == 0 || strcmp(m, "PUT") == 0 || strcmp(m, "PATCH") == 0 ||
           strcmp(m, "DELETE") == 0;
}

/*
 * Casa path com o padrão segmento a segmento; ":id" aceita qualquer segmento não vazio, copiado
 * para id ("" se não couber: o handler responde 404). Sem ":id" no padrão, id fica intocado.
 */
static bool path_match(const char *pat, const char *path, char *id, size_t cap) {
    while (*pat != '\0' && *path != '\0') {
        if (strncmp(pat, ":id", 3) == 0 && (pat[3] == '/' || pat[3] == '\0')) {
            size_t n = strcspn(path, "/");
            if (n == 0) return false;
            if (n < cap) {
                memcpy(id, path, n);
                id[n] = '\0';
            } else {
                id[0] = '\0';
            }
            pat += 3;
            path += n;
            continue;
        }
        if (*pat != *path) return false;
        pat++;
        path++;
    }
    return *pat == '\0' && *path == '\0';
}

/* Ordem de contracts/http-auth.md: 404 → 405 → 415 → (403 do cadastro) → 401 → handler. */
static void route_api(conn *c, const http_request *req, const char *path, const char *body,
                      size_t blen) {
    const api_route *match = NULL;
    char allow[96] = "Allow: ";
    bool path_found = false;
    char id[40] = "";
    bool has_id = false;
    for (size_t i = 0; i < sizeof api_routes / sizeof api_routes[0]; i++) {
        const api_route *r = &api_routes[i];
        if (!route_available(c->s, r) || !path_match(r->path, path, id, sizeof id)) continue;
        has_id = strstr(r->path, ":id") != NULL;
        if (path_found) strcat(allow, ", ");
        strcat(allow, r->method);
        path_found = true;
        if (strcmp(r->method, req->method) == 0) match = r;
    }
    if (!path_found) {
        send_error(c, 404, NULL);
        return;
    }
    if (match == NULL) {
        strcat(allow, "\r\n");
        send_error(c, 405, allow);
        return;
    }
    if (is_mutating(req->method) && !http_is_json_content_type(req)) {
        send_error_code(c, 415, "unsupported_media_type", NULL);
        return;
    }
    if (match->signup_gate && !auth_get_config(c->s->cfg.auth)->allow_signup) {
        send_error_code(c, 403, "signup_disabled", NULL);
        return;
    }
    auth_user user;
    api_ctx x = {.req = req, .body = body, .body_len = blen, .user = NULL,
                 .id = has_id ? id : NULL};
    if (match->session) {
        if (!require_session(c, req, &user)) return;
        x.user = &user;
    }
    match->fn(c, &x);
}

static void route(conn *c, const http_request *req, const char *body, size_t blen) {
    char *path = malloc(req->target_len + 1);
    if (path == NULL) {
        send_error(c, 500, NULL);
        return;
    }
    if (http_decode_path(req->target, req->target_len, path, req->target_len + 1) != 0) {
        send_error(c, 400, NULL);
    } else if (strncmp(path, "/api/", 5) == 0) {
        route_api(c, req, path, body, blen);
    } else {
        serve_static(c, req->method, path);
    }
    free(path);
}

/* Atende uma conexão inteira. Não fecha o fd (a worker fecha). */
static void handle_connection(server *s, int fd) {
    conn c = {.s = s, .fd = fd, .t0 = now_ms()};
    const http_limits *lim = &s->cfg.limits;
    size_t cap = lim->max_head + 1;
    char *buf = malloc(cap);
    char *body = NULL;
    http_request *req = malloc(sizeof *req);
    bool have_req = false;
    size_t len = 0;

    set_timeout(fd, SO_SNDTIMEO, s->cfg.read_timeout_ms);
    if (buf == NULL || req == NULL) {
        send_error(&c, 500, NULL);
        goto done;
    }

    for (;;) {
        if (len >= cap) { /* não deveria ocorrer: o parser rejeita antes */
            send_error(&c, 431, NULL);
            goto done;
        }
        ssize_t r = recv_deadline(&c, buf + len, cap - len);
        if (r == RECV_TIMEOUT) {
            if (len > 0) send_error(&c, 408, NULL);
            goto done;
        }
        if (r < 0) goto done;
        len += (size_t)r;
        int st = 0;
        http_parse_result pr = http_parse_head(buf, len, lim, req, &st);
        if (pr == HTTP_PARSE_OK) break;
        if (pr == HTTP_PARSE_ERROR) {
            send_error(&c, st, NULL);
            goto done;
        }
    }
    have_req = true;
    c.head_only = strcmp(req->method, "HEAD") == 0;

    if (req->has_content_length && req->content_length > 0) {
        size_t cl = req->content_length;
        body = malloc(cl);
        if (body == NULL) {
            send_error(&c, 500, NULL);
            goto done;
        }
        size_t have = len - req->head_len;
        if (have > cl) have = cl;
        memcpy(body, buf + req->head_len, have);
        while (have < cl) {
            ssize_t r = recv_deadline(&c, body + have, cl - have);
            if (r == RECV_TIMEOUT) {
                send_error(&c, 408, NULL);
                goto done;
            }
            if (r < 0) goto done;
            have += (size_t)r;
        }
    }

    route(&c, req, body, req->has_content_length ? req->content_length : 0);

done:
    if (c.status != 0 && !c.aborted) linger_drain(fd, s->cfg.read_timeout_ms);
    if (have_req)
        log_request(&c, req->method, req->target, req->target_len);
    else
        log_request(&c, NULL, NULL, 0);
    /* O corpo e a cabeça podem conter senhas: apagar antes de liberar. */
    if (body != NULL) crypto_wipe(body, req->content_length);
    if (buf != NULL) crypto_wipe(buf, len);
    free(body);
    free(req);
    free(buf);
}

/* ------------------------------------------------------------------------------------ */
/* Threads                                                                               */

static void *worker_main(void *arg) {
    worker_arg *wa = arg;
    server *s = wa->s;
    for (;;) {
        pthread_mutex_lock(&s->mu);
        while (s->qcount == 0 && !s->closed) pthread_cond_wait(&s->not_empty, &s->mu);
        if (s->closed) {
            while (s->qcount > 0) {
                close(s->queue[s->qhead]);
                s->qhead = (s->qhead + 1) % QUEUE_CAP;
                s->qcount--;
            }
            pthread_mutex_unlock(&s->mu);
            break;
        }
        int fd = s->queue[s->qhead];
        s->qhead = (s->qhead + 1) % QUEUE_CAP;
        s->qcount--;
        s->active_fd[wa->idx] = fd;
        pthread_cond_signal(&s->not_full);
        pthread_mutex_unlock(&s->mu);

        handle_connection(s, fd);

        pthread_mutex_lock(&s->mu);
        s->active_fd[wa->idx] = -1;
        pthread_mutex_unlock(&s->mu);
        close(fd);
    }
    return NULL;
}

static void *acceptor_main(void *arg) {
    server *s = arg;
    struct pollfd fds[2] = {{.fd = s->listen_fd, .events = POLLIN},
                            {.fd = s->pipe_r, .events = POLLIN}};
    for (;;) {
        int pr = poll(fds, 2, -1);
        if (pr < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (fds[1].revents != 0) break;
        if (!(fds[0].revents & POLLIN)) continue;

        int c = accept(s->listen_fd, NULL, NULL);
        if (c < 0) {
            if (errno == EMFILE || errno == ENFILE || errno == ENOBUFS || errno == ENOMEM) {
                struct timespec ts = {0, 50 * 1000 * 1000};
                nanosleep(&ts, NULL);
            }
            continue;
        }
        set_cloexec(c);
        set_nonblock(c, false);
        int one = 1; /* cabeça e corpo saem em send()s separados: sem Nagle */
        setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);

        pthread_mutex_lock(&s->mu);
        while (s->qcount == QUEUE_CAP && !s->closed) pthread_cond_wait(&s->not_full, &s->mu);
        if (s->closed) {
            pthread_mutex_unlock(&s->mu);
            close(c);
            continue;
        }
        s->queue[(s->qhead + s->qcount) % QUEUE_CAP] = c;
        s->qcount++;
        pthread_cond_signal(&s->not_empty);
        pthread_mutex_unlock(&s->mu);
    }
    return NULL;
}

/* ------------------------------------------------------------------------------------ */
/* Ciclo de vida                                                                         */

void server_config_default(server_config *cfg) {
    cfg->bind_addr = "127.0.0.1";
    cfg->port = 8080;
    cfg->threads = MIN_THREADS;
    cfg->web_root = "web";
    cfg->vendor_root = "third_party/vue";
    cfg->read_timeout_ms = 5000;
    cfg->request_deadline_ms = 10000;
    http_limits_default(&cfg->limits);
    cfg->log = stderr;
    cfg->auth = NULL;
    cfg->storage = NULL;
    cfg->content = NULL;
    cfg->habits = NULL;
}

uint16_t server_port(const server *s) { return s->port; }

/* Para e junta as threads já criadas e libera tudo. Preserva errno. */
static void teardown(server *s) {
    int saved = errno;
    if (s->sync_inited) {
        pthread_mutex_lock(&s->mu);
        s->closed = true;
        for (unsigned i = 0; i < MAX_THREADS; i++)
            if (s->active_fd[i] >= 0) shutdown(s->active_fd[i], SHUT_RD);
        pthread_cond_broadcast(&s->not_empty);
        pthread_cond_broadcast(&s->not_full);
        pthread_mutex_unlock(&s->mu);
    }
    if (s->acceptor_started) {
        char b = 'x';
        while (write(s->pipe_w, &b, 1) < 0 && errno == EINTR) {
        }
        pthread_join(s->acceptor, NULL);
    }
    for (unsigned i = 0; i < s->workers_started; i++) pthread_join(s->workers[i], NULL);
    if (s->sync_inited) {
        pthread_cond_destroy(&s->not_full);
        pthread_cond_destroy(&s->not_empty);
        pthread_mutex_destroy(&s->mu);
    }

    if (s->listen_fd >= 0) close(s->listen_fd);
    if (s->pipe_r >= 0) close(s->pipe_r);
    if (s->pipe_w >= 0) close(s->pipe_w);
    free(s->bind_addr);
    free(s->web_real);
    free(s->vendor_real);
    free(s);
    errno = saved;
}

static void report(const server_config *cfg, const char *stage) {
    int saved = errno;
    if (cfg->log != NULL) fprintf(cfg->log, "notchlog: %s: %s\n", stage, strerror(saved));
    errno = saved;
}

static char *resolve_dir(const char *path) {
    char *r = realpath(path, NULL);
    if (r == NULL) return NULL;
    struct stat st;
    if (stat(r, &st) != 0 || !S_ISDIR(st.st_mode)) {
        free(r);
        errno = ENOTDIR;
        return NULL;
    }
    return r;
}

int server_start(const server_config *cfg, server **out) {
    if (out != NULL) *out = NULL;
    if (cfg == NULL || out == NULL || cfg->bind_addr == NULL || cfg->web_root == NULL ||
        cfg->vendor_root == NULL || cfg->threads < MIN_THREADS || cfg->threads > MAX_THREADS ||
        cfg->read_timeout_ms <= 0 || cfg->request_deadline_ms < cfg->read_timeout_ms ||
        cfg->limits.max_head == 0) {
        errno = EINVAL;
        if (cfg != NULL) report(cfg, "configuração inválida");
        return -1;
    }

    struct sockaddr_storage ss;
    memset(&ss, 0, sizeof ss);
    socklen_t sslen;
    struct sockaddr_in *v4 = (struct sockaddr_in *)&ss;
    struct sockaddr_in6 *v6 = (struct sockaddr_in6 *)&ss;
    if (inet_pton(AF_INET, cfg->bind_addr, &v4->sin_addr) == 1) {
        v4->sin_family = AF_INET;
        v4->sin_port = htons(cfg->port);
        sslen = sizeof *v4;
    } else if (inet_pton(AF_INET6, cfg->bind_addr, &v6->sin6_addr) == 1) {
        v6->sin6_family = AF_INET6;
        v6->sin6_port = htons(cfg->port);
        sslen = sizeof *v6;
    } else {
        errno = EINVAL;
        report(cfg, "endereço de bind inválido");
        return -1;
    }

    server *s = calloc(1, sizeof *s);
    if (s == NULL) return -1;
    s->cfg = *cfg;
    s->listen_fd = s->pipe_r = s->pipe_w = -1;
    for (unsigned i = 0; i < MAX_THREADS; i++) s->active_fd[i] = -1;

    s->bind_addr = strdup(cfg->bind_addr);
    if (s->bind_addr == NULL) goto fail;
    s->cfg.bind_addr = s->bind_addr;
    s->web_real = resolve_dir(cfg->web_root);
    if (s->web_real == NULL) {
        report(cfg, cfg->web_root);
        goto fail;
    }
    s->vendor_real = resolve_dir(cfg->vendor_root);
    if (s->vendor_real == NULL) {
        report(cfg, cfg->vendor_root);
        goto fail;
    }
    s->cfg.web_root = s->web_real;
    s->cfg.vendor_root = s->vendor_real;
    s->web_len = strlen(s->web_real);
    s->vendor_len = strlen(s->vendor_real);

    s->listen_fd = socket(ss.ss_family, SOCK_STREAM, 0);
    if (s->listen_fd < 0) {
        report(cfg, "socket");
        goto fail;
    }
    set_cloexec(s->listen_fd);
    int one = 1;
    setsockopt(s->listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (bind(s->listen_fd, (struct sockaddr *)&ss, sslen) != 0) {
        report(cfg, "bind");
        goto fail;
    }
    if (listen(s->listen_fd, 128) != 0) {
        report(cfg, "listen");
        goto fail;
    }
    struct sockaddr_storage bound;
    socklen_t blen = sizeof bound;
    if (getsockname(s->listen_fd, (struct sockaddr *)&bound, &blen) != 0) goto fail;
    s->port = ntohs(bound.ss_family == AF_INET ? ((struct sockaddr_in *)&bound)->sin_port
                                               : ((struct sockaddr_in6 *)&bound)->sin6_port);
    set_nonblock(s->listen_fd, true);

    int p[2];
    if (pipe(p) != 0) goto fail;
    s->pipe_r = p[0];
    s->pipe_w = p[1];
    set_cloexec(p[0]);
    set_cloexec(p[1]);

    if (pthread_mutex_init(&s->mu, NULL) != 0) goto fail;
    if (pthread_cond_init(&s->not_empty, NULL) != 0) {
        pthread_mutex_destroy(&s->mu);
        goto fail;
    }
    if (pthread_cond_init(&s->not_full, NULL) != 0) {
        pthread_cond_destroy(&s->not_empty);
        pthread_mutex_destroy(&s->mu);
        goto fail;
    }
    s->sync_inited = true;

    for (unsigned i = 0; i < cfg->threads; i++) {
        s->args[i].s = s;
        s->args[i].idx = i;
        int e = pthread_create(&s->workers[i], NULL, worker_main, &s->args[i]);
        if (e != 0) {
            errno = e;
            goto fail_threads;
        }
        s->workers_started++;
    }
    int e = pthread_create(&s->acceptor, NULL, acceptor_main, s);
    if (e != 0) {
        errno = e;
        goto fail_threads;
    }
    s->acceptor_started = true;
    *out = s;
    return 0;

fail_threads:
    report(cfg, "pthread_create");
fail:
    teardown(s);
    return -1;
}

void server_stop(server *s) {
    if (s == NULL) return;
    teardown(s);
}
