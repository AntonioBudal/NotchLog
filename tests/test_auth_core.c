/*
 * test_auth_core.c — índice users.json e cadastro (suite auth_index), sessões
 * (auth_sessions) e limitação de tentativas + cookies (auth_throttle).
 */
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "auth_fixture.h"
#include "fixtures.h"
#include "harness.h"

static const char PW[] = "senha-de-teste-1";

static void index_path(const af_env *env, char *out, size_t cap) {
    snprintf(out, cap, "%s/users.json", env->dir);
}

/* Grava conteúdo inválido em users.json e confirma que auth_open falha sem alterá-lo. */
static void invalid_index_case(af_env *env, const char *content) {
    char p[256];
    index_path(env, p, sizeof p);
    CHECK_INT_EQ(fx_write_file(p, content, strlen(content)), 0);
    auth_config cfg;
    af_config(&cfg, env, false);
    auth *a = NULL;
    char err[256] = "";
    errno = 0;
    CHECK_INT_EQ(auth_open(&cfg, env->st, &a, err, sizeof err), -1);
    CHECK_INT_EQ(errno, EINVAL);
    CHECK(a == NULL);
    CHECK(err[0] != '\0');
    size_t n = 0;
    char *after = fx_read_file(p, &n);
    CHECK(after != NULL && n == strlen(content) && memcmp(after, content, n) == 0);
    free(after);
}

#define PHC_OK "$argon2i$v=19$m=8,t=1,p=1$c2FsdHNhbHRzYWx0c2FsdA$K2xvbG9sb2xvbG9sb2xvbG9sb2xvbG9sb2xvbG9sb2w"
#define ACC(id, name) "{\"id\":\"" id "\",\"username\":\"" name "\",\"password\":\"" PHC_OK \
                      "\",\"created_at\":\"2026-12-13T14:05:09Z\"}"

