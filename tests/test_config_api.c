/*
 * test_config_api.c — rotas da 003 contra o servidor real (porta efêmera, pasta de dados e
 * conteúdo de fixture em tmp/): quiz e submit (config_api_quiz), prévia e preservação
 * (config_api_preview), GET/PUT /api/config (config_api_rw) e metadados públicos
 * (content_api).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "auth_fixture.h"
#include "content_fixture.h"
#include "fixtures.h"
#include "harness.h"
#include "net_util.h"

static const char PW[] = "senha-de-teste-1";

typedef struct {
    af_env env;
    char *cdir;
    fixture fx;
    server *srv;
    uint16_t port;
    char *logbuf;
    size_t loglen;
    FILE *log;
} capi;

/* Sobe o servidor; rules != NULL substitui quiz_rules.json do fixture; with_content false
 * sobe sem conteúdo (rotas da 003 inexistentes). */
static int capi_start(capi *e, const char *rules, bool with_content) {
    memset(e, 0, sizeof *e);
    e->cdir = cf_dir_new();
    if (e->cdir == NULL) return -1;
    if (rules != NULL && cf_write(e->cdir, "quiz_rules.json", rules) != 0) return -1;
    auth_config cfg;
    af_config(&cfg, &e->env, false);
    if (af_open_with_content(&e->env, &cfg, e->cdir) != 0) return -1;
    if (fixture_create(&e->fx) != 0) return -1;
    e->log = open_memstream(&e->logbuf, &e->loglen);
    server_config sc;
    server_config_default(&sc);
    sc.port = 0;
    sc.log = NULL;
    sc.web_root = e->fx.web_root;
    sc.vendor_root = e->fx.vendor_root;
    sc.read_timeout_ms = 2000;
    sc.request_deadline_ms = 4000;
    sc.auth = e->env.a;
    sc.storage = e->env.st;
    sc.content = with_content ? e->env.c : NULL;
    if (server_start(&sc, &e->srv) != 0) return -1;
    e->port = server_port(e->srv);
    return 0;
}

static void capi_free(capi *e) {
    server_stop(e->srv);
    if (e->log) fclose(e->log);
    fixture_destroy(&e->fx);
    af_close(&e->env);
    cf_free(e->cdir);
    free(e->logbuf);
    memset(e, 0, sizeof *e);
}

static net_response *req(uint16_t port, const char *method, const char *target,
                         const char *ctype, const char *body, const char *cookie) {
    size_t blen = body ? strlen(body) : 0;
    size_t cap = 1024 + blen + (cookie ? strlen(cookie) : 0);
    char *buf = malloc(cap);
    int n = snprintf(buf, cap, "%s %s HTTP/1.1\r\nHost: h\r\n", method, target);
    if (ctype) n += snprintf(buf + n, cap - (size_t)n, "Content-Type: %s\r\n", ctype);
    if (cookie) n += snprintf(buf + n, cap - (size_t)n, "Cookie: %s\r\n", cookie);
    if (body || strcmp(method, "POST") == 0 || strcmp(method, "PUT") == 0)
        n += snprintf(buf + n, cap - (size_t)n, "Content-Length: %zu\r\n", blen);
    n += snprintf(buf + n, cap - (size_t)n, "\r\n%s", body ? body : "");
    net_response *r = net_request(port, buf, (size_t)n);
    free(buf);
    return r;
}

static net_response *jpost(uint16_t port, const char *t, const char *body, const char *cookie) {
    return req(port, "POST", t, "application/json", body, cookie);
}

static net_response *jput(uint16_t port, const char *t, const char *body, const char *cookie) {
    return req(port, "PUT", t, "application/json", body, cookie);
}

static net_response *get(uint16_t port, const char *t, const char *cookie) {
    return req(port, "GET", t, NULL, NULL, cookie);
}

/* Confere status e corpo exato; libera r. */
static void expect_at(const char *file, int line, net_response *r, int status, const char *body) {
    harness_checks++;
    if (r == NULL) {
        harness_fail(file, line, "sem resposta");
        return;
    }
    harness_checks++;
    if (r->status != status) harness_fail_int(file, line, "status", r->status, status);
    if (body != NULL) {
        harness_checks++;
        if (r->body_len != strlen(body) || memcmp(r->body, body, r->body_len) != 0) {
            char *got = strndup(r->body, r->body_len);
            harness_fail_str(file, line, "corpo", got, body);
            free(got);
        }
    }
    net_response_free(r);
}
#define EXPECT(r, status, body) expect_at(__FILE__, __LINE__, r, status, body)

