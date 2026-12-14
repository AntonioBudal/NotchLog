/*
 * test_auth_api.c — rotas /api/auth/... contra o servidor real (porta efêmera, pasta de dados
 * em tmp/): sessão (auth_api_session), isolamento entre usuários (auth_api_isolation),
 * cadastro web (auth_api_register) e ausência das senhas em disco e no log (auth_api_secrets).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "auth_fixture.h"
#include "fixtures.h"
#include "harness.h"
#include "net_util.h"

static const char PW[] = "senha-de-teste-1";

typedef struct {
    af_env env;
    fixture fx;
    server *srv;
    uint16_t port;
    char *logbuf;
    size_t loglen;
    FILE *log;
} api_env;

static int api_start(api_env *e, bool allow_signup, bool secure_cookie) {
    memset(e, 0, sizeof *e);
    auth_config cfg;
    af_config(&cfg, &e->env, false);
    cfg.allow_signup = allow_signup;
    cfg.secure_cookie = secure_cookie;
    if (af_open(&e->env, &cfg) != 0) return -1;
    if (fixture_create(&e->fx) != 0) return -1;
    e->log = open_memstream(&e->logbuf, &e->loglen);
    server_config sc;
    server_config_default(&sc);
    sc.port = 0;
    sc.log = e->log;
    sc.web_root = e->fx.web_root;
    sc.vendor_root = e->fx.vendor_root;
    sc.read_timeout_ms = 2000;
    sc.request_deadline_ms = 4000;
    sc.auth = e->env.a;
    sc.storage = e->env.st;
    if (server_start(&sc, &e->srv) != 0) return -1;
    e->port = server_port(e->srv);
    return 0;
}

/* Para o servidor e fecha o log (o conteúdo fica em logbuf até api_free). */
static void api_stop(api_env *e) {
    server_stop(e->srv);
    e->srv = NULL;
    if (e->log != NULL) fclose(e->log);
    e->log = NULL;
}

static void api_free(api_env *e) {
    if (e->srv != NULL) api_stop(e);
    fixture_destroy(&e->fx);
    af_close(&e->env);
    free(e->logbuf);
    memset(e, 0, sizeof *e);
}

/* Monta e envia uma requisição. ctype/cookie/extra podem ser NULL; extra = cabeçalhos
 * prontos (terminados em CRLF). */
static net_response *req(uint16_t port, const char *method, const char *target,
                         const char *ctype, const char *body, const char *cookie,
                         const char *extra) {
    size_t blen = body ? strlen(body) : 0;
    size_t cap = 1024 + blen + (extra ? strlen(extra) : 0) + (cookie ? strlen(cookie) : 0);
    char *buf = malloc(cap);
    int n = snprintf(buf, cap, "%s %s HTTP/1.1\r\nHost: h\r\n", method, target);
    if (ctype) n += snprintf(buf + n, cap - (size_t)n, "Content-Type: %s\r\n", ctype);
    if (cookie) n += snprintf(buf + n, cap - (size_t)n, "Cookie: %s\r\n", cookie);
    if (extra) n += snprintf(buf + n, cap - (size_t)n, "%s", extra);
    if (body || strcmp(method, "POST") == 0 || strcmp(method, "PUT") == 0 ||
        strcmp(method, "PATCH") == 0)
        n += snprintf(buf + n, cap - (size_t)n, "Content-Length: %zu\r\n", blen);
    n += snprintf(buf + n, cap - (size_t)n, "\r\n%s", body ? body : "");
    net_response *r = net_request(port, buf, (size_t)n);
    free(buf);
    return r;
}

static net_response *post_json(uint16_t port, const char *target, const char *body,
                               const char *cookie) {
    return req(port, "POST", target, "application/json", body, cookie, NULL);
}

static void creds(char *out, size_t cap, const char *user, const char *pw) {
    snprintf(out, cap, "{\"username\":\"%s\",\"password\":\"%s\"}", user, pw);
}