SUITE(auth_index) {
    af_env env;
    CHECK_INT_EQ(af_open(&env, NULL), 0);
    if (env.a == NULL) {
        af_close(&env);
        return;
    }
    char p[256];
    index_path(&env, p, sizeof p);
    CHECK_INT_EQ(fx_mode(p), -1); /* sem users.json: índice vazio, nada criado */
    CHECK(!auth_user_exists(env.a, "ana"));

    /* Índice válido escrito à mão é carregado. */
    const char *valid = "{\"v\":1,\"users\":[" ACC("0123456789abcdef", "ana") "]}";
    CHECK_INT_EQ(fx_write_file(p, valid, strlen(valid)), 0);
    CHECK_INT_EQ(af_reopen_auth(&env, NULL), 0);
    CHECK(env.a != NULL && auth_user_exists(env.a, "ana"));

    /* Formas inválidas. */
    const char *invalid[] = {
        "{\"v\":1,\"users\":[",
        "{\"v\":2,\"users\":[]}",
        "{\"users\":[]}",
        "{\"v\":1,\"users\":{}}",
        "{\"v\":1}",
        "[]",
        "{\"v\":1,\"users\":[{\"id\":\"0123456789abcdef\",\"username\":\"ana\","
        "\"created_at\":\"2026-12-13T14:05:09Z\"}]}",
        "{\"v\":1,\"users\":[" ACC("0123456789ABCDEF", "ana") "]}",
        "{\"v\":1,\"users\":[" ACC("../../../etc/pas", "ana") "]}",
        "{\"v\":1,\"users\":[" ACC("0123456789abcdef", "Ana") "]}",
        "{\"v\":1,\"users\":[" ACC("0123456789abcdef", "a") "]}",
        "{\"v\":1,\"users\":[" ACC("0123456789abcdef", "ana") "," ACC("0123456789abcdef", "bia") "]}",
        "{\"v\":1,\"users\":[" ACC("0123456789abcdef", "ana") "," ACC("0123456789abcde0", "ana") "]}",
        "{\"v\":1,\"users\":[{\"id\":\"0123456789abcdef\",\"username\":\"ana\",\"password\":"
        "\"texto-puro\",\"created_at\":\"2026-12-13T14:05:09Z\"}]}",
        "{\"v\":1,\"users\":[{\"id\":\"0123456789abcdef\",\"username\":\"ana\",\"password\":\""
        PHC_OK "\",\"created_at\":\"ontem\"}]}",
        "{\"v\":1,\"users\":[1]}",
    };
    for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; i++)
        invalid_index_case(&env, invalid[i]);

    /* Recomeça vazio e cadastra pela "CLI". */
    unlink(p);
    CHECK_INT_EQ(af_reopen_auth(&env, NULL), 0);
    if (env.a == NULL) {
        af_close(&env);
        return;
    }
    auth_user u;
    CHECK_INT_EQ(af_add_user(&env, "Ana", PW, &u), AUTH_OK);
    CHECK_STR_EQ(u.username, "ana");
    CHECK(storage_valid_id(u.id));
    CHECK(auth_user_exists(env.a, "ana"));
    CHECK_MODE(p, 0600);
    char *idx = fx_read_file(p, NULL);
    CHECK(idx != NULL);
    if (idx != NULL) {
        char prefix[128];
        snprintf(prefix, sizeof prefix,
                 "{\"v\":1,\"users\":[{\"id\":\"%s\",\"username\":\"ana\",\"password\":"
                 "\"$argon2i$v=19$m=8,t=1,p=1$",
                 u.id);
        CHECK(strncmp(idx, prefix, strlen(prefix)) == 0);
        const char *ca = strstr(idx, "\"created_at\":\"");
        CHECK(ca != NULL);
        if (ca != NULL) {
            ca += 14;
            CHECK(strlen(ca) >= 22 && ca[4] == '-' && ca[7] == '-' && ca[10] == 'T' &&
                  ca[13] == ':' && ca[16] == ':' && ca[19] == 'Z' && ca[20] == '"');
        }
        CHECK(strstr(idx, PW) == NULL);
    }
    char ud[256];
    snprintf(ud, sizeof ud, "%s/users/%s", env.dir, u.id);
    CHECK_MODE(ud, 0700);

    /* Reabrir carrega a conta. */
    CHECK_INT_EQ(af_reopen_auth(&env, NULL), 0);
    CHECK(env.a != NULL && auth_user_exists(env.a, "ana"));

    /* Repetido, inválidos, cadastro web desligado: arquivo inalterado. */
    CHECK_INT_EQ(af_add_user(&env, "ANA", PW, NULL), AUTH_ERR_USERNAME_TAKEN);
    CHECK_INT_EQ(af_add_user(&env, "a", PW, NULL), AUTH_ERR_INVALID_USERNAME);
    CHECK_INT_EQ(af_add_user(&env, "ana maria", PW, NULL), AUTH_ERR_INVALID_USERNAME);
    CHECK_INT_EQ(af_add_user(&env, "bia", "curta", NULL), AUTH_ERR_INVALID_PASSWORD);
    CHECK_INT_EQ(auth_create_user(env.a, "bia", 3, (const uint8_t *)PW, strlen(PW), false, NULL),
                 AUTH_ERR_SIGNUP_DISABLED);
    char *idx2 = fx_read_file(p, NULL);
    CHECK_STR_EQ(idx2, idx);
    free(idx2);

    /* Falha simulada na gravação do índice. */
    storage_test_fail_at(STORAGE_STAGE_FSYNC, ENOSPC, false);
    errno = 0;
    CHECK_INT_EQ(af_add_user(&env, "bia", PW, NULL), AUTH_ERR_INTERNAL);
    CHECK_INT_EQ(errno, ENOSPC);
    storage_test_fail_at(STORAGE_STAGE_NONE, 0, false);
    CHECK(!auth_user_exists(env.a, "bia"));
    idx2 = fx_read_file(p, NULL);
    CHECK_STR_EQ(idx2, idx);
    free(idx2);
    /* Só a pasta de ana sobrou em users/. */
    {
        char users[256];
        snprintf(users, sizeof users, "%s/users", env.dir);
        DIR *d = opendir(users);
        int n = 0;
        struct dirent *e;
        while (d != NULL && (e = readdir(d)) != NULL)
            if (e->d_name[0] != '.') n++;
        if (d) closedir(d);
        CHECK_INT_EQ(n, 1);
    }
    /* Depois da falha, o mesmo cadastro funciona. */
    CHECK_INT_EQ(af_add_user(&env, "bia", PW, NULL), AUTH_OK);
    CHECK_INT_EQ(af_reopen_auth(&env, NULL), 0);
    CHECK(env.a != NULL && auth_user_exists(env.a, "bia") && auth_user_exists(env.a, "ana"));

    free(idx);
    af_close(&env);
}

