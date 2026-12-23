/*
 * test_habits_api.c — rotas de hábitos contra o servidor real (porta efêmera, pasta de dados em
 * tmp/, contas ana e bia): cadastro (habits_api_crud), registros (habits_api_entries), travamento
 * (habits_api_locked), Hoje (habits_api_today), calendário (habits_api_calendar), série
 * (habits_api_series) e isolamento entre usuários (habits_api_isolation).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "habits_fixture.h"
#include "harness.h"

#define JSON "application/json"
#define FREQ ",\"frequencia\":{\"tipo\":\"diaria\"}"

/* Requisição como ana (ou sem cookie com ck = NULL); devolve o status e, se body_out != NULL, o
 * corpo (free). */
static int call(hf_env *e, const char *ck, const char *method, const char *target,
                const char *ctype, const char *body, char **body_out) {
    net_response *r = hf_req(e->port, method, target, ctype, body, ck);
    int st = r ? r->status : 0;
    if (body_out != NULL) {
        *body_out = NULL;
        if (r != NULL && r->body != NULL) {
            *body_out = malloc(r->body_len + 1);
            memcpy(*body_out, r->body, r->body_len);
            (*body_out)[r->body_len] = '\0';
        }
    }
    net_response_free(r);
    return st;
}

/* Status e corpo exatos. */
#define EXPECT(e, ck, method, target, ctype, body, status, want_body)                    \
    do {                                                                                  \
        char *b_ = NULL;                                                                  \
        CHECK_INT_EQ(call(e, ck, method, target, ctype, body, &b_), status);              \
        CHECK_STR_EQ(b_, want_body);                                                      \
        free(b_);                                                                         \
    } while (0)

/* Só o status. */
#define EXPECT_STATUS(e, ck, method, target, ctype, body, status)                         \
    CHECK_INT_EQ(call(e, ck, method, target, ctype, body, NULL), status)

/* Status e erro (com campo opcional). */
static void expect_error(hf_env *e, const char *ck, const char *method, const char *target,
                         const char *body, int status, const char *code, const char *campo,
                         int line) {
    char *b = NULL;
    int st = call(e, ck, method, target, JSON, body, &b);
    char want[256];
    if (campo != NULL)
        snprintf(want, sizeof want, "{\"error\":\"%s\",\"campo\":\"%s\",\"v\":1}", code, campo);
    else
        snprintf(want, sizeof want, "{\"error\":\"%s\",\"v\":1}", code);
    if (st != status || b == NULL || strcmp(b, want) != 0)
        fprintf(stderr, "  (linha %d: %s %s → %d %s)\n", line, method, target, st, b ? b : "");
    CHECK_INT_EQ(st, status);
    CHECK_STR_EQ(b, want);
    free(b);
}
#define EXPECT_ERR(e, ck, method, target, body, status, code, campo)                      \
    expect_error(e, ck, method, target, body, status, code, campo, __LINE__)

/* Cria um hábito via HTTP como o dono do cookie e copia o id. */
static int post_habit(hf_env *e, const char *ck, const char *body, char id[17]) {
    char *b = NULL;
    int st = call(e, ck, "POST", "/api/habits", JSON, body, &b);
    id[0] = '\0';
    json_value *v = b ? json_parse(b, strlen(b), NULL, NULL) : NULL;
    const char *s = json_string(json_object_get(json_object_get(v, "habito"), "id"), NULL);
    if (s != NULL) snprintf(id, 17, "%s", s);
    json_free(v);
    free(b);
    return st;
}

/* Cria um registro via HTTP e copia o id. */
static int post_entry(hf_env *e, const char *ck, const char *hid, const char *body, char id[17]) {
    char target[96], *b = NULL;
    snprintf(target, sizeof target, "/api/habits/%s/entries", hid);
    int st = call(e, ck, "POST", target, JSON, body, &b);
    id[0] = '\0';
    json_value *v = b ? json_parse(b, strlen(b), NULL, NULL) : NULL;
    const char *s = json_string(json_object_get(json_object_get(v, "registro"), "id"), NULL);
    if (s != NULL) snprintf(id, 17, "%s", s);
    json_free(v);
    free(b);
    return st;
}

/* Bytes dos dois arquivos de um usuário, para conferir que nada mudou. */
static char *files_of(hf_env *e, const char *uid) {
    size_t l1 = 0, l2 = 0;
    char *a = hf_read(e, uid, "habitos.json", &l1), *b = hf_read(e, uid, "registros.log", &l2);
    char *out = malloc(l1 + l2 + 8);
    snprintf(out, l1 + l2 + 8, "%s\n--\n%s", a ? a : "", b ? b : "");
    free(a);
    free(b);
    return out;
}

static int serve(hf_env *e) {
    if (hf_open(e) != 0) return -1;
    return hf_serve(e);
}