static bool body_is(const net_response *r, const char *s) {
    return r != NULL && r->body_len == strlen(s) && memcmp(r->body, s, r->body_len) == 0;
}

static void expect_error(net_response *r, int status, const char *code) {
    char body[96];
    snprintf(body, sizeof body, "{\"error\":\"%s\",\"v\":1}", code);
    CHECK(r != NULL);
    if (r == NULL) return;
    CHECK_INT_EQ(r->status, status);
    CHECK(body_is(r, body));
    if (!body_is(r, body)) fprintf(stderr, "  corpo: %.*s\n", (int)r->body_len, r->body);
    CHECK_STR_EQ(net_header(r, "Content-Type"), "application/json");
    CHECK(net_header(r, "Set-Cookie") == NULL);
    net_response_free(r);
}

/* Faz login e copia "notchlog_session=<token>" para cookie (cap ≥ 82). true se 200. */
static bool do_login(uint16_t port, const char *user, const char *pw, char *cookie,
                     size_t cap) {
    char b[256];
    creds(b, sizeof b, user, pw);
    net_response *r = post_json(port, "/api/auth/login", b, NULL);
    bool ok = r != NULL && r->status == 200;
    const char *sc = ok ? net_header(r, "Set-Cookie") : NULL;
    if (sc != NULL) {
        const char *semi = strchr(sc, ';');
        size_t n = semi ? (size_t)(semi - sc) : strlen(sc);
        if (n < cap) {
            memcpy(cookie, sc, n);
            cookie[n] = '\0';
        } else {
            ok = false;
        }
    } else {
        ok = false;
    }
    net_response_free(r);
    return ok;
}

/* ------------------------------------------------------------------------------------ */