/* Cria usuário e devolve cookie de sessão. */
static bool user_login(capi *e, const char *name, auth_user *u, char *cookie) {
    if (af_add_user(&e->env, name, PW, u) != AUTH_OK) return false;
    return af_login_cookie(&e->env, e->port, name, PW, cookie);
}

static void config_path(const capi *e, const char *id, char *out, size_t cap) {
    snprintf(out, cap, "%s/users/%s/config.json", e->env.dir, id);
}

static char *body_dup(const net_response *r) {
    return r ? strndup(r->body, r->body_len) : NULL;
}

/* Valor de "config" serializado a partir de um corpo {"v":1,"config":…}. */
static char *config_part(const char *body) {
    json_value *v = body ? json_parse(body, strlen(body), NULL, NULL) : NULL;
    char *s = v ? json_serialize(json_object_get(v, "config"), NULL) : NULL;
    json_free(v);
    return s;
}

#define ANS_A "{\"respostas\":{\"areas\":[\"tarefas\"],\"paleta\":\"claro\"}}"
#define ANS_B "{\"respostas\":{\"paleta\":\"escuro\",\"areas\":[\"tarefas\"]}}"

static const char CFG_A[] =
    "{\"v\":1,\"areas\":["
    "{\"id\":\"tarefas\",\"visivel\":true,\"visualizacao\":\"lista\"},"
    "{\"id\":\"projetos\",\"visivel\":false,\"visualizacao\":\"lista\"},"
    "{\"id\":\"habitos_criar\",\"visivel\":false,\"visualizacao\":\"lista\"},"
    "{\"id\":\"habitos_perder\",\"visivel\":false,\"visualizacao\":\"lista\"}],"
    "\"visualizacoes_habitos\":{},"
    "\"tema\":{\"paleta\":\"claro\",\"fonte\":\"sistema\",\"densidade\":\"compacta\"},"
    "\"quiz_concluido\":true,\"quiz_respostas\":{\"areas\":[\"tarefas\"],\"paleta\":\"claro\"}}";