/* ------------------------------------------------------------------------------------ */
/* Sessões                                                                               */

static auth_result login(af_env *env, const char *name, const char *pw, auth_user *u,
                         char tok[AUTH_TOKEN_HEX_LEN + 1], unsigned *retry) {
    return auth_login(env->a, name, strlen(name), (const uint8_t *)pw, strlen(pw), u, tok, retry);
}

static bool is_lower_hex64(const char *t) {
    if (strlen(t) != 64) return false;
    for (size_t i = 0; i < 64; i++)
        if (!((t[i] >= '0' && t[i] <= '9') || (t[i] >= 'a' && t[i] <= 'f'))) return false;
    return true;
}

SUITE(auth_sessions) {
    af_env env;
    auth_config cfg;
    memset(&env, 0, sizeof env);
    af_config(&cfg, &env, true);
    cfg.throttle_after = 1000; /* sem bloqueio nesta suite */
    CHECK_INT_EQ(af_open(&env, &cfg), 0);
    if (env.a == NULL) {
        af_close(&env);
        return;
    }
    auth_user ana, bia, u;
    CHECK_INT_EQ(af_add_user(&env, "ana", PW, &ana), AUTH_OK);
    CHECK_INT_EQ(af_add_user(&env, "bia", PW, &bia), AUTH_OK);

    char tok[AUTH_TOKEN_HEX_LEN + 1], tok2[AUTH_TOKEN_HEX_LEN + 1];
    CHECK_INT_EQ(login(&env, "ana", PW, &u, tok, NULL), AUTH_OK);
    CHECK(is_lower_hex64(tok));
    CHECK_STR_EQ(u.id, ana.id);
    CHECK_STR_EQ(u.username, "ana");
    memset(&u, 0, sizeof u);
    CHECK(auth_session_get(env.a, tok, &u));
    CHECK_STR_EQ(u.id, ana.id);
    CHECK_INT_EQ(auth_session_count(env.a), 1);

    /* Senha errada e usuário inexistente: nada criado. */
    CHECK_INT_EQ(login(&env, "ana", "senha-errada-123", &u, tok2, NULL),
                 AUTH_ERR_INVALID_CREDENTIALS);
    CHECK_INT_EQ(login(&env, "zeca", PW, &u, tok2, NULL), AUTH_ERR_INVALID_CREDENTIALS);
    CHECK_INT_EQ(login(&env, "x", PW, &u, tok2, NULL), AUTH_ERR_INVALID_CREDENTIALS);
    CHECK_INT_EQ(login(&env, "ana", "curta", &u, tok2, NULL), AUTH_ERR_INVALID_CREDENTIALS);
    CHECK_INT_EQ(auth_session_count(env.a), 1);

    /* Ana e ana entram na mesma conta. */
    CHECK_INT_EQ(login(&env, "Ana", PW, &u, tok2, NULL), AUTH_OK);
    CHECK_STR_EQ(u.id, ana.id);
    CHECK(strcmp(tok, tok2) != 0);
    CHECK_INT_EQ(auth_session_count(env.a), 2);

    /* Expiração exata, sem renovação por uso. */
    double ttl = (double)cfg.session_ttl_s * 1000.0;
    af_advance(&env, ttl / 2);
    CHECK(auth_session_get(env.a, tok, NULL)); /* uso no meio não renova */
    af_advance(&env, ttl / 2 - 1);
    CHECK(auth_session_get(env.a, tok, NULL)); /* TTL − 1 ms */
    af_advance(&env, 1);
    CHECK(!auth_session_get(env.a, tok, NULL)); /* TTL */
    CHECK(!auth_session_get(env.a, tok2, NULL));
    CHECK_INT_EQ(auth_session_count(env.a), 0);

    /* Logout invalida e é idempotente; tokens mal formados. */
    CHECK_INT_EQ(login(&env, "ana", PW, &u, tok, NULL), AUTH_OK);
    auth_logout(env.a, tok);
    CHECK(!auth_session_get(env.a, tok, NULL));
    auth_logout(env.a, tok);
    auth_logout(env.a, "xyz");
    auth_logout(env.a, NULL);
    CHECK_INT_EQ(auth_session_count(env.a), 0);
    CHECK_INT_EQ(login(&env, "ana", PW, &u, tok, NULL), AUTH_OK);
    char t63[64], t65[66], tup[65], tunk[65];
    memcpy(t63, tok, 63);
    t63[63] = '\0';
    snprintf(t65, sizeof t65, "%s0", tok);
    memcpy(tup, tok, 65);
    for (int i = 0; i < 64; i++)
        if (tup[i] >= 'a' && tup[i] <= 'f') tup[i] = (char)(tup[i] - 'a' + 'A');
    memset(tunk, '0', 64);
    tunk[64] = '\0';
    CHECK(!auth_session_get(env.a, t63, NULL));
    CHECK(!auth_session_get(env.a, t65, NULL));
    CHECK(strcmp(tup, tok) == 0 || !auth_session_get(env.a, tup, NULL));
    CHECK(!auth_session_get(env.a, tunk, NULL));
    CHECK(!auth_session_get(env.a, "", NULL));
    CHECK(!auth_session_get(env.a, NULL, NULL));
    CHECK(auth_session_get(env.a, tok, NULL));
    auth_logout(env.a, tok);

    /* 33ª sessão do mesmo usuário despeja a mais antiga. */
    char first[AUTH_TOKEN_HEX_LEN + 1], second[AUTH_TOKEN_HEX_LEN + 1];
    CHECK_INT_EQ(login(&env, "ana", PW, &u, first, NULL), AUTH_OK);
    af_advance(&env, 1);
    CHECK_INT_EQ(login(&env, "ana", PW, &u, second, NULL), AUTH_OK);
    for (int i = 2; i < 32; i++) {
        af_advance(&env, 1);
        CHECK_INT_EQ(login(&env, "ana", PW, &u, tok, NULL), AUTH_OK);
    }
    CHECK_INT_EQ(auth_session_count(env.a), 32);
    CHECK_INT_EQ(login(&env, "bia", PW, &u, tok2, NULL), AUTH_OK); /* outro usuário não conta */
    CHECK(auth_session_get(env.a, first, NULL));
    af_advance(&env, 1);
    CHECK_INT_EQ(login(&env, "ana", PW, &u, tok, NULL), AUTH_OK);
    CHECK(!auth_session_get(env.a, first, NULL));
    CHECK(auth_session_get(env.a, second, NULL));
    CHECK(auth_session_get(env.a, tok2, NULL));
    CHECK_INT_EQ(auth_session_count(env.a), 33);
    af_close(&env);

    /* Teto global: com max_sessions_total = 3, a 4ª despeja a mais antiga global depois de
     * varrer expiradas. */
    memset(&env, 0, sizeof env);
    af_config(&cfg, &env, true);
    cfg.max_sessions_total = 3;
    CHECK_INT_EQ(af_open(&env, &cfg), 0);
    if (env.a == NULL) {
        af_close(&env);
        return;
    }
    CHECK_INT_EQ(af_add_user(&env, "ana", PW, NULL), AUTH_OK);
    CHECK_INT_EQ(af_add_user(&env, "bia", PW, NULL), AUTH_OK);
    char s1[65], s2[65], s3[65], s4[65];
    CHECK_INT_EQ(login(&env, "ana", PW, NULL, s1, NULL), AUTH_OK);
    af_advance(&env, 10);
    CHECK_INT_EQ(login(&env, "bia", PW, NULL, s2, NULL), AUTH_OK);
    af_advance(&env, 10);
    CHECK_INT_EQ(login(&env, "bia", PW, NULL, s3, NULL), AUTH_OK);
    af_advance(&env, 10);
    CHECK_INT_EQ(login(&env, "bia", PW, NULL, s4, NULL), AUTH_OK);
    CHECK_INT_EQ(auth_session_count(env.a), 3);
    CHECK(!auth_session_get(env.a, s1, NULL));
    CHECK(auth_session_get(env.a, s2, NULL) && auth_session_get(env.a, s3, NULL) &&
          auth_session_get(env.a, s4, NULL));
    /* Expiradas são varridas antes de despejar uma ativa. */
    af_advance(&env, (double)cfg.session_ttl_s * 1000.0 - 15); /* s2 expira, s3/s4 não */
    char s5[65];
    CHECK_INT_EQ(login(&env, "ana", PW, NULL, s5, NULL), AUTH_OK);
    CHECK(auth_session_get(env.a, s3, NULL) && auth_session_get(env.a, s4, NULL) &&
          auth_session_get(env.a, s5, NULL));
    CHECK_INT_EQ(auth_session_count(env.a), 3);
    af_close(&env);
}