SUITE(auth_api_session) {
    api_env e;
    if (api_start(&e, false, false) != 0) {
        CHECK(!"api_start falhou");
        api_free(&e);
        return;
    }
    auth_user ana;
    CHECK_INT_EQ(af_add_user(&e.env, "ana", PW, &ana), AUTH_OK);
    char b[512], want[128];

    /* Login 200 com corpo e cookie. */
    creds(b, sizeof b, "Ana", PW);
    net_response *r = post_json(e.port, "/api/auth/login", b, NULL);
    CHECK(r != NULL);
    char token[65] = "";
    if (r != NULL) {
        CHECK_INT_EQ(r->status, 200);
        snprintf(want, sizeof want, "{\"id\":\"%s\",\"username\":\"ana\",\"v\":1}", ana.id);
        CHECK(body_is(r, want));
        CHECK_STR_EQ(net_header(r, "Content-Type"), "application/json");
        const char *sc = net_header(r, "Set-Cookie");
        CHECK(sc != NULL);
        if (sc != NULL) {
            CHECK(strncmp(sc, "notchlog_session=", 17) == 0);
            CHECK(strlen(sc) > 17 + 64);
            if (strlen(sc) > 17 + 64) {
                memcpy(token, sc + 17, 64);
                token[64] = '\0';
                CHECK_STR_EQ(sc + 17 + 64,
                             "; Path=/; Max-Age=2592000; HttpOnly; SameSite=Strict");
            }
            CHECK(strstr(sc, "Secure") == NULL);
        }
        net_response_free(r);
    }
    char cookie[128];
    snprintf(cookie, sizeof cookie, "notchlog_session=%s", token);

    /* Senha errada e usuário inexistente: 401 idênticos byte a byte. */
    creds(b, sizeof b, "ana", "senha-errada-123");
    net_response *r1 = post_json(e.port, "/api/auth/login", b, NULL);
    creds(b, sizeof b, "zeca", "senha-errada-123");
    net_response *r2 = post_json(e.port, "/api/auth/login", b, NULL);
    CHECK(r1 != NULL && r2 != NULL);
    if (r1 && r2) {
        CHECK_INT_EQ(r1->status, 401);
        CHECK(body_is(r1, "{\"error\":\"invalid_credentials\",\"v\":1}"));
        CHECK(r1->raw_len == r2->raw_len && memcmp(r1->raw, r2->raw, r1->raw_len) == 0);
        CHECK(net_header(r1, "Set-Cookie") == NULL);
    }
    net_response_free(r1);
    net_response_free(r2);

    /* Corpo inválido → 400 invalid_body. */
    const char *bad_bodies[] = {"nao-e-json", "[1,2]", "{\"username\":1,\"password\":\"x\"}",
                                "{\"username\":\"ana\"}", "{\"password\":\"senha-de-teste-1\"}",
                                "{\"username\":\"ana\",\"password\":null}", ""};
    for (size_t i = 0; i < sizeof bad_bodies / sizeof bad_bodies[0]; i++)
        expect_error(post_json(e.port, "/api/auth/login", bad_bodies[i], NULL), 400,
                     "invalid_body");

    /* Nome ou senha fora do formato → 401 invalid_credentials. */
    creds(b, sizeof b, "a b", PW);
    expect_error(post_json(e.port, "/api/auth/login", b, NULL), 401, "invalid_credentials");
    creds(b, sizeof b, "ana", "curta");
    expect_error(post_json(e.port, "/api/auth/login", b, NULL), 401, "invalid_credentials");

    /* me com cookie → 200. */
    r = req(e.port, "GET", "/api/auth/me", NULL, NULL, cookie, NULL);
    CHECK(r != NULL && r->status == 200 && body_is(r, want));
    net_response_free(r);
    /* Cookie em meio a outros. */
    char mixed[300];
    snprintf(mixed, sizeof mixed, "tema=escuro; %s; x=1", cookie);
    r = req(e.port, "GET", "/api/auth/me", NULL, NULL, mixed, NULL);
    CHECK(r != NULL && r->status == 200);
    net_response_free(r);

    /* me sem sessão válida → 401. */
    expect_error(req(e.port, "GET", "/api/auth/me", NULL, NULL, NULL, NULL), 401,
                 "unauthenticated");
    expect_error(req(e.port, "GET", "/api/auth/me", NULL, NULL, "notchlog_session=xyz", NULL),
                 401, "unauthenticated");
    expect_error(req(e.port, "GET", "/api/auth/me", NULL, NULL,
                     "notchlog_session=0000000000000000000000000000000000000000000000000000000"
                     "000000000",
                     NULL),
                 401, "unauthenticated");
    snprintf(mixed, sizeof mixed, "%s; %s", cookie, cookie);
    expect_error(req(e.port, "GET", "/api/auth/me", NULL, NULL, mixed, NULL), 401,
                 "unauthenticated");
    {
        char two[256];
        snprintf(two, sizeof two, "Cookie: %s\r\n", cookie);
        expect_error(req(e.port, "GET", "/api/auth/me", NULL, NULL, cookie, two), 401,
                     "unauthenticated");
    }

    /* Métodos e Content-Type. */
    r = req(e.port, "GET", "/api/auth/login", NULL, NULL, NULL, NULL);
    CHECK(r != NULL && r->status == 405 && net_header(r, "Allow") != NULL &&
          strcmp(net_header(r, "Allow"), "POST") == 0);
    net_response_free(r);
    r = req(e.port, "POST", "/api/auth/me", "application/json", "{}", cookie, NULL);
    CHECK(r != NULL && r->status == 405 && net_header(r, "Allow") != NULL &&
          strcmp(net_header(r, "Allow"), "GET") == 0);
    net_response_free(r);
    creds(b, sizeof b, "ana", PW);
    expect_error(req(e.port, "POST", "/api/auth/login", "text/plain", b, NULL, NULL), 415,
                 "unsupported_media_type");
    expect_error(req(e.port, "POST", "/api/auth/login", NULL, b, NULL, NULL), 415,
                 "unsupported_media_type");
    r = req(e.port, "POST", "/api/auth/login", "Application/JSON; charset=utf-8", b, NULL, NULL);
    CHECK(r != NULL && r->status == 200);
    net_response_free(r);
    expect_error(req(e.port, "GET", "/api/auth/nada", NULL, NULL, NULL, NULL), 404,
                 "not_found");

    /* Logout com sessão → 204 + cookie de remoção; depois me → 401. */
    r = post_json(e.port, "/api/auth/logout", NULL, cookie);
    CHECK(r != NULL);
    if (r != NULL) {
        CHECK_INT_EQ(r->status, 204);
        CHECK_INT_EQ(r->body_len, 0);
        CHECK_STR_EQ(net_header(r, "Content-Length"), "0");
        CHECK(net_header(r, "Content-Type") == NULL);
        CHECK_STR_EQ(net_header(r, "Set-Cookie"),
                     "notchlog_session=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict");
        net_response_free(r);
    }
    expect_error(req(e.port, "GET", "/api/auth/me", NULL, NULL, cookie, NULL), 401,
                 "unauthenticated");
    /* Logout sem sessão e com corpo qualquer → 204. */
    r = post_json(e.port, "/api/auth/logout", "{\"qualquer\":[1]}", NULL);
    CHECK(r != NULL && r->status == 204);
    net_response_free(r);
    r = post_json(e.port, "/api/auth/logout", "nao-json", "notchlog_session=xyz");
    CHECK(r != NULL && r->status == 204);
    net_response_free(r);

    /* Limitação: 6 falhas seguidas → 6ª resposta 429 com Retry-After: 1. */
    creds(b, sizeof b, "ana", "senha-errada-999");
    for (int i = 1; i <= 5; i++) {
        r = post_json(e.port, "/api/auth/login", b, NULL);
        CHECK(r != NULL && r->status == 401);
        net_response_free(r);
    }
    r = post_json(e.port, "/api/auth/login", b, NULL);
    CHECK(r != NULL);
    if (r != NULL) {
        CHECK_INT_EQ(r->status, 429);
        CHECK(body_is(r, "{\"error\":\"too_many_attempts\",\"v\":1}"));
        CHECK_STR_EQ(net_header(r, "Retry-After"), "1");
        net_response_free(r);
    }

    api_stop(&e);
    /* Nenhuma linha do log contém a senha nem o token. */
    CHECK(e.logbuf != NULL && strstr(e.logbuf, "/api/auth/login") != NULL);
    CHECK(e.logbuf == NULL || strstr(e.logbuf, PW) == NULL);
    CHECK(e.logbuf == NULL || token[0] == '\0' || strstr(e.logbuf, token) == NULL);
    CHECK(e.logbuf == NULL || strstr(e.logbuf, "senha-errada") == NULL);
    api_free(&e);

    /* Com secure_cookie, o cookie leva "; Secure". */
    if (api_start(&e, false, true) != 0) {
        CHECK(!"api_start falhou");
        api_free(&e);
        return;
    }
    CHECK_INT_EQ(af_add_user(&e.env, "ana", PW, NULL), AUTH_OK);
    creds(b, sizeof b, "ana", PW);
    r = post_json(e.port, "/api/auth/login", b, NULL);
    CHECK(r != NULL && r->status == 200);
    if (r != NULL) {
        const char *sc = net_header(r, "Set-Cookie");
        size_t n = sc ? strlen(sc) : 0;
        CHECK(n > 8 && strcmp(sc + n - 8, "; Secure") == 0);
        net_response_free(r);
    }
    r = post_json(e.port, "/api/auth/logout", NULL, NULL);
    CHECK(r != NULL && net_header(r, "Set-Cookie") != NULL &&
          strstr(net_header(r, "Set-Cookie"), "Max-Age=0; HttpOnly; SameSite=Strict; Secure"));
    net_response_free(r);
    api_free(&e);
}