SUITE(habits_api_crud) {
    hf_env e;
    CHECK_INT_EQ(serve(&e), 0);
    const char *ana = e.ana_cookie, *bia = e.bia_cookie;

    EXPECT(&e, ana, "GET", "/api/habits", NULL, NULL, 200, "{\"v\":1,\"habitos\":[]}");

    /* 201 com o formato do hábito. */
    char *b = NULL;
    CHECK_INT_EQ(call(&e, ana, "POST", "/api/habits", JSON,
                      "{\"nome\":\"Cigarro\",\"direcao\":\"perder\",\"tipo_medida\":\"quantidade\","
                      "\"parametros\":{\"unidade\":\"cigarros\"},\"meta\":{\"valor\":5}}",
                      &b),
                 201);
    json_value *v = b ? json_parse(b, strlen(b), NULL, NULL) : NULL;
    const char *hid0 = json_string(json_object_get(json_object_get(v, "habito"), "id"), NULL);
    CHECK(hid0 != NULL && storage_valid_id(hid0));
    char hid[17] = "";
    if (hid0) snprintf(hid, sizeof hid, "%s", hid0);
    char want[512];
    snprintf(want, sizeof want,
             "{\"v\":1,\"habito\":{\"id\":\"%s\",\"nome\":\"Cigarro\",\"direcao\":\"perder\","
             "\"tipo_medida\":\"quantidade\",\"parametros\":{\"unidade\":\"cigarros\"},"
             "\"meta\":{\"valor\":5,\"periodo\":\"dia\"},\"preset\":\"personalizado\","
             "\"arquivado\":false}}",
             hid);
    CHECK_STR_EQ(b, want);
    json_free(v);
    free(b);

    char target[128];
    snprintf(target, sizeof target, "/api/habits/%s", hid);
    EXPECT(&e, ana, "GET", target, NULL, NULL, 200, want);
    snprintf(want, sizeof want,
             "{\"v\":1,\"habitos\":[{\"id\":\"%s\",\"nome\":\"Cigarro\",\"direcao\":\"perder\","
             "\"tipo_medida\":\"quantidade\",\"parametros\":{\"unidade\":\"cigarros\"},"
             "\"meta\":{\"valor\":5,\"periodo\":\"dia\"},\"preset\":\"personalizado\","
             "\"arquivado\":false}]}",
             hid);
    EXPECT(&e, ana, "GET", "/api/habits", NULL, NULL, 200, want);

    /* PUT 200; sem arquivado → invalid_body com campo. */
    EXPECT_ERR(&e, ana, "PUT", target,
               "{\"nome\":\"C\",\"direcao\":\"perder\",\"tipo_medida\":\"quantidade\","
               "\"parametros\":{\"unidade\":\"cigarros\"}}",
               400, "invalid_body", "arquivado");
    snprintf(want, sizeof want,
             "{\"v\":1,\"habito\":{\"id\":\"%s\",\"nome\":\"C\",\"direcao\":\"perder\","
             "\"tipo_medida\":\"quantidade\",\"parametros\":{\"unidade\":\"cigarros\"},"
             "\"preset\":\"personalizado\",\"arquivado\":false}}",
             hid);
    EXPECT(&e, ana, "PUT", target, JSON,
           "{\"nome\":\"C\",\"direcao\":\"perder\",\"tipo_medida\":\"quantidade\","
           "\"parametros\":{\"unidade\":\"cigarros\"},\"arquivado\":false}",
           200, want);

    /* Arquivar: corpo ignorado (vazio ou lixo), idempotente. */
    snprintf(target, sizeof target, "/api/habits/%s/archive", hid);
    snprintf(want, sizeof want,
             "{\"v\":1,\"habito\":{\"id\":\"%s\",\"nome\":\"C\",\"direcao\":\"perder\","
             "\"tipo_medida\":\"quantidade\",\"parametros\":{\"unidade\":\"cigarros\"},"
             "\"preset\":\"personalizado\",\"arquivado\":true}}",
             hid);
    EXPECT(&e, ana, "POST", target, JSON, NULL, 200, want);
    EXPECT(&e, ana, "POST", target, JSON, "nao json", 200, want);

    /* Erros de validação com campo. */
    EXPECT_ERR(&e, ana, "POST", "/api/habits", "{", 400, "invalid_body", NULL);
    EXPECT_ERR(&e, ana, "POST", "/api/habits", "[1]", 400, "invalid_body", NULL);
    EXPECT_ERR(&e, ana, "POST", "/api/habits",
               "{\"nome\":\"a\",\"direcao\":\"criar\",\"tipo_medida\":\"quantidade\"" FREQ "}", 400,
               "invalid_params", "parametros.unidade");
    EXPECT_ERR(&e, ana, "POST", "/api/habits",
               "{\"nome\":\"a\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\"}", 400,
               "invalid_frequency", "frequencia");

    /* 401 sem cookie (ou com cookie inválido) em todas as rotas, antes de qualquer outra coisa. */
    static const struct {
        const char *method, *path;
    } rotas[] = {
        {"GET", "/api/habits"},
        {"POST", "/api/habits"},
        {"GET", "/api/habits/0123456789abcdef"},
        {"PUT", "/api/habits/0123456789abcdef"},
        {"POST", "/api/habits/0123456789abcdef/archive"},
        {"GET", "/api/habits/0123456789abcdef/entries"},
        {"POST", "/api/habits/0123456789abcdef/entries"},
        {"GET", "/api/habits/0123456789abcdef/calendar"},
        {"GET", "/api/habits/0123456789abcdef/series"},
        {"PUT", "/api/entries/0123456789abcdef"},
        {"DELETE", "/api/entries/0123456789abcdef"},
        {"GET", "/api/today"},
        {"GET", "/api/habits/XYZ"},
    };
    for (size_t i = 0; i < sizeof rotas / sizeof rotas[0]; i++) {
        EXPECT_ERR(&e, NULL, rotas[i].method, rotas[i].path, "{}", 401, "unauthenticated", NULL);
        EXPECT_ERR(&e, "notchlog_session=00", rotas[i].method, rotas[i].path, "{}", 401,
                   "unauthenticated", NULL);
    }

    /* 415 em métodos mutáveis sem application/json (antes do 401). */
    EXPECT_STATUS(&e, ana, "POST", "/api/habits", "text/plain", "{}", 415);
    EXPECT_STATUS(&e, NULL, "POST", "/api/habits", NULL, "{}", 415);
    EXPECT_STATUS(&e, ana, "PUT", "/api/habits/0123456789abcdef", "text/plain", "{}", 415);
    EXPECT_STATUS(&e, ana, "DELETE", "/api/entries/0123456789abcdef", NULL, NULL, 415);

    /* 405 com Allow. */
    static const struct {
        const char *method, *path, *allow;
    } nao[] = {
        {"DELETE", "/api/habits/0123456789abcdef", "GET, PUT"},
        {"PATCH", "/api/habits", "GET, POST"},
        {"GET", "/api/habits/0123456789abcdef/archive", "POST"},
        {"PUT", "/api/habits/0123456789abcdef/entries", "GET, POST"},
        {"GET", "/api/entries/0123456789abcdef", "PUT, DELETE"},
        {"POST", "/api/today", "GET"},
        {"POST", "/api/habits/0123456789abcdef/calendar", "GET"},
        {"DELETE", "/api/habits/0123456789abcdef/series", "GET"},
    };
    for (size_t i = 0; i < sizeof nao / sizeof nao[0]; i++) {
        net_response *r = hf_req(e.port, nao[i].method, nao[i].path, JSON, "{}", ana);
        CHECK(r != NULL);
        if (r == NULL) continue;
        CHECK_INT_EQ(r->status, 405);
        CHECK_STR_EQ(net_header(r, "Allow"), nao[i].allow);
        net_response_free(r);
    }

    /* 404: inexistente, malformado, caminhos vizinhos. */
    EXPECT_ERR(&e, ana, "GET", "/api/habits/0123456789abcdef", NULL, 404, "habit_not_found", NULL);
    EXPECT_ERR(&e, ana, "GET", "/api/habits/0123456789ABCDEF", NULL, 404, "habit_not_found", NULL);
    EXPECT_ERR(&e, ana, "GET", "/api/habits/0123", NULL, 404, "habit_not_found", NULL);
    EXPECT_ERR(&e, ana, "PUT", "/api/habits/xyz", "nao json", 404, "habit_not_found", NULL);
    EXPECT_ERR(&e, ana, "POST", "/api/habits/0123456789abcdef/archive", NULL, 404, "habit_not_found",
               NULL);
    {
        char longo[200] = "/api/habits/";
        memset(longo + 12, 'a', 100);
        EXPECT_ERR(&e, ana, "GET", longo, NULL, 404, "habit_not_found", NULL);
    }
    EXPECT_ERR(&e, ana, "PUT", "/api/entries/zz", "{}", 404, "entry_not_found", NULL);
    EXPECT_STATUS(&e, ana, "GET", "/api/habits/", NULL, NULL, 404);
    EXPECT_STATUS(&e, ana, "GET", "/api/habits//entries", NULL, NULL, 404);
    EXPECT_STATUS(&e, ana, "GET", "/api/habits/0123456789abcdef/outra", NULL, NULL, 404);
    EXPECT_STATUS(&e, ana, "GET", "/api/habits/0123456789abcdef/entries/x", NULL, NULL, 404);

    /* Isolamento: bia não lê, não altera e não arquiva hábitos de ana, nem os vê na lista. */
    char h2[17];
    CHECK_INT_EQ(post_habit(&e, ana,
                            "{\"nome\":\"Ler\",\"direcao\":\"criar\",\"tipo_medida\":\"duracao\"" FREQ
                            "}",
                            h2),
                 201);
    char *antes = files_of(&e, e.ana);
    snprintf(target, sizeof target, "/api/habits/%s", h2);
    EXPECT_ERR(&e, bia, "GET", target, NULL, 404, "habit_not_found", NULL);
    EXPECT_ERR(&e, bia, "PUT", target,
               "{\"nome\":\"X\",\"direcao\":\"criar\",\"tipo_medida\":\"duracao\"" FREQ
               ",\"arquivado\":true}",
               404, "habit_not_found", NULL);
    snprintf(target, sizeof target, "/api/habits/%s/archive", h2);
    EXPECT_ERR(&e, bia, "POST", target, NULL, 404, "habit_not_found", NULL);
    EXPECT(&e, bia, "GET", "/api/habits", NULL, NULL, 200, "{\"v\":1,\"habitos\":[]}");
    char *depois = files_of(&e, e.ana);
    CHECK_STR_EQ(depois, antes);
    free(antes);
    free(depois);
    hf_close(&e);

    /* Sem cfg.habits as rotas não existem. */
    af_env a;
    CHECK_INT_EQ(af_open(&a, NULL), 0);
    fixture fx;
    CHECK_INT_EQ(fixture_create(&fx), 0);
    server_config sc;
    server_config_default(&sc);
    sc.port = 0;
    sc.log = NULL;
    sc.web_root = fx.web_root;
    sc.vendor_root = fx.vendor_root;
    sc.auth = a.a;
    sc.storage = a.st;
    server *srv = NULL;
    CHECK_INT_EQ(server_start(&sc, &srv), 0);
    for (size_t i = 0; srv != NULL && i < sizeof rotas / sizeof rotas[0]; i++) {
        net_response *r = hf_req(server_port(srv), rotas[i].method, rotas[i].path, JSON, "{}", NULL);
        CHECK(r != NULL && r->status == 404);
        net_response_free(r);
    }
    server_stop(srv);
    fixture_destroy(&fx);
    af_close(&a);
}