SUITE(config_api_quiz) {
    capi e;
    if (capi_start(&e, NULL, true) != 0) {
        CHECK(!"capi_start falhou");
        capi_free(&e);
        return;
    }
    auth_user ana, bia;
    char ca[128], cb[128], path[256];
    CHECK(user_login(&e, "ana", &ana, ca));
    CHECK(user_login(&e, "bia", &bia, cb));
    config_path(&e, ana.id, path, sizeof path);

    EXPECT(get(e.port, "/api/quiz", NULL), 401, "{\"error\":\"unauthenticated\",\"v\":1}");
    net_response *r = get(e.port, "/api/quiz", ca);
    CHECK(r != NULL && r->status == 200);
    if (r != NULL) {
        size_t len;
        const char *want = content_json(e.env.c, CONTENT_JSON_QUIZ, &len);
        CHECK(r->body_len == len && memcmp(r->body, want, len) == 0);
        CHECK(net_body_contains(r, "{\"id\":\"areas\",\"tipo\":\"multipla\",\"obrigatoria\":true,"
                                   "\"min\":1,\"max\":4,\"texto\":\"O que acompanhar?\""));
        CHECK(net_body_contains(r, "{\"id\":\"paleta\",\"tipo\":\"unica\",\"obrigatoria\":true,"
                                   "\"texto\":\"Paleta\",\"opcoes\":[{\"id\":\"claro\","
                                   "\"texto\":\"Claro\"}"));
        CHECK(!net_body_contains(r, "regras") && !net_body_contains(r, "definir"));
        net_response_free(r);
    }

    EXPECT(req(e.port, "POST", "/api/quiz/submit", NULL, ANS_A, ca), 415,
           "{\"error\":\"unsupported_media_type\",\"v\":1}");
    EXPECT(jpost(e.port, "/api/quiz/submit", ANS_A, NULL), 401,
           "{\"error\":\"unauthenticated\",\"v\":1}");
    EXPECT(jpost(e.port, "/api/quiz/submit", "{\"respostas\":{\"areas\":[\"tarefas\"]}}", ca), 400,
           "{\"error\":\"invalid_answers\",\"pergunta\":\"paleta\",\"v\":1}");
    EXPECT(jpost(e.port, "/api/quiz/submit", "{\"respostas\":{\"cor\":\"a\\\"b\"}}", ca), 400,
           "{\"error\":\"invalid_answers\",\"pergunta\":\"cor\",\"v\":1}");
    EXPECT(jpost(e.port, "/api/quiz/submit", "nao json", ca), 400,
           "{\"error\":\"invalid_body\",\"v\":1}");
    EXPECT(jpost(e.port, "/api/quiz/submit", "{\"x\":1}", ca), 400,
           "{\"error\":\"invalid_body\",\"v\":1}");
    CHECK(fx_read_file(path, NULL) == NULL);

    /* Submit válido. */
    r = jpost(e.port, "/api/quiz/submit", ANS_A, ca);
    char *body_a = body_dup(r);
    char want[2048];
    snprintf(want, sizeof want, "{\"v\":1,\"config\":%s}", CFG_A);
    EXPECT(r, 200, want);
    char *file = fx_read_file(path, NULL);
    CHECK_STR_EQ(file, CFG_A);
    free(file);

    /* Mesmas respostas (outra ordem) em outro usuário → mesma resposta. */
    r = jpost(e.port, "/api/quiz/submit",
              "{\"respostas\":{\"paleta\":[\"claro\"],\"areas\":[\"tarefas\"]}}", cb);
    EXPECT(r, 200, body_a);
    free(body_a);

    EXPECT(get(e.port, "/api/quiz/submit", ca), 405, NULL);
    r = get(e.port, "/api/quiz/submit", ca);
    CHECK(r != NULL && r->status == 405);
    if (r) CHECK_STR_EQ(net_header(r, "Allow"), "POST");
    net_response_free(r);
    r = jpost(e.port, "/api/quiz", "{}", ca);
    CHECK(r != NULL && r->status == 405);
    if (r) CHECK_STR_EQ(net_header(r, "Allow"), "GET");
    net_response_free(r);
    capi_free(&e);

    /* Resultado sem área visível → 422, nada gravado. */
    if (capi_start(&e, "{\"v\":1,\"regras\":[{\"se\":[],\"definir\":{"
                       "\"area_visivel.tarefas\":false,\"area_visivel.projetos\":false,"
                       "\"area_visivel.habitos_criar\":false,\"area_visivel.habitos_perder\":false}}]}",
                   true) != 0) {
        CHECK(!"capi_start falhou");
        capi_free(&e);
        return;
    }
    CHECK(user_login(&e, "ana", &ana, ca));
    config_path(&e, ana.id, path, sizeof path);
    EXPECT(jpost(e.port, "/api/quiz/submit", ANS_A, ca), 422,
           "{\"error\":\"invalid_quiz_result\",\"v\":1}");
    EXPECT(jpost(e.port, "/api/quiz/preview", ANS_A, ca), 422,
           "{\"error\":\"invalid_quiz_result\",\"v\":1}");
    CHECK(fx_read_file(path, NULL) == NULL);
    capi_free(&e);
}

#define PUT_MONO                                                                           \
    "{\"areas\":["                                                                       \
    "{\"id\":\"tarefas\",\"visivel\":true,\"visualizacao\":\"lista\"},"                    \
    "{\"id\":\"projetos\",\"visivel\":false,\"visualizacao\":\"lista\"},"                  \
    "{\"id\":\"habitos_criar\",\"visivel\":false,\"visualizacao\":\"lista\"},"             \
    "{\"id\":\"habitos_perder\",\"visivel\":false,\"visualizacao\":\"lista\"}],"           \
    "\"visualizacoes_habitos\":{\"0123456789abcdef\":\"linha_tempo\"},"                    \
    "\"tema\":{\"paleta\":\"claro\",\"fonte\":\"mono\",\"densidade\":\"compacta\"}}"