/* ------------------------------------------------------------------------------------ */
/* Isolamento (US4, SC-006)                                                              */

/* Caminho de users/<id>/probe.json. */
static void probe_path(const api_env *e, const char *id, char *out, size_t cap) {
    snprintf(out, cap, "%s/users/%s/probe.json", e->env.dir, id);
}

/* Executa uma variante autenticada como ana e confere que só a pasta de ana foi usada. */
static void isolation_case(api_env *e, const char *label, const char *target, const char *body,
                           const char *cookie, const char *extra, const auth_user *ana,
                           const auth_user *bia) {
    char p[256];
    probe_path(e, ana->id, p, sizeof p);
    unlink(p);
    net_response *r = req(e->port, "POST", target, "application/json", body, cookie, extra);
    char want[128];
    snprintf(want, sizeof want, "{\"id\":\"%s\",\"username\":\"ana\",\"v\":1}", ana->id);
    bool ok = r != NULL && r->status == 200 && body_is(r, want);
    if (!ok) fprintf(stderr, "  variante '%s' falhou (status %d)\n", label, r ? r->status : 0);
    CHECK(ok);
    net_response_free(r);
    char *doc = fx_read_file(p, NULL);
    char by[64];
    snprintf(by, sizeof by, "\"by\":\"%s\"", ana->id);
    CHECK(doc != NULL && strstr(doc, by) != NULL);
    free(doc);
    probe_path(e, bia->id, p, sizeof p);
    CHECK_INT_EQ(fx_mode(p), -1);
}