SUITE(habits_api_entries) {
    hf_env e;
    CHECK_INT_EQ(serve(&e), 0);
    const char *ana = e.ana_cookie, *bia = e.bia_cookie;
    char h[17], e1[17], e2[17], target[160], want[768];
    CHECK_INT_EQ(post_habit(&e, ana, "{\"nome\":\"Ler\",\"direcao\":\"criar\",\"tipo_medida\":\"duracao\"" FREQ "}", h),
                 201);

    /* 201 com o registro completo. */
    snprintf(target, sizeof target, "/api/habits/%s/entries", h);
    char *b = NULL;
    CHECK_INT_EQ(call(&e, ana, "POST", target, JSON,
                      "{\"data\":\"2026-12-19\",\"valor\":30,\"nota\":\"capítulo 3\"}", &b),
                 201);
    json_value *v = b ? json_parse(b, strlen(b), NULL, NULL) : NULL;
    const char *id = json_string(json_object_get(json_object_get(v, "registro"), "id"), NULL);
    snprintf(e1, sizeof e1, "%s", id ? id : "");
    snprintf(want, sizeof want,
             "{\"v\":1,\"registro\":{\"id\":\"%s\",\"habito_id\":\"%s\",\"data\":\"2026-12-19\","
             "\"momento_do_registro\":\"2026-12-20T12:00:00.000Z\",\"valor\":30,"
             "\"nota\":\"capítulo 3\"}}",
             e1, h);
    CHECK_STR_EQ(b, want);
    json_free(v);
    free(b);
    CHECK_INT_EQ(post_entry(&e, ana, h, "{\"data\":\"2026-12-20\",\"valor\":5}", e2), 201);

    /* GET com e sem filtros. */
    snprintf(want, sizeof want,
             "{\"v\":1,\"registros\":[{\"id\":\"%s\",\"habito_id\":\"%s\",\"data\":\"2026-12-20\","
             "\"momento_do_registro\":\"2026-12-20T12:00:00.000Z\",\"valor\":5},"
             "{\"id\":\"%s\",\"habito_id\":\"%s\",\"data\":\"2026-12-19\","
             "\"momento_do_registro\":\"2026-12-20T12:00:00.000Z\",\"valor\":30,"
             "\"nota\":\"capítulo 3\"}]}",
             e2, h, e1, h);
    EXPECT(&e, ana, "GET", target, NULL, NULL, 200, want);
    snprintf(target, sizeof target, "/api/habits/%s/entries?x=1&from=2026-12-20#frag", h);
    b = NULL;
    CHECK_INT_EQ(call(&e, ana, "GET", target, NULL, NULL, &b), 200);
    CHECK(b != NULL && strstr(b, e2) != NULL && strstr(b, e1) == NULL);
    free(b);
    snprintf(target, sizeof target, "/api/habits/%s/entries?to=2026-12-19", h);
    b = NULL;
    CHECK_INT_EQ(call(&e, ana, "GET", target, NULL, NULL, &b), 200);
    CHECK(b != NULL && strstr(b, e1) != NULL && strstr(b, e2) == NULL);
    free(b);

    /* Erros de query. */
    snprintf(target, sizeof target, "/api/habits/%s/entries?from=2026-12-21&to=2026-12-20", h);
    EXPECT_ERR(&e, ana, "GET", target, NULL, 400, "invalid_range", NULL);
    snprintf(target, sizeof target, "/api/habits/%s/entries?from=2026-1-2", h);
    EXPECT_ERR(&e, ana, "GET", target, NULL, 400, "invalid_date", "from");
    snprintf(target, sizeof target, "/api/habits/%s/entries?to=ontem", h);
    EXPECT_ERR(&e, ana, "GET", target, NULL, 400, "invalid_date", "to");
    snprintf(target, sizeof target, "/api/habits/%s/entries?from=2026-12-01&from=2026-12-02", h);
    EXPECT_ERR(&e, ana, "GET", target, NULL, 400, "invalid_query", "from");
    snprintf(target, sizeof target, "/api/habits/%s/entries?from=%%zz", h);
    EXPECT_ERR(&e, ana, "GET", target, NULL, 400, "invalid_query", "from");
    snprintf(target, sizeof target, "/api/habits/%s/entries?from=", h);
    EXPECT_ERR(&e, ana, "GET", target, NULL, 400, "invalid_date", "from");

    /* PUT 200; DELETE 204 sem corpo; 409 e 404 de cada caso. */
    snprintf(target, sizeof target, "/api/entries/%s", e1);
    snprintf(want, sizeof want,
             "{\"v\":1,\"registro\":{\"id\":\"%s\",\"habito_id\":\"%s\",\"data\":\"2026-12-18\","
             "\"momento_do_registro\":\"2026-12-20T12:00:00.000Z\",\"valor\":31}}",
             e1, h);
    EXPECT(&e, ana, "PUT", target, JSON, "{\"data\":\"2026-12-18\",\"valor\":31}", 200, want);
    EXPECT_ERR(&e, ana, "PUT", target,
               "{\"habito_id\":\"0123456789abcdef\",\"data\":\"2026-12-18\",\"valor\":31}", 409,
               "habit_change_not_allowed", NULL);
    EXPECT_ERR(&e, ana, "PUT", target, "{\"data\":\"2026-12-18\",\"valor\":0}", 400, "invalid_value",
               "valor");
    EXPECT_ERR(&e, ana, "PUT", target, "{\"data\":\"2026-12-22\",\"valor\":1}", 400, "invalid_date",
               "data");
    EXPECT_ERR(&e, ana, "PUT", target, "{", 400, "invalid_body", NULL);
    EXPECT_STATUS(&e, ana, "DELETE", target, NULL, NULL, 415);
    EXPECT_STATUS(&e, ana, "DELETE", target, "text/plain", NULL, 415);
    {
        net_response *r = hf_req(e.port, "DELETE", target, JSON, NULL, ana);
        CHECK(r != NULL && r->status == 204 && r->body_len == 0);
        CHECK(r != NULL && net_header(r, "Content-Type") == NULL);
        net_response_free(r);
    }
    EXPECT_ERR(&e, ana, "DELETE", target, NULL, 409, "entry_deleted", NULL);
    EXPECT_ERR(&e, ana, "PUT", target, "{\"data\":\"2026-12-18\",\"valor\":31}", 409, "entry_deleted",
               NULL);
    EXPECT_ERR(&e, ana, "DELETE", "/api/entries/0123456789abcdef", NULL, 404, "entry_not_found", NULL);
    EXPECT_ERR(&e, ana, "PUT", "/api/entries/0123456789abcdef", "{\"data\":\"2026-12-18\",\"valor\":31}",
               404, "entry_not_found", NULL);
    EXPECT_ERR(&e, ana, "DELETE", "/api/entries/0123456789ABCDEF", NULL, 404, "entry_not_found", NULL);
    EXPECT_ERR(&e, ana, "POST", "/api/habits/0123456789abcdef/entries", "{\"data\":\"2026-12-18\",\"valor\":1}",
               404, "habit_not_found", NULL);
    EXPECT_ERR(&e, ana, "GET", "/api/habits/0123456789abcdef/entries", NULL, 404, "habit_not_found", NULL);
    snprintf(target, sizeof target, "/api/habits/%s/entries", h);
    EXPECT_ERR(&e, ana, "POST", target, "{\"data\":\"2026-12-18\"}", 400, "invalid_body", "valor");
    EXPECT_ERR(&e, ana, "POST", target, "{\"data\":\"2026-12-18\",\"valor\":1,\"nota\":[]}", 400,
               "invalid_note", "nota");

    /* Arquivado: POST 409; GET 200. */
    snprintf(target, sizeof target, "/api/habits/%s/archive", h);
    EXPECT_STATUS(&e, ana, "POST", target, JSON, NULL, 200);
    snprintf(target, sizeof target, "/api/habits/%s/entries", h);
    EXPECT_ERR(&e, ana, "POST", target, "{\"data\":\"2026-12-18\",\"valor\":1}", 409, "habit_archived",
               NULL);
    EXPECT_STATUS(&e, ana, "GET", target, NULL, NULL, 200);

    /* Isolamento: bia recebe 404 ao listar, criar, editar e excluir registros de ana. */
    char *antes = files_of(&e, e.ana);
    EXPECT_ERR(&e, bia, "GET", target, NULL, 404, "habit_not_found", NULL);
    EXPECT_ERR(&e, bia, "POST", target, "{\"data\":\"2026-12-18\",\"valor\":1}", 404, "habit_not_found",
               NULL);
    snprintf(target, sizeof target, "/api/entries/%s", e2);
    EXPECT_ERR(&e, bia, "PUT", target, "{\"data\":\"2026-12-18\",\"valor\":1}", 404, "entry_not_found",
               NULL);
    EXPECT_ERR(&e, bia, "DELETE", target, NULL, 404, "entry_not_found", NULL);
    snprintf(target, sizeof target, "/api/entries/%s", e1); /* excluído de ana: também 404 */
    EXPECT_ERR(&e, bia, "DELETE", target, NULL, 404, "entry_not_found", NULL);
    char *depois = files_of(&e, e.ana);
    CHECK_STR_EQ(depois, antes);
    free(antes);
    free(depois);
    CHECK(hf_read(&e, e.bia, "registros.log", NULL) == NULL);
    hf_close(&e);
}