/* ------------------------------------------------------------------------------------ */
/* Tentativas e cookies                                                                  */

SUITE(auth_throttle) {
    af_env env;
    auth_config cfg;
    memset(&env, 0, sizeof env);
    af_config(&cfg, &env, true);
    CHECK_INT_EQ(af_open(&env, &cfg), 0);
    if (env.a == NULL) {
        af_close(&env);
        return;
    }
    CHECK_INT_EQ(af_add_user(&env, "ana", PW, NULL), AUTH_OK);
    char tok[65];
    unsigned retry = 99;
    const char *bad = "senha-errada-123";

    for (int i = 1; i <= 4; i++) {
        CHECK_INT_EQ(login(&env, "ana", bad, NULL, tok, &retry), AUTH_ERR_INVALID_CREDENTIALS);
        CHECK_INT_EQ(retry, 0);
    }
    CHECK_INT_EQ(login(&env, "ana", bad, NULL, tok, &retry), AUTH_ERR_INVALID_CREDENTIALS);
    /* Bloqueado por 1 s, mesmo com a senha certa (e sem sessão criada). */
    CHECK_INT_EQ(login(&env, "ana", PW, NULL, tok, &retry), AUTH_ERR_THROTTLED);
    CHECK_INT_EQ(retry, 1);
    CHECK_INT_EQ(auth_session_count(env.a), 0);
    af_advance(&env, 999);
    CHECK_INT_EQ(login(&env, "Ana", PW, NULL, tok, &retry), AUTH_ERR_THROTTLED);
    CHECK_INT_EQ(retry, 1);
    af_advance(&env, 1);
    /* Nova falha → 2 s, depois 4 s… */
    unsigned expect = 2;
    for (int i = 0; i < 12; i++) {
        CHECK_INT_EQ(login(&env, "ana", bad, NULL, tok, &retry), AUTH_ERR_INVALID_CREDENTIALS);
        CHECK_INT_EQ(login(&env, "ana", bad, NULL, tok, &retry), AUTH_ERR_THROTTLED);
        CHECK_INT_EQ(retry, expect);
        af_advance(&env, (double)retry * 1000.0);
        expect = expect * 2 > 300 ? 300 : expect * 2;
    }
    /* Teto de 300 s atingido. */
    CHECK_INT_EQ(expect, 300);
    /* Sucesso zera. */
    CHECK_INT_EQ(login(&env, "ana", PW, NULL, tok, &retry), AUTH_OK);
    for (int i = 1; i <= 4; i++)
        CHECK_INT_EQ(login(&env, "ana", bad, NULL, tok, &retry), AUTH_ERR_INVALID_CREDENTIALS);
    CHECK_INT_EQ(login(&env, "ana", PW, NULL, tok, &retry), AUTH_OK);

    /* Nome inexistente segue a mesma progressão; Ana/ana somam juntos. */
    for (int i = 1; i <= 5; i++)
        CHECK_INT_EQ(login(&env, i % 2 ? "Zeca" : "zeca", bad, NULL, tok, &retry),
                     AUTH_ERR_INVALID_CREDENTIALS);
    CHECK_INT_EQ(login(&env, "ZECA", bad, NULL, tok, &retry), AUTH_ERR_THROTTLED);
    CHECK_INT_EQ(retry, 1);
    af_advance(&env, 1000);
    CHECK_INT_EQ(login(&env, "zeca", bad, NULL, tok, &retry), AUTH_ERR_INVALID_CREDENTIALS);
    CHECK_INT_EQ(login(&env, "zeca", bad, NULL, tok, &retry), AUTH_ERR_THROTTLED);
    CHECK_INT_EQ(retry, 2);
    af_close(&env);

    /* Tabela cheia (capacidade 2) reaproveita a entrada mais antiga. */
    memset(&env, 0, sizeof env);
    af_config(&cfg, &env, true);
    cfg.throttle_capacity = 2;
    cfg.throttle_after = 1;
    CHECK_INT_EQ(af_open(&env, &cfg), 0);
    if (env.a != NULL) {
        CHECK_INT_EQ(login(&env, "aaa", bad, NULL, tok, &retry), AUTH_ERR_INVALID_CREDENTIALS);
        af_advance(&env, 1);
        CHECK_INT_EQ(login(&env, "bbb", bad, NULL, tok, &retry), AUTH_ERR_INVALID_CREDENTIALS);
        af_advance(&env, 1);
        CHECK_INT_EQ(login(&env, "aaa", bad, NULL, tok, &retry), AUTH_ERR_THROTTLED);
        CHECK_INT_EQ(login(&env, "bbb", bad, NULL, tok, &retry), AUTH_ERR_THROTTLED);
        /* ccc ocupa a entrada mais antiga (aaa, cujo último uso é o mais antigo). */
        CHECK_INT_EQ(login(&env, "ccc", bad, NULL, tok, &retry), AUTH_ERR_INVALID_CREDENTIALS);
        CHECK_INT_EQ(login(&env, "aaa", bad, NULL, tok, &retry), AUTH_ERR_INVALID_CREDENTIALS);
        CHECK_INT_EQ(login(&env, "ccc", bad, NULL, tok, &retry), AUTH_ERR_THROTTLED);
    }
    af_close(&env);

    /* Cookies. */
    memset(&env, 0, sizeof env);
    af_config(&cfg, &env, false);
    CHECK_INT_EQ(af_open(&env, &cfg), 0);
    if (env.a != NULL) {
        char t[65], line[256];
        memset(t, 'a', 64);
        t[64] = '\0';
        size_t n = auth_format_set_cookie(env.a, t, line, sizeof line);
        const char *want = "Set-Cookie: notchlog_session=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
                           "aaaaaaaaaaaaaaaaaaaaaaaa; Path=/; Max-Age=2592000; HttpOnly; "
                           "SameSite=Strict\r\n";
        CHECK_STR_EQ(line, want);
        CHECK_INT_EQ(n, strlen(want));
        n = auth_format_clear_cookie(env.a, line, sizeof line);
        CHECK_STR_EQ(line, "Set-Cookie: notchlog_session=; Path=/; Max-Age=0; HttpOnly; "
                           "SameSite=Strict\r\n");
        CHECK_INT_EQ(auth_format_set_cookie(env.a, t, line, 50), 0);
        CHECK_INT_EQ(auth_format_clear_cookie(env.a, line, 20), 0);
    }
    cfg.secure_cookie = true;
    CHECK_INT_EQ(af_reopen_auth(&env, &cfg), 0);
    if (env.a != NULL) {
        char t[65], line[256];
        memset(t, 'b', 64);
        t[64] = '\0';
        auth_format_set_cookie(env.a, t, line, sizeof line);
        CHECK(strstr(line, "; HttpOnly; SameSite=Strict; Secure\r\n") != NULL);
        auth_format_clear_cookie(env.a, line, sizeof line);
        CHECK_STR_EQ(line, "Set-Cookie: notchlog_session=; Path=/; Max-Age=0; HttpOnly; "
                           "SameSite=Strict; Secure\r\n");
    }
    af_close(&env);
}