SUITE(auth_api_isolation) {
    api_env e;
    if (api_start(&e, false, false) != 0) {
        CHECK(!"api_start falhou");
        api_free(&e);
        return;
    }
    auth_user ana, bia;
    CHECK_INT_EQ(af_add_user(&e.env, "ana", PW, &ana), AUTH_OK);
    CHECK_INT_EQ(af_add_user(&e.env, "bia", "senha-da-bia-1", &bia), AUTH_OK);
    char ca[128], cb[128];
    CHECK(do_login(e.port, "ana", PW, ca, sizeof ca));
    CHECK(do_login(e.port, "bia", "senha-da-bia-1", cb, sizeof cb));
    const char *T = "/api/_test/whoami-write";
    char body[256], target[256], extra[512], cookie[400];

    snprintf(body, sizeof body, "{\"id\":\"%s\"}", bia.id);
    isolation_case(&e, "id no corpo", T, body, ca, NULL, &ana, &bia);
    snprintf(body, sizeof body, "{\"user_id\":\"%s\"}", bia.id);
    isolation_case(&e, "user_id no corpo", T, body, ca, NULL, &ana, &bia);
    snprintf(body, sizeof body, "{\"userId\":\"%s\"}", bia.id);
    isolation_case(&e, "userId no corpo", T, body, ca, NULL, &ana, &bia);
    isolation_case(&e, "username no corpo", T, "{\"username\":\"bia\"}", ca, NULL, &ana, &bia);
    snprintf(target, sizeof target, "%s?id=%s", T, bia.id);
    isolation_case(&e, "id na query", target, "{}", ca, NULL, &ana, &bia);
    snprintf(target, sizeof target, "%s?user_id=%s", T, bia.id);
    isolation_case(&e, "user_id na query", target, "{}", ca, NULL, &ana, &bia);
    snprintf(extra, sizeof extra, "X-User-Id: %s\r\n", bia.id);
    isolation_case(&e, "X-User-Id", T, "{}", ca, extra, &ana, &bia);
    snprintf(extra, sizeof extra, "X-Forwarded-User: bia\r\n");
    isolation_case(&e, "X-Forwarded-User", T, "{}", ca, extra, &ana, &bia);
    snprintf(extra, sizeof extra, "Authorization: Bearer %s\r\n", cb + 17);
    isolation_case(&e, "Authorization", T, "{}", ca, extra, &ana, &bia);
    snprintf(cookie, sizeof cookie, "%s; outro_cookie=%s", ca, cb + 17);
    isolation_case(&e, "segundo cookie", T, "{}", cookie, NULL, &ana, &bia);
    snprintf(body, sizeof body, "{\"id\":\"../%s\"}", bia.id);
    isolation_case(&e, "id com ../", T, body, ca, NULL, &ana, &bia);

    /* Sem sessão → 401 sem arquivo; text/plain → 415 sem arquivo. */
    char p[256];
    probe_path(&e, ana.id, p, sizeof p);
    unlink(p);
    expect_error(req(e.port, "POST", T, "application/json", "{}", NULL, NULL), 401,
                 "unauthenticated");
    expect_error(req(e.port, "POST", T, "text/plain", "{}", ca, NULL), 415,
                 "unsupported_media_type");
    expect_error(req(e.port, "POST", T, NULL, "{}", ca, NULL), 415, "unsupported_media_type");
    CHECK_INT_EQ(fx_mode(p), -1);
    probe_path(&e, bia.id, p, sizeof p);
    CHECK_INT_EQ(fx_mode(p), -1);

    /* PUT/PATCH/DELETE sem JSON → 415 (antes do 401); com JSON e sessão → 200; 405 lista. */
    const char *methods[] = {"PUT", "PATCH", "DELETE"};
    for (size_t i = 0; i < 3; i++) {
        expect_error(req(e.port, methods[i], "/api/_test/mutable", NULL, "{}", NULL, NULL), 415,
                     "unsupported_media_type");
        expect_error(req(e.port, methods[i], "/api/_test/mutable", "text/plain", "{}", ca, NULL),
                     415, "unsupported_media_type");
        expect_error(req(e.port, methods[i], "/api/_test/mutable", "application/json", "{}",
                         NULL, NULL),
                     401, "unauthenticated");
        net_response *r =
            req(e.port, methods[i], "/api/_test/mutable", "application/json", "{}", ca, NULL);
        CHECK(r != NULL && r->status == 200);
        net_response_free(r);
    }
    net_response *r = req(e.port, "GET", "/api/_test/mutable", NULL, NULL, ca, NULL);
    CHECK(r != NULL && r->status == 405 && net_header(r, "Allow") != NULL &&
          strcmp(net_header(r, "Allow"), "PUT, PATCH, DELETE") == 0);
    net_response_free(r);
    api_free(&e);
}