SUITE(config_api_preview) {
    capi e;
    if (capi_start(&e, NULL, true) != 0) {
        CHECK(!"capi_start falhou");
        capi_free(&e);
        return;
    }
    auth_user ana;
    char ca[128], path[256];
    CHECK(user_login(&e, "ana", &ana, ca));
    config_path(&e, ana.id, path, sizeof path);

    /* Sem config gravada: sobrescritas vazias e nada gravado. */
    net_response *r = jpost(e.port, "/api/quiz/preview", ANS_A, ca);
    char want[2048];
    snprintf(want, sizeof want, "{\"v\":1,\"config\":%s,\"sobrescritas\":[]}", CFG_A);
    EXPECT(r, 200, want);
    CHECK(fx_read_file(path, NULL) == NULL);

    /* Submit + PUT personalizando fonte e uma visualização de hábito. */
    EXPECT(jpost(e.port, "/api/quiz/submit", ANS_A, ca), 200, NULL);
    EXPECT(jput(e.port, "/api/config", PUT_MONO, ca), 200, NULL);

    /* Prévia com outra paleta: só os campos tocados que mudam. */
    r = jpost(e.port, "/api/quiz/preview", ANS_B, ca);
    char *prev = body_dup(r);
    CHECK(r != NULL && r->status == 200);
    net_response_free(r);
    CHECK(prev != NULL &&
          strstr(prev, ",\"sobrescritas\":[{\"campo\":\"visualizacao.habitos_criar\","
                       "\"de\":\"lista\",\"para\":\"calendario\"},{\"campo\":\"tema.paleta\","
                       "\"de\":\"claro\",\"para\":\"escuro\"}]}") != NULL);
    char *before = fx_read_file(path, NULL);

    /* Submit com as mesmas respostas grava exatamente o config da prévia. */
    r = jpost(e.port, "/api/quiz/submit", ANS_B, ca);
    char *sub = body_dup(r);
    CHECK(r != NULL && r->status == 200);
    net_response_free(r);
    char *pc = config_part(prev), *sc = config_part(sub);
    CHECK(pc != NULL);
    CHECK_STR_EQ(sc, pc);
    char *file = fx_read_file(path, NULL);
    CHECK_STR_EQ(file, pc);
    CHECK(file != NULL && strstr(file, "\"fonte\":\"mono\"") != NULL);
    CHECK(file != NULL && strstr(file, "{\"0123456789abcdef\":\"linha_tempo\"}") != NULL);
    CHECK(file != NULL && strstr(file, "\"quiz_respostas\":{\"areas\":[\"tarefas\"],"
                                       "\"paleta\":\"escuro\"}") != NULL);
    CHECK(before != NULL && file != NULL && strcmp(before, file) != 0);
    free(file);
    free(before);
    free(pc);
    free(sc);
    free(prev);
    free(sub);

    EXPECT(jpost(e.port, "/api/quiz/preview", "{\"respostas\":{\"areas\":[\"x\"],\"paleta\":\"claro\"}}",
                 ca), 400, "{\"error\":\"invalid_answers\",\"pergunta\":\"areas\",\"v\":1}");
    r = get(e.port, "/api/quiz/preview", ca);
    CHECK(r != NULL && r->status == 405);
    if (r) CHECK_STR_EQ(net_header(r, "Allow"), "POST");
    net_response_free(r);
    capi_free(&e);
}

static const char DEFAULT_CFG[] =
    "{\"v\":1,\"areas\":["
    "{\"id\":\"tarefas\",\"visivel\":true,\"visualizacao\":\"lista\"},"
    "{\"id\":\"projetos\",\"visivel\":true,\"visualizacao\":\"lista\"},"
    "{\"id\":\"habitos_criar\",\"visivel\":true,\"visualizacao\":\"lista\"},"
    "{\"id\":\"habitos_perder\",\"visivel\":true,\"visualizacao\":\"lista\"}],"
    "\"visualizacoes_habitos\":{},"
    "\"tema\":{\"paleta\":\"claro\",\"fonte\":\"sistema\",\"densidade\":\"compacta\"},"
    "\"quiz_concluido\":false,\"quiz_respostas\":{}}";