SUITE(habits_api_locked) {
    hf_env e;
    CHECK_INT_EQ(serve(&e), 0);
    const char *ana = e.ana_cookie;
    char h[17], ent[17], target[96];
    CHECK_INT_EQ(post_habit(&e, ana, "{\"nome\":\"Q\",\"direcao\":\"perder\",\"tipo_medida\":\"quantidade\","
                                     "\"parametros\":{\"unidade\":\"ml\"}}",
                            h),
                 201);
    CHECK_INT_EQ(post_entry(&e, ana, h, "{\"data\":\"2026-12-20\",\"valor\":2}", ent), 201);
    snprintf(target, sizeof target, "/api/habits/%s", h);
    char *antes = files_of(&e, e.ana);
    EXPECT_ERR(&e, ana, "PUT", target,
               "{\"nome\":\"Q\",\"direcao\":\"perder\",\"tipo_medida\":\"quantidade\",\"arquivado\":false,"
               "\"parametros\":{\"unidade\":\"l\"}}",
               409, "habit_locked", "parametros.unidade");
    EXPECT_ERR(&e, ana, "PUT", target,
               "{\"nome\":\"Q\",\"direcao\":\"criar\",\"tipo_medida\":\"quantidade\",\"arquivado\":false" FREQ
               ",\"parametros\":{\"unidade\":\"ml\"}}",
               409, "habit_locked", "direcao");
    EXPECT_ERR(&e, ana, "PUT", target,
               "{\"nome\":\"Q\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\",\"arquivado\":false}", 409,
               "habit_locked", "tipo_medida");
    char *depois = files_of(&e, e.ana);
    CHECK_STR_EQ(depois, antes);
    free(antes);
    free(depois);
    EXPECT_STATUS(&e, ana, "PUT", target, JSON,
                  "{\"nome\":\"Copos\",\"direcao\":\"perder\",\"tipo_medida\":\"quantidade\",\"arquivado\":false,"
                  "\"parametros\":{\"unidade\":\"ml\"}}",
                  200);
    hf_close(&e);
}