/* ------------------------------------------------------------------------------------ */
/* Cadastro web (US5)                                                                    */

SUITE(auth_api_register) {
    api_env e;
    const char *R = "/api/auth/register";
    char b[2200];

    /* Desligado → 403 sem criar users.json, inclusive com corpo inválido. */
    if (api_start(&e, false, false) != 0) {
        CHECK(!"api_start falhou");
        api_free(&e);
        return;
    }
    creds(b, sizeof b, "bia", PW);
    expect_error(post_json(e.port, R, b, NULL), 403, "signup_disabled");
    expect_error(post_json(e.port, R, "lixo", NULL), 403, "signup_disabled");
    char p[256];
    snprintf(p, sizeof p, "%s/users.json", e.env.dir);
    CHECK_INT_EQ(fx_mode(p), -1);
    expect_error(req(e.port, "POST", R, "text/plain", b, NULL, NULL), 415,
                 "unsupported_media_type");
    api_free(&e);

    /* Ligado. */
    if (api_start(&e, true, false) != 0) {
        CHECK(!"api_start falhou");
        api_free(&e);
        return;
    }
    snprintf(b, sizeof b, "{\"username\":\"bia\",\"password\":\"%s\",\"extra\":[1,{}]}", PW);
    net_response *r = post_json(e.port, R, b, NULL);
    CHECK(r != NULL);
    if (r != NULL) {
        CHECK_INT_EQ(r->status, 201);
        CHECK(net_header(r, "Set-Cookie") == NULL);
        CHECK(r->body_len == 48 && strncmp(r->body, "{\"id\":\"", 7) == 0 &&
              memcmp(r->body + 23, "\",\"username\":\"bia\",\"v\":1}", 25) == 0);
        if (r->body_len == 48) {
            char id[17];
            memcpy(id, r->body + 7, 16);
            id[16] = '\0';
            CHECK(storage_valid_id(id));
        }
        net_response_free(r);
    }
    char cookie[128];
    CHECK(do_login(e.port, "bia", PW, cookie, sizeof cookie));

    creds(b, sizeof b, "BIA", PW);
    expect_error(post_json(e.port, R, b, NULL), 409, "username_taken");
    creds(b, sizeof b, "b", PW);
    expect_error(post_json(e.port, R, b, NULL), 400, "invalid_username");
    creds(b, sizeof b, "bia@x", PW);
    expect_error(post_json(e.port, R, b, NULL), 400, "invalid_username");
    creds(b, sizeof b, "caio", "1234567");
    expect_error(post_json(e.port, R, b, NULL), 400, "invalid_password");
    {
        char big[1026];
        memset(big, 'x', 1025);
        big[1025] = '\0';
        creds(b, sizeof b, "caio", big);
        expect_error(post_json(e.port, R, b, NULL), 400, "invalid_password");
        big[1024] = '\0';
        creds(b, sizeof b, "caio", big);
        r = post_json(e.port, R, b, NULL);
        CHECK(r != NULL && r->status == 201);
        net_response_free(r);
    }
    /* Ordem: corpo → nome → senha → unicidade. */
    creds(b, sizeof b, "B", "curta");
    expect_error(post_json(e.port, R, b, NULL), 400, "invalid_username");
    creds(b, sizeof b, "bia", "curta");
    expect_error(post_json(e.port, R, b, NULL), 400, "invalid_password");
    const char *bad_bodies[] = {"lixo", "[]", "{\"username\":\"dani\"}",
                                "{\"username\":\"dani\",\"password\":12345678}", ""};
    for (size_t i = 0; i < sizeof bad_bodies / sizeof bad_bodies[0]; i++)
        expect_error(post_json(e.port, R, bad_bodies[i], NULL), 400, "invalid_body");
    expect_error(req(e.port, "POST", R, NULL, b, NULL, NULL), 415, "unsupported_media_type");
    r = req(e.port, "GET", R, NULL, NULL, NULL, NULL);
    CHECK(r != NULL && r->status == 405 && net_header(r, "Allow") != NULL &&
          strcmp(net_header(r, "Allow"), "POST") == 0);
    net_response_free(r);
    api_free(&e);
}