SUITE(config_api_rw) {
    capi e;
    if (capi_start(&e, NULL, true) != 0) {
        CHECK(!"capi_start falhou");
        capi_free(&e);
        return;
    }
    auth_user ana, bia;
    char ca[128], cb[128], path[256], pathb[256];
    CHECK(user_login(&e, "ana", &ana, ca));
    CHECK(user_login(&e, "bia", &bia, cb));
    config_path(&e, ana.id, path, sizeof path);
    config_path(&e, bia.id, pathb, sizeof pathb);

    EXPECT(get(e.port, "/api/config", NULL), 401, "{\"error\":\"unauthenticated\",\"v\":1}");
    EXPECT(get(e.port, "/api/config", ca), 200, DEFAULT_CFG);
    CHECK(fx_read_file(path, NULL) == NULL);
    EXPECT(req(e.port, "PUT", "/api/config", NULL, PUT_MONO, ca), 415,
           "{\"error\":\"unsupported_media_type\",\"v\":1}");
    EXPECT(jput(e.port, "/api/config", PUT_MONO, NULL), 401,
           "{\"error\":\"unauthenticated\",\"v\":1}");

    /* PUT válido (sem quiz feito) e GET devolve o mesmo. */
    net_response *r = jput(e.port, "/api/config", PUT_MONO, ca);
    char *put_body = body_dup(r);
    CHECK(r != NULL && r->status == 200);
    net_response_free(r);
    CHECK(put_body != NULL && strstr(put_body, "\"quiz_concluido\":false,\"quiz_respostas\":{}}"));
    EXPECT(get(e.port, "/api/config", ca), 200, put_body);
    char *file = fx_read_file(path, NULL);
    CHECK_STR_EQ(file, put_body);
    free(file);
    free(put_body);

    /* PUT inválido: 400 com código e campo; arquivo intacto. */
    char *before = fx_read_file(path, NULL);
    EXPECT(jput(e.port, "/api/config",
                "{\"areas\":[],\"visualizacoes_habitos\":{},\"tema\":{\"paleta\":\"claro\","
                "\"fonte\":\"sistema\",\"densidade\":\"compacta\"}}", ca),
           400, "{\"error\":\"invalid_areas\",\"campo\":\"areas\",\"v\":1}");
    EXPECT(jput(e.port, "/api/config", "nao json", ca), 400, "{\"error\":\"invalid_body\",\"v\":1}");
    EXPECT(jput(e.port, "/api/config", "[]", ca), 400, "{\"error\":\"invalid_body\",\"v\":1}");
    char *after = fx_read_file(path, NULL);
    CHECK_STR_EQ(after, before);
    free(after);
    free(before);

    /* PUT preserva os campos do quiz gravados. */
    EXPECT(jpost(e.port, "/api/quiz/submit", ANS_B, ca), 200, NULL);
    r = jput(e.port, "/api/config", PUT_MONO, ca);
    CHECK(r != NULL && r->status == 200);
    CHECK(r != NULL && net_body_contains(r, "\"quiz_concluido\":true,\"quiz_respostas\":"
                                            "{\"areas\":[\"tarefas\"],\"paleta\":\"escuro\"}}"));
    CHECK(r != NULL && net_body_contains(r, "\"paleta\":\"claro\",\"fonte\":\"mono\""));
    net_response_free(r);

    /* "user_id" no corpo não muda a pasta usada. */
    char body[2048];
    snprintf(body, sizeof body, "{\"user_id\":\"%s\",%s", bia.id, PUT_MONO + 1);
    EXPECT(jput(e.port, "/api/config", body, ca), 200, NULL);
    CHECK(fx_read_file(pathb, NULL) == NULL);

    /* Arquivo corrompido: 500 config_unreadable em todas as rotas; arquivo intacto. */
    static const char junk[] = "{\"v\":1,\"areas\":\"quebrado\"}";
    CHECK_INT_EQ(fx_write_file(path, junk, strlen(junk)), 0);
    const char *UNR = "{\"error\":\"config_unreadable\",\"v\":1}";
    EXPECT(get(e.port, "/api/config", ca), 500, UNR);
    EXPECT(jput(e.port, "/api/config", PUT_MONO, ca), 500, UNR);
    EXPECT(jpost(e.port, "/api/quiz/preview", ANS_A, ca), 500, UNR);
    EXPECT(jpost(e.port, "/api/quiz/submit", ANS_A, ca), 500, UNR);
    size_t n = 0;
    file = fx_read_file(path, &n);
    CHECK(file != NULL && n == strlen(junk) && memcmp(file, junk, n) == 0);
    free(file);

    r = jpost(e.port, "/api/config", "{}", ca);
    CHECK(r != NULL && r->status == 405);
    if (r) CHECK_STR_EQ(net_header(r, "Allow"), "GET, PUT");
    net_response_free(r);
    capi_free(&e);
}

/* Serialização de json_object_get(body, key). */
static char *section(const char *body, size_t len, const char *key) {
    json_value *v = json_parse(body, len, NULL, NULL);
    char *s = v ? json_serialize(json_object_get(v, key), NULL) : NULL;
    json_free(v);
    return s;
}