SUITE(habits_api_today) {
    hf_env e;
    CHECK_INT_EQ(serve(&e), 0);
    const char *ana = e.ana_cookie;
    char h[17];
    CHECK_INT_EQ(post_habit(&e, ana, "{\"nome\":\"L\",\"direcao\":\"criar\",\"tipo_medida\":\"duracao\","
                                     "\"frequencia\":{\"tipo\":\"livre\"}}",
                            h),
                 201);
    char *b = NULL;
    CHECK_INT_EQ(call(&e, ana, "GET", "/api/today?date=2026-12-17", NULL, NULL, &b), 200);
    CHECK(b != NULL && strncmp(b, "{\"v\":1,\"data\":\"2026-12-17\",\"esperados\":[],\"livres\":[{", 52) == 0);
    CHECK(b != NULL && strstr(b, h) != NULL);
    free(b);
    EXPECT_ERR(&e, ana, "GET", "/api/today", NULL, 400, "invalid_range", "date");
    EXPECT_ERR(&e, ana, "GET", "/api/today?data=2026-12-17", NULL, 400, "invalid_range", "date");
    EXPECT_ERR(&e, ana, "GET", "/api/today?date=2026-12-32", NULL, 400, "invalid_date", "date");
    EXPECT_ERR(&e, ana, "GET", "/api/today?date=17/12/2026", NULL, 400, "invalid_date", "date");
    EXPECT_ERR(&e, ana, "GET", "/api/today?date=2026-12-17&date=2026-12-18", NULL, 400, "invalid_query",
               "date");
    EXPECT_ERR(&e, ana, "GET", "/api/today?date=%41", NULL, 400, "invalid_date", "date");
    EXPECT_ERR(&e, ana, "GET", "/api/today?date=%4", NULL, 400, "invalid_query", "date");
    EXPECT_ERR(&e, NULL, "GET", "/api/today?date=2026-12-17", NULL, 401, "unauthenticated", NULL);
    EXPECT_STATUS(&e, e.bia_cookie, "GET", "/api/today?date=2026-12-17", NULL, NULL, 200);
    hf_close(&e);
}