/* ------------------------------------------------------------------------------------ */
/* Senhas fora do disco e do log (SC-007)                                                */

SUITE(auth_api_secrets) {
    api_env e;
    if (api_start(&e, true, false) != 0) {
        CHECK(!"api_start falhou");
        api_free(&e);
        return;
    }
    const char *pws[] = {"segredo-alfa-123", "segredo-beta-456", "senha-errada-789"};
    char b[256], cookie[128];
    creds(b, sizeof b, "ana", pws[0]);
    net_response *r = post_json(e.port, "/api/auth/register", b, NULL);
    CHECK(r != NULL && r->status == 201);
    net_response_free(r);
    creds(b, sizeof b, "bia", pws[1]);
    r = post_json(e.port, "/api/auth/register", b, NULL);
    CHECK(r != NULL && r->status == 201);
    net_response_free(r);
    CHECK(do_login(e.port, "ana", pws[0], cookie, sizeof cookie));
    r = post_json(e.port, "/api/auth/logout", NULL, cookie);
    net_response_free(r);
    CHECK(do_login(e.port, "bia", pws[1], cookie, sizeof cookie));
    creds(b, sizeof b, "ana", pws[2]);
    r = post_json(e.port, "/api/auth/login", b, NULL);
    CHECK(r != NULL && r->status == 401);
    net_response_free(r);
    creds(b, sizeof b, "zeca", pws[2]);
    r = post_json(e.port, "/api/auth/login", b, NULL);
    net_response_free(r);
    api_stop(&e);

    for (size_t i = 0; i < 3; i++) {
        CHECK(!fx_tree_contains(e.env.base, pws[i], strlen(pws[i])));
        CHECK(e.logbuf == NULL || strstr(e.logbuf, pws[i]) == NULL);
    }
    CHECK(e.logbuf == NULL || strstr(e.logbuf, cookie + 17) == NULL);
    api_free(&e);
}