SUITE(content_api) {
    capi e;
    if (capi_start(&e, NULL, true) != 0) {
        CHECK(!"capi_start falhou");
        capi_free(&e);
        return;
    }
    net_response *all = get(e.port, "/api/content", NULL);
    CHECK(all != NULL && all->status == 200);
    if (all == NULL) {
        capi_free(&e);
        return;
    }
    CHECK_STR_EQ(net_header(all, "Cache-Control"), "no-cache");
    CHECK_STR_EQ(net_header(all, "Content-Type"), "application/json");
    CHECK(strncmp(all->body, "{\"v\":1,\"temas\":[{\"id\":\"claro\",\"texto\":\"Claro\",\"tokens\":"
                             "{\"--bg\":\"#f7f7f5\"", 60) == 0);
    for (size_t i = 0; i < CONTENT_TOKEN_COUNT; i++) {
        char tk[32];
        snprintf(tk, sizeof tk, "\"%s\":", content_token_name(i));
        CHECK(net_body_contains(all, tk));
    }
    CHECK(net_body_contains(all, "\"densidades\":[{\"id\":\"compacta\",\"texto\":\"Compacta\"},"
                                 "{\"id\":\"espacada\",\"texto\":\"Espaçada\"}]"));
    CHECK(net_body_contains(all, "\"padrao\":{\"paleta\":\"claro\",\"fonte\":\"sistema\","
                                 "\"densidade\":\"compacta\"}"));
    CHECK(net_body_contains(all, "\"visualizacoes\":{\"tarefas\":[\"lista\"],\"projetos\":[\"lista\"],"
                                 "\"habitos_criar\":[\"lista\",\"calendario\",\"linha_tempo\"],"
                                 "\"habitos_perder\":[\"lista\",\"calendario\",\"linha_tempo\"]}"));
    CHECK(net_body_contains(all, "\"presets\":[{\"id\":\"personalizado\",\"texto\":\"Personalizado\"}]}"));
    CHECK(net_body_contains(all, "\"textos\":{\"app.nome\":\"Notchlog\""));
    CHECK(!net_body_contains(all, "perguntas") && !net_body_contains(all, "regras"));

    static const struct {
        const char *path;
        const char *keys[6];
    } subs[] = {
        {"/api/content/themes", {"temas", "fontes", "densidades", "padrao", "visualizacoes", NULL}},
        {"/api/content/strings", {"textos", NULL}},
        {"/api/content/presets", {"presets", NULL}},
    };
    for (size_t i = 0; i < 3; i++) {
        net_response *r = get(e.port, subs[i].path, NULL);
        CHECK(r != NULL && r->status == 200);
        if (r == NULL) continue;
        CHECK_STR_EQ(net_header(r, "Cache-Control"), "no-cache");
        CHECK(strncmp(r->body, "{\"v\":1,", 7) == 0);
        for (size_t k = 0; subs[i].keys[k]; k++) {
            char *a = section(all->body, all->body_len, subs[i].keys[k]);
            char *b = section(r->body, r->body_len, subs[i].keys[k]);
            CHECK(a != NULL);
            CHECK_STR_EQ(b, a);
            /* E byte a byte no corpo: a seção aparece igual nas duas respostas. */
            CHECK(a != NULL && net_body_contains(r, a));
            free(a);
            free(b);
        }
        net_response_free(r);
    }
    net_response_free(all);

    net_response *r = jpost(e.port, "/api/content", "{}", NULL);
    CHECK(r != NULL && r->status == 405);
    if (r) CHECK_STR_EQ(net_header(r, "Allow"), "GET");
    net_response_free(r);
    r = jpost(e.port, "/api/content/themes", "{}", NULL);
    CHECK(r != NULL && r->status == 405);
    net_response_free(r);
    EXPECT(get(e.port, "/api/content/outra", NULL), 404, NULL);
    /* Rotas não públicas continuam no-store. */
    r = get(e.port, "/api/health", NULL);
    CHECK(r != NULL && r->status == 200);
    if (r) CHECK_STR_EQ(net_header(r, "Cache-Control"), "no-store");
    net_response_free(r);
    capi_free(&e);

    /* Servidor sem conteúdo: rotas da 003 não existem (compatibilidade 001/002). */
    if (capi_start(&e, NULL, false) != 0) {
        CHECK(!"capi_start falhou");
        capi_free(&e);
        return;
    }
    EXPECT(get(e.port, "/api/content", NULL), 404, NULL);
    EXPECT(get(e.port, "/api/quiz", NULL), 404, NULL);
    EXPECT(get(e.port, "/api/config", NULL), 404, NULL);
    capi_free(&e);
}