SUITE(habits_api_calendar) {
    hf_env e;
    CHECK_INT_EQ(serve(&e), 0);
    const char *ana = e.ana_cookie;
    char h[17], t[160], want[512];
    CHECK_INT_EQ(post_habit(&e, ana, "{\"nome\":\"C\",\"direcao\":\"perder\",\"tipo_medida\":\"duracao\"}", h), 201);
    char ent[17];
    CHECK_INT_EQ(post_entry(&e, ana, h, "{\"data\":\"2026-12-15\",\"valor\":20}", ent), 201);
    CHECK_INT_EQ(post_entry(&e, ana, h, "{\"data\":\"2026-12-15\",\"valor\":25}", ent), 201);
    snprintf(t, sizeof t, "/api/habits/%s/calendar?from=2026-12-01&to=2026-12-31&ref=2026-12-20", h);
    snprintf(want, sizeof want,
             "{\"v\":1,\"habito_id\":\"%s\",\"from\":\"2026-12-01\",\"to\":\"2026-12-31\","
             "\"dias\":[{\"data\":\"2026-12-15\",\"valor\":45,\"registros\":2}],"
             "\"dias_desde_ultima_ocorrencia\":5}",
             h);
    EXPECT(&e, ana, "GET", t, NULL, NULL, 200, want);
    snprintf(t, sizeof t, "/api/habits/%s/calendar?from=2026-12-01&to=2026-12-31", h);
    snprintf(want, sizeof want,
             "{\"v\":1,\"habito_id\":\"%s\",\"from\":\"2026-12-01\",\"to\":\"2026-12-31\","
             "\"dias\":[{\"data\":\"2026-12-15\",\"valor\":45,\"registros\":2}],"
             "\"dias_desde_ultima_ocorrencia\":16}",
             h);
    EXPECT(&e, ana, "GET", t, NULL, NULL, 200, want); /* ref = to */
    static const struct {
        const char *q, *code, *campo;
    } erros[] = {
        {"to=2026-12-31", "invalid_range", "from"},
        {"from=2026-12-01", "invalid_range", "to"},
        {"from=2026-12-31&to=2026-12-01", "invalid_range", NULL},
        {"from=2026-01-01&to=2027-01-02", "invalid_range", NULL}, /* 367 dias */
        {"from=2026-12-01&to=2026-12-31&ref=hoje", "invalid_date", "ref"},
        {"from=2026-12-01&to=2026-12-31&ref=2026-12-01&ref=2026-12-02", "invalid_query", "ref"},
        {"from=2026-12-1&to=2026-12-31", "invalid_date", "from"},
        {"from=2026-12-01&to=2026-12-31&to=2026-12-30", "invalid_query", "to"},
    };
    for (size_t i = 0; i < sizeof erros / sizeof erros[0]; i++) {
        snprintf(t, sizeof t, "/api/habits/%s/calendar?%s", h, erros[i].q);
        EXPECT_ERR(&e, ana, "GET", t, NULL, 400, erros[i].code, erros[i].campo);
    }
    snprintf(t, sizeof t, "/api/habits/%s/calendar?from=2026-01-01&to=2026-12-31", h); /* 365 */
    EXPECT_STATUS(&e, ana, "GET", t, NULL, NULL, 200);
    snprintf(t, sizeof t, "/api/habits/%s/calendar?from=2024-01-01&to=2024-12-31", h); /* 366 */
    EXPECT_STATUS(&e, ana, "GET", t, NULL, NULL, 200);
    snprintf(t, sizeof t, "/api/habits/%s/archive", h);
    EXPECT_STATUS(&e, ana, "POST", t, JSON, NULL, 200);
    snprintf(t, sizeof t, "/api/habits/%s/calendar?from=2026-12-01&to=2026-12-31", h);
    EXPECT_STATUS(&e, ana, "GET", t, NULL, NULL, 200);
    EXPECT_ERR(&e, ana, "GET", "/api/habits/0123456789abcdef/calendar?from=2026-12-01&to=2026-12-31", NULL, 404,
               "habit_not_found", NULL);
    EXPECT_ERR(&e, ana, "GET", "/api/habits/nao/calendar?from=x", NULL, 404, "habit_not_found", NULL);
    hf_close(&e);
}

SUITE(habits_api_series) {
    hf_env e;
    CHECK_INT_EQ(serve(&e), 0);
    const char *ana = e.ana_cookie;
    char st[17], d[17], ent[17], t[256], want[512];
    CHECK_INT_EQ(post_habit(&e, ana, "{\"nome\":\"Treino\",\"direcao\":\"criar\",\"tipo_medida\":\"estruturado\","
                                     "\"parametros\":{\"campos\":[{\"nome\":\"carga\",\"tipo\":\"numero\"},"
                                     "{\"nome\":\"obs\",\"tipo\":\"texto\"}]}" FREQ "}",
                            st),
                 201);
    CHECK_INT_EQ(post_habit(&e, ana, "{\"nome\":\"D\",\"direcao\":\"criar\",\"tipo_medida\":\"duracao\"" FREQ "}", d),
                 201);
    CHECK_INT_EQ(post_entry(&e, ana, st,
                            "{\"data\":\"2026-12-15\",\"valor\":{\"itens\":[{\"nome\":\"Supino Reto\","
                            "\"valores\":{\"carga\":40}},{\"nome\":\"Agachamento\",\"valores\":{\"carga\":90}},"
                            "{\"nome\":\"Supino Reto\",\"valores\":{\"carga\":50}}]}}",
                            ent),
                 201);
    CHECK_INT_EQ(post_entry(&e, ana, st,
                            "{\"data\":\"2026-12-16\",\"valor\":{\"itens\":[{\"nome\":\"Supino Reto\","
                            "\"valores\":{\"carga\":45}}]}}",
                            ent),
                 201);
    /* item com espaço e acento codificados (%20, + e %C3%A7). */
    snprintf(t, sizeof t, "/api/habits/%s/series?bucket=week&from=2026-12-14&to=2026-12-20&field=carga&op=max&item=Supino%%20Reto",
             st);
    snprintf(want, sizeof want,
             "{\"v\":1,\"habito_id\":\"%s\",\"bucket\":\"week\",\"from\":\"2026-12-14\",\"to\":\"2026-12-20\","
             "\"pontos\":[{\"periodo\":\"2026-W51\",\"inicio\":\"2026-12-14\",\"valor\":50,\"registros\":2}]}",
             st);
    EXPECT(&e, ana, "GET", t, NULL, NULL, 200, want);
    snprintf(t, sizeof t, "/api/habits/%s/series?bucket=week&from=2026-12-14&to=2026-12-20&field=carga&item=Supino+Reto",
             st);
    char *b = NULL;
    CHECK_INT_EQ(call(&e, ana, "GET", t, NULL, NULL, &b), 200);
    CHECK(b != NULL && strstr(b, "\"valor\":135,\"registros\":2") != NULL);
    free(b);
    snprintf(t, sizeof t, "/api/habits/%s/series?bucket=month&from=2026-12-14&to=2026-12-20&field=carga&op=sum", st);
    b = NULL;
    CHECK_INT_EQ(call(&e, ana, "GET", t, NULL, NULL, &b), 200);
    CHECK(b != NULL && strstr(b, "\"periodo\":\"2026-12\",\"inicio\":\"2026-12-01\",\"valor\":225,\"registros\":2") != NULL);
    free(b);
    snprintf(t, sizeof t, "/api/habits/%s/series?bucket=week&from=2026-12-14&to=2026-12-20&field=carga&item=Agachamento%%C3%%A7",
             st);
    b = NULL;
    CHECK_INT_EQ(call(&e, ana, "GET", t, NULL, NULL, &b), 200);
    CHECK(b != NULL && strstr(b, "\"valor\":0,\"registros\":0") != NULL);
    free(b);

    static const struct {
        int which; /* 0 = estruturado, 1 = duracao */
        const char *q, *code, *campo;
    } erros[] = {
        {0, "from=2026-12-14&to=2026-12-20", "invalid_query", "bucket"},
        {0, "bucket=day&from=2026-12-14&to=2026-12-20", "invalid_query", "bucket"},
        {0, "bucket=week&bucket=week&from=2026-12-14&to=2026-12-20", "invalid_query", "bucket"},
        {0, "bucket=week&from=2026-12-14&to=2026-12-20&field=carga&op=avg", "invalid_query", "op"},
        {0, "bucket=week&from=2026-12-14&to=2026-12-20&op=max", "invalid_query", "op"},
        {0, "bucket=week&from=2026-12-14&to=2026-12-20&item=Supino", "invalid_query", "item"},
        {0, "bucket=week&from=2026-12-14&to=2026-12-20&field=carga&field=carga", "invalid_query", "field"},
        {1, "bucket=week&from=2026-12-14&to=2026-12-20&field=carga", "invalid_query", NULL},
        {0, "bucket=week&from=2026-12-14&to=2026-12-20&field=obs", "invalid_field", NULL},
        {0, "bucket=week&from=2026-12-14&to=2026-12-20&field=peso", "invalid_field", NULL},
        {0, "bucket=week&to=2026-12-20", "invalid_range", "from"},
        {0, "bucket=week&from=2026-12-21&to=2026-12-20", "invalid_range", NULL},
        {0, "bucket=week&from=2017-01-01&to=2027-01-09", "invalid_range", NULL},
        {0, "bucket=week&from=2026-12-14&to=2026-12-99", "invalid_date", "to"},
    };
    for (size_t i = 0; i < sizeof erros / sizeof erros[0]; i++) {
        snprintf(t, sizeof t, "/api/habits/%s/series?%s", erros[i].which ? d : st, erros[i].q);
        EXPECT_ERR(&e, ana, "GET", t, NULL, 400, erros[i].code, erros[i].campo);
    }
    snprintf(t, sizeof t, "/api/habits/%s/series?bucket=month&from=2017-01-01&to=2027-01-08", d); /* 3660 */
    EXPECT_STATUS(&e, ana, "GET", t, NULL, NULL, 200);
    EXPECT_ERR(&e, ana, "GET", "/api/habits/0123456789abcdef/series?bucket=week&from=2026-12-14&to=2026-12-20", NULL,
               404, "habit_not_found", NULL);
    hf_close(&e);
}

SUITE(habits_api_isolation) {
    hf_env e;
    CHECK_INT_EQ(serve(&e), 0);
    const char *ana = e.ana_cookie, *bia = e.bia_cookie;
    char h[17], ent[17], t[256], body[512];
    CHECK_INT_EQ(post_habit(&e, ana, "{\"nome\":\"Segredo\",\"direcao\":\"perder\",\"tipo_medida\":\"duracao\"}", h),
                 201);
    CHECK_INT_EQ(post_entry(&e, ana, h, "{\"data\":\"2026-12-20\",\"valor\":7,\"nota\":\"privado\"}", ent), 201);
    char *antes = files_of(&e, e.ana);
    int variantes = 0;

    /* IDs de ana nas leituras agregadas. */
    snprintf(t, sizeof t, "/api/habits/%s/calendar?from=2026-12-01&to=2026-12-31", h);
    EXPECT_ERR(&e, bia, "GET", t, NULL, 404, "habit_not_found", NULL);
    variantes++;
    snprintf(t, sizeof t, "/api/habits/%s/series?bucket=week&from=2026-12-01&to=2026-12-31", h);
    EXPECT_ERR(&e, bia, "GET", t, NULL, 404, "habit_not_found", NULL);
    variantes++;
    snprintf(t, sizeof t, "/api/habits/%s/entries?from=2026-12-01", h);
    EXPECT_ERR(&e, bia, "GET", t, NULL, 404, "habit_not_found", NULL);
    variantes++;
    /* Hoje de bia não mostra nada de ana. */
    char *b = NULL;
    CHECK_INT_EQ(call(&e, bia, "GET", "/api/today?date=2026-12-20", NULL, NULL, &b), 200);
    CHECK_STR_EQ(b, "{\"v\":1,\"data\":\"2026-12-20\",\"esperados\":[],\"livres\":[],\"perder\":[],\"tarefas\":[]}");
    free(b);
    variantes++;

    /* user_id no corpo, na query e em cabeçalho são ignorados. */
    snprintf(body, sizeof body,
             "{\"user_id\":\"%s\",\"usuario\":\"%s\",\"nome\":\"X\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\"}",
             e.ana, e.ana);
    char hb[17];
    CHECK_INT_EQ(post_habit(&e, bia, body, hb), 201);
    variantes++;
    snprintf(t, sizeof t, "/api/habits?user_id=%s&uid=%s", e.ana, e.ana);
    b = NULL;
    CHECK_INT_EQ(call(&e, bia, "GET", t, NULL, NULL, &b), 200);
    CHECK(b != NULL && strstr(b, h) == NULL && strstr(b, "Segredo") == NULL && strstr(b, hb) != NULL);
    free(b);
    variantes++;
    snprintf(t, sizeof t, "/api/today?date=2026-12-20&user_id=%s", e.ana);
    b = NULL;
    CHECK_INT_EQ(call(&e, bia, "GET", t, NULL, NULL, &b), 200);
    CHECK(b != NULL && strstr(b, h) == NULL);
    free(b);
    variantes++;
    {
        char req[512];
        snprintf(req, sizeof req,
                 "GET /api/habits/%s HTTP/1.1\r\nHost: h\r\nX-User-Id: %s\r\nUser-Id: %s\r\nCookie: %s\r\n\r\n", h,
                 e.ana, e.ana, bia);
        net_response *r = net_request_str(e.port, req);
        CHECK(r != NULL && r->status == 404);
        net_response_free(r);
        variantes++;
    }
    snprintf(body, sizeof body, "{\"habito_id\":\"%s\",\"user_id\":\"%s\",\"data\":\"2026-12-20\",\"valor\":1}", h,
             e.ana);
    snprintf(t, sizeof t, "/api/entries/%s", ent);
    EXPECT_ERR(&e, bia, "PUT", t, body, 404, "entry_not_found", NULL);
    variantes++;
    /* bia tenta lançar no hábito de ana pelo próprio hábito, citando o de ana no corpo. */
    snprintf(t, sizeof t, "/api/habits/%s/entries", hb);
    snprintf(body, sizeof body, "{\"habito_id\":\"%s\",\"data\":\"2026-12-20\",\"valor\":true}", h);
    EXPECT_STATUS(&e, bia, "POST", t, JSON, body, 201);
    variantes++;
    /* Dois cookies (de bia e de ana) → sessão ambígua → 401. */
    {
        char req[512];
        snprintf(req, sizeof req, "GET /api/habits HTTP/1.1\r\nHost: h\r\nCookie: %s; %s\r\n\r\n", bia, ana);
        net_response *r = net_request_str(e.port, req);
        CHECK(r != NULL && r->status == 401);
        net_response_free(r);
        variantes++;
    }
    CHECK(variantes >= 10);

    char *depois = files_of(&e, e.ana);
    CHECK_STR_EQ(depois, antes);
    free(antes);
    free(depois);
    /* O registro de bia ficou no log de bia, com o hábito de bia. */
    char *lb = hf_read(&e, e.bia, "registros.log", NULL);
    CHECK(lb != NULL && strstr(lb, hb) != NULL && strstr(lb, h) == NULL);
    free(lb);
    hf_close(&e);
}
