/*
 * test_projects_api.c — rotas de projetos e tarefas contra o servidor real (porta efêmera, pasta de
 * dados em tmp/, contas ana e bia): projetos (projects_api), tarefas
 * (tasks_api), Hoje (today_api), histórico (history_api), detalhe com hábitos
 * (project_detail_api) e isolamento entre usuários (projects_api_isolation).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "harness.h"
#include "projects_fixture.h"

#define JSON "application/json"

/* Requisição; devolve o status e, se body_out != NULL, o corpo (free). */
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
#define EXPECT(ck, method, target, body, status, want_body)                               \
    do {                                                                                  \
        char *b_ = NULL;                                                                  \
        CHECK_INT_EQ(call(&e, ck, method, target, JSON, body, &b_), status);              \
        CHECK_STR_EQ(b_, want_body);                                                      \
        free(b_);                                                                         \
    } while (0)

/* Status e erro (campo NULL = sem detalhe). */
static void expect_error(hf_env *e, const char *ck, const char *method, const char *target,
                         const char *body, int status, const char *code, const char *campo,
                         int line) {
    char *b = NULL, want[256];
    int st = call(e, ck, method, target, JSON, body, &b);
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
#define EXPECT_ERR(ck, method, target, body, status, code, campo)                         \
    expect_error(&e, ck, method, target, body, status, code, campo, __LINE__)

/* Cria via HTTP e copia o id de <key>. */
static int post(hf_env *e, const char *ck, const char *target, const char *key, const char *body,
                char id[17]) {
    char *b = NULL;
    int st = call(e, ck, "POST", target, JSON, body, &b);
    json_value *v = b ? json_parse(b, strlen(b), NULL, NULL) : NULL;
    const char *s = json_string(json_object_get(json_object_get(v, key), "id"), NULL);
    snprintf(id, 17, "%s", s ? s : "");
    json_free(v);
    free(b);
    return st;
}

/* 405 com exatamente estes métodos em Allow. */
static void expect_405(hf_env *e, const char *method, const char *target, const char *allow) {
    net_response *r = hf_req(e->port, method, target, JSON, "{}", e->ana_cookie);
    CHECK_INT_EQ(r ? r->status : 0, 405);
    CHECK_STR_EQ(r ? net_header(r, "Allow") : NULL, allow);
    net_response_free(r);
}

static int serve(hf_env *e) {
    if (hf_open(e) != 0) return -1;
    return hf_serve(e);
}

#define CURSO                                                                             \
    "{\"nome\":\"Curso de C\",\"escopo\":\"12 capítulos\",\"inicio\":\"2026-12-01\","     \
    "\"prazo\":\"2026-12-31\"}"

SUITE(projects_api) {
    hf_env e;
    CHECK_INT_EQ(serve(&e), 0);
    const char *ana = e.ana_cookie;
    char p[17], t[160], want[512];

    EXPECT(ana, "GET", "/api/projects", NULL, 200, "{\"v\":1,\"projetos\":[]}");
    CHECK_INT_EQ(post(&e, ana, "/api/projects", "projeto", CURSO, p), 201);
    CHECK(storage_valid_id(p));
#define CURSO_JSON                                                                        \
    "{\"id\":\"%s\",\"nome\":\"Curso de C\",\"escopo\":\"12 capítulos\","                 \
    "\"inicio\":\"2026-12-01\",\"prazo\":\"2026-12-31\",\"status\":\"%s\",\"concluido_em\":%s}"
    snprintf(want, sizeof want, "{\"v\":1,\"projetos\":[" CURSO_JSON "]}", p, "ativo", "null");
    EXPECT(ana, "GET", "/api/projects", NULL, 200, want);
    snprintf(t, sizeof t, "/api/projects/%s", p);
    char *b = NULL;
    CHECK_INT_EQ(call(&e, ana, "GET", t, NULL, NULL, &b), 200);
    snprintf(want, sizeof want, "{\"v\":1,\"projeto\":" CURSO_JSON, p, "ativo", "null");
    CHECK(b != NULL && strncmp(b, want, strlen(want)) == 0);
    free(b);
    snprintf(want, sizeof want, "{\"v\":1,\"projeto\":" CURSO_JSON "}", p, "concluido",
             "\"2026-12-20T12:00:00.000Z\"");
    EXPECT(ana, "PUT", t,
           "{\"nome\":\"Curso de C\",\"escopo\":\"12 capítulos\",\"inicio\":\"2026-12-01\","
           "\"prazo\":\"2026-12-31\",\"status\":\"concluido\"}",
           200, want);

    /* 400 */
    EXPECT_ERR(ana, "POST", "/api/projects", "{", 400, "invalid_body", NULL);
    EXPECT_ERR(ana, "POST", "/api/projects", "[]", 400, "invalid_body", NULL);
    EXPECT_ERR(ana, "POST", "/api/projects", "{}", 400, "invalid_body", "nome");
    EXPECT_ERR(ana, "PUT", t, CURSO, 400, "invalid_body", "status");
    EXPECT_ERR(ana, "POST", "/api/projects",
               "{\"nome\":\"a\",\"escopo\":\"b\",\"inicio\":\"2026-12-02\",\"prazo\":\"2026-12-01\"}", 400,
               "invalid_deadline", "prazo");
    /* 404: malformado (sem ler o corpo) e inexistente. */
    EXPECT_ERR(ana, "GET", "/api/projects/0123456789abcdef", NULL, 404, "project_not_found", NULL);
    EXPECT_ERR(ana, "GET", "/api/projects/0123456789ABCDEF", NULL, 404, "project_not_found", NULL);
    EXPECT_ERR(ana, "GET", "/api/projects/x", NULL, 404, "project_not_found", NULL);
    EXPECT_ERR(ana, "PUT", "/api/projects/x", "{", 404, "project_not_found", NULL);
    EXPECT_ERR(ana, "PUT", "/api/projects/0123456789abcdef",
               "{\"nome\":\"a\",\"escopo\":\"b\",\"inicio\":\"2026-12-01\",\"prazo\":\"2026-12-01\","
               "\"status\":\"ativo\"}",
               404, "project_not_found", NULL);
    /* US1.7: nunca apagados. */
    expect_405(&e, "DELETE", t, "GET, PUT");
    expect_405(&e, "DELETE", "/api/projects", "GET, POST");
    /* 415 antes de 401; 401 em todas. */
    CHECK_INT_EQ(call(&e, NULL, "POST", "/api/projects", "text/plain", CURSO, NULL), 415);
    CHECK_INT_EQ(call(&e, ana, "PUT", t, NULL, CURSO, NULL), 415);
    EXPECT_ERR(NULL, "GET", "/api/projects", NULL, 401, "unauthenticated", NULL);
    EXPECT_ERR(NULL, "POST", "/api/projects", CURSO, 401, "unauthenticated", NULL);
    EXPECT_ERR(NULL, "GET", t, NULL, 401, "unauthenticated", NULL);
    EXPECT_ERR(NULL, "PUT", t, CURSO, 401, "unauthenticated", NULL);
    /* 500 com o arquivo danificado. */
    CHECK_INT_EQ(hf_write(&e, e.bia, "projetos.json", "{\"v\":2}", 7), 0);
    EXPECT_ERR(e.bia_cookie, "GET", "/api/projects", NULL, 500, "projects_unreadable", NULL);
    hf_close(&e);

    /* Sem cfg.projects as rotas da feature e /api/today não existem; as de hábitos sim. */
    CHECK_INT_EQ(hf_open(&e), 0);
    projects *pj = e.p;
    e.p = NULL;
    CHECK_INT_EQ(hf_serve(&e), 0);
    static const char *const rotas[] = {
        "/api/projects", "/api/projects/0123456789abcdef",
        "/api/projects/0123456789abcdef/history?date=2026-12-20", "/api/tasks",
        "/api/tasks/0123456789abcdef", "/api/today?date=2026-12-20"};
    for (size_t i = 0; i < sizeof rotas / sizeof rotas[0]; i++)
        EXPECT_ERR(e.ana_cookie, "GET", rotas[i], NULL, 404, "not_found", NULL);
    CHECK_INT_EQ(call(&e, e.ana_cookie, "GET", "/api/habits", NULL, NULL, NULL), 200);
    e.p = pj;
    hf_close(&e);
}

SUITE(tasks_api) {
    hf_env e;
    CHECK_INT_EQ(serve(&e), 0);
    const char *ana = e.ana_cookie;
    char p[17], tk[17], tk2[17], t[200], body[512], want[1024];

    EXPECT(ana, "GET", "/api/tasks", NULL, 200, "{\"v\":1,\"tarefas\":[]}");
    CHECK_INT_EQ(post(&e, ana, "/api/projects", "projeto", CURSO, p), 201);
    snprintf(body, sizeof body,
             "{\"titulo\":\"Ler o capítulo 3\",\"projeto_id\":\"%s\",\"data_prevista\":\"2026-12-22\","
             "\"data_evento\":\"2026-12-20\"}", p);
    CHECK_INT_EQ(post(&e, ana, "/api/tasks", "tarefa", body, tk), 201);
    CHECK_INT_EQ(post(&e, ana, "/api/tasks", "tarefa", "{\"titulo\":\"b\",\"data_evento\":\"2026-12-20\"}", tk2), 201);
#define LER                                                                               \
    "{\"id\":\"%s\",\"titulo\":\"Ler o capítulo 3\",\"projeto_id\":\"%s\",\"status\":\"%s\"," \
    "\"criada_em\":\"2026-12-20T12:00:00.000Z\",\"data_evento\":\"2026-12-20\","          \
    "\"concluida_em\":%s,\"descartada_em\":null,\"data_prevista\":\"2026-12-22\"}"
    snprintf(t, sizeof t, "/api/tasks?project_id=%s&status=aberta", p);
    snprintf(want, sizeof want, "{\"v\":1,\"tarefas\":[" LER "]}", tk, p, "aberta", "null");
    EXPECT(ana, "GET", t, NULL, 200, want);

    snprintf(t, sizeof t, "/api/tasks/%s", tk);
    snprintf(body, sizeof body,
             "{\"titulo\":\"Ler o capítulo 3\",\"projeto_id\":\"%s\",\"data_prevista\":\"2026-12-22\","
             "\"status\":\"concluida\",\"data_evento\":\"2026-12-20\"}", p);
    snprintf(want, sizeof want, "{\"v\":1,\"tarefa\":" LER "}", tk, p, "concluida",
             "\"2026-12-20T12:00:00.000Z\"");
    EXPECT(ana, "PUT", t, body, 200, want);
    EXPECT(ana, "PUT", t, body, 200, want);
    CHECK_INT_EQ(pf_log_lines(&e, e.ana), 3);

    /* Filtros pela query. */
    char *b = NULL;
    CHECK_INT_EQ(call(&e, ana, "GET", "/api/tasks?unassigned=1", NULL, NULL, &b), 200);
    CHECK(b != NULL && strstr(b, tk2) != NULL && strstr(b, tk) == NULL);
    free(b);
    CHECK_INT_EQ(call(&e, ana, "GET", "/api/tasks?status=concluida", NULL, NULL, &b), 200);
    CHECK(b != NULL && strstr(b, tk) != NULL && strstr(b, tk2) == NULL);
    free(b);
    EXPECT(ana, "GET", "/api/tasks?unassigned=1&status=descartada", NULL, 200, "{\"v\":1,\"tarefas\":[]}");
    static const struct {
        const char *q, *campo;
    } ruins[] = {
        {"unassigned=0", "unassigned"},
        {"unassigned=", "unassigned"},
        {"unassigned=11111111111", "unassigned"},
        {"unassigned=1&unassigned=1", "unassigned"},
        {"status=feita", "status"},
        {"status=", "status"},
        {"status=aberta&status=aberta", "status"},
        {"project_id=x", "project_id"},
        {"project_id=", "project_id"},
        {"project_id=0123456789ABCDEF", "project_id"},
        {"project_id=0123456789abcdef&unassigned=1", "unassigned"},
        {"project_id=0123456789abcdef&status=x", "status"},
        {"project_id=0123456789abcdef&project_id=0123456789abcdef", "project_id"},
        {"project_id=%4", "project_id"},
    };
    for (size_t i = 0; i < sizeof ruins / sizeof ruins[0]; i++) {
        snprintf(t, sizeof t, "/api/tasks?%s", ruins[i].q);
        EXPECT_ERR(ana, "GET", t, NULL, 400, "invalid_query", ruins[i].campo);
    }
    EXPECT_ERR(ana, "GET", "/api/tasks?project_id=0123456789abcdef", NULL, 404, "project_not_found", NULL);

    /* Erros de corpo e 404. */
    snprintf(t, sizeof t, "/api/tasks/%s", tk);
    EXPECT_ERR(ana, "POST", "/api/tasks", "{", 400, "invalid_body", NULL);
    EXPECT_ERR(ana, "POST", "/api/tasks", "{\"titulo\":\"\",\"data_evento\":\"2026-12-20\"}", 400,
               "invalid_title", "titulo");
    EXPECT_ERR(ana, "PUT", t, "{\"titulo\":\"a\"}", 400, "invalid_body", "projeto_id");
#define PUT_OK "{\"titulo\":\"a\",\"projeto_id\":null,\"data_prevista\":null,\"status\":\"aberta\",\"data_evento\":\"2026-12-20\"}"
    EXPECT_ERR(ana, "PUT", "/api/tasks/0123456789abcdef", PUT_OK, 404, "task_not_found", NULL);
    EXPECT_ERR(ana, "PUT", "/api/tasks/x", "{", 404, "task_not_found", NULL);
    /* US2.9: nunca apagadas; sem leitura individual. */
    expect_405(&e, "DELETE", t, "PUT");
    expect_405(&e, "GET", t, "PUT");
    expect_405(&e, "DELETE", "/api/tasks", "GET, POST");
    CHECK_INT_EQ(call(&e, ana, "POST", "/api/tasks", "text/plain", PUT_OK, NULL), 415);
    CHECK_INT_EQ(call(&e, ana, "PUT", t, NULL, PUT_OK, NULL), 415);
    EXPECT_ERR(NULL, "GET", "/api/tasks", NULL, 401, "unauthenticated", NULL);
    EXPECT_ERR(NULL, "GET", "/api/tasks?status=x", NULL, 401, "unauthenticated", NULL);
    EXPECT_ERR(NULL, "POST", "/api/tasks", PUT_OK, 401, "unauthenticated", NULL);
    EXPECT_ERR(NULL, "PUT", t, PUT_OK, 401, "unauthenticated", NULL);
    hf_close(&e);
}

SUITE(today_api) {
    hf_env e;
    CHECK_INT_EQ(serve(&e), 0);
    const char *ana = e.ana_cookie;
    char p[17], tk[17], id[17], body[512], want[1024];
    CHECK_INT_EQ(post(&e, ana, "/api/projects", "projeto", CURSO, p), 201);
    CHECK_INT_EQ(post(&e, ana, "/api/habits", "habito",
                      "{\"nome\":\"H\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\",\"frequencia\":{\"tipo\":\"diaria\"}}", id),
                 201);
    CHECK_INT_EQ(post(&e, ana, "/api/habits", "habito",
                      "{\"nome\":\"L\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\"}", id), 201);
    snprintf(body, sizeof body,
             "{\"titulo\":\"Ler\",\"projeto_id\":\"%s\",\"data_prevista\":\"2026-12-19\",\"data_evento\":\"2026-12-18\"}", p);
    CHECK_INT_EQ(post(&e, ana, "/api/tasks", "tarefa", body, tk), 201);

    /* US3.4: os grupos de hábitos são exatamente os de habits_today, e as tarefas vêm depois. */
    json_value *hab = NULL;
    CHECK_INT_EQ(habits_today(e.h, e.ana, hf_day("2026-12-22"), &hab), HABITS_OK);
    char *ht = hf_text(hab), *b = NULL;
    json_free(hab);
    CHECK_INT_EQ(call(&e, ana, "GET", "/api/today?date=2026-12-22", NULL, NULL, &b), 200);
    size_t hl = ht ? strlen(ht) - 1 : 0; /* sem o '}' final */
    CHECK(b != NULL && ht != NULL && strncmp(b, ht, hl) == 0);
    /* FR-025: só estas chaves. */
    snprintf(want, sizeof want,
             ",\"tarefas\":[{\"tarefa\":{\"id\":\"%s\",\"titulo\":\"Ler\",\"projeto_id\":\"%s\","
             "\"status\":\"aberta\",\"criada_em\":\"2026-12-20T12:00:00.000Z\","
             "\"data_evento\":\"2026-12-18\",\"concluida_em\":null,\"descartada_em\":null,"
             "\"data_prevista\":\"2026-12-19\"},\"projeto_nome\":\"Curso de C\",\"dias_atraso\":3}]}",
             tk, p);
    CHECK_STR_EQ(b != NULL && strlen(b) > hl ? b + hl : NULL, want);
    free(b);
    free(ht);

    EXPECT_ERR(ana, "GET", "/api/today", NULL, 400, "invalid_range", "date");
    EXPECT_ERR(ana, "GET", "/api/today?date=2026-2-1", NULL, 400, "invalid_date", "date");
    EXPECT_ERR(NULL, "GET", "/api/today?date=2026-12-22", NULL, 401, "unauthenticated", NULL);
    /* Log de tarefas danificado: erro, sem resposta parcial. */
    CHECK_INT_EQ(hf_write(&e, e.bia, "tarefas.log", "{\"v\":2}\n", 8), 0);
    EXPECT_ERR(e.bia_cookie, "GET", "/api/today?date=2026-12-22", NULL, 500, "tasks_unreadable", NULL);
    EXPECT(e.bia_cookie, "GET", "/api/projects", NULL, 200, "{\"v\":1,\"projetos\":[]}");
    hf_close(&e);
}

SUITE(history_api) {
    hf_env e;
    CHECK_INT_EQ(serve(&e), 0);
    const char *ana = e.ana_cookie;
    char p[17], tk[17], t[200], body[512], want[1024];
    CHECK_INT_EQ(post(&e, ana, "/api/projects", "projeto", CURSO, p), 201);
    snprintf(body, sizeof body, "{\"titulo\":\"a\",\"projeto_id\":\"%s\",\"data_evento\":\"2026-12-02\"}", p);
    CHECK_INT_EQ(post(&e, ana, "/api/tasks", "tarefa", body, tk), 201);
    snprintf(t, sizeof t, "/api/projects/%s/history?date=2026-12-11", p);
    snprintf(want, sizeof want,
             "{\"v\":1,\"projeto_id\":\"%s\",\"data\":\"2026-12-11\",\"inicio\":\"2026-12-01\","
             "\"prazo\":\"2026-12-31\",\"dias_desde_inicio\":10,\"dias_ate_prazo\":20,"
             "\"concluidas\":0,\"total\":1,\"serie\":[{\"data\":\"2026-12-02\",\"concluidas\":0,\"total\":1}]}", p);
    EXPECT(ana, "GET", t, NULL, 200, want);
    EXPECT_ERR(NULL, "GET", t, NULL, 401, "unauthenticated", NULL);
    expect_405(&e, "POST", t, "GET");
    snprintf(t, sizeof t, "/api/projects/%s/history", p);
    EXPECT_ERR(ana, "GET", t, NULL, 400, "invalid_range", "date");
    snprintf(t, sizeof t, "/api/projects/%s/history?date=2026-02-30", p);
    EXPECT_ERR(ana, "GET", t, NULL, 400, "invalid_date", "date");
    snprintf(t, sizeof t, "/api/projects/%s/history?date=2026-12-11&date=2026-12-11", p);
    EXPECT_ERR(ana, "GET", t, NULL, 400, "invalid_query", "date");
    EXPECT_ERR(ana, "GET", "/api/projects/0123456789abcdef/history?date=2026-12-11", NULL, 404, "project_not_found", NULL);
    EXPECT_ERR(ana, "GET", "/api/projects/x/history", NULL, 404, "project_not_found", NULL);
    hf_close(&e);
}

SUITE(project_detail_api) {
    hf_env e;
    CHECK_INT_EQ(serve(&e), 0);
    const char *ana = e.ana_cookie;
    char p[17], h1[17], h2[17], h3[17], tk[17], t[160], body[512], want[1600];
    CHECK_INT_EQ(post(&e, ana, "/api/projects", "projeto", CURSO, p), 201);
#define HAB(nome) "{\"nome\":\"" nome "\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\""
    snprintf(body, sizeof body, HAB("Estudar") ",\"projeto_id\":\"%s\"}", p);
    CHECK_INT_EQ(post(&e, ana, "/api/habits", "habito", body, h1), 201);
    CHECK_INT_EQ(post(&e, ana, "/api/habits", "habito", HAB("Solto") "}", h2), 201);
    snprintf(body, sizeof body, HAB("Praticar") ",\"projeto_id\":\"%s\"}", p);
    CHECK_INT_EQ(post(&e, ana, "/api/habits", "habito", body, h3), 201);
    snprintf(body, sizeof body, "{\"titulo\":\"a\",\"projeto_id\":\"%s\",\"data_evento\":\"2026-12-02\"}", p);
    CHECK_INT_EQ(post(&e, ana, "/api/tasks", "tarefa", body, tk), 201);

    /* US5.4: arquivado continua listado. */
    snprintf(t, sizeof t, "/api/habits/%s/archive", h3);
    CHECK_INT_EQ(call(&e, ana, "POST", t, JSON, "{}", NULL), 200);

    /* US5.1: projeto, contagem e só os dois vinculados, em ordem de criação. */
#define HAB_JSON                                                                          \
    "{\"id\":\"%s\",\"nome\":\"%s\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\",\"parametros\":{}," \
    "\"projeto_id\":\"%s\",\"preset\":\"personalizado\",\"arquivado\":%s}"
    snprintf(t, sizeof t, "/api/projects/%s", p);
    snprintf(want, sizeof want,
             "{\"v\":1,\"projeto\":" CURSO_JSON ",\"tarefas\":{\"concluidas\":0,\"total\":1},"
             "\"habitos\":[" HAB_JSON "," HAB_JSON "]}",
             p, "ativo", "null", h1, "Estudar", p, "false", h3, "Praticar", p, "true");
    EXPECT(ana, "GET", t, NULL, 200, want);

    EXPECT_ERR(ana, "POST", "/api/habits", HAB("X") ",\"projeto_id\":\"0123456789abcdef\"}", 400, "invalid_project", "projeto_id");
    /* habitos.json danificado: erro, sem resposta parcial. */
    CHECK_INT_EQ(post(&e, e.bia_cookie, "/api/projects", "projeto", CURSO, p), 201);
    CHECK_INT_EQ(hf_write(&e, e.bia, "habitos.json", "{\"v\":2}", 7), 0);
    snprintf(t, sizeof t, "/api/projects/%s", p);
    EXPECT_ERR(e.bia_cookie, "GET", t, NULL, 500, "habits_unreadable", NULL);
    CHECK_INT_EQ(hf_write(&e, e.bia, "habitos.json", "{\"v\":1,\"habitos\":[]}", 20), 0);
    CHECK_INT_EQ(hf_write(&e, e.bia, "projetos.json", "{\"v\":2}", 7), 0);
    projects_test_forget(e.p, e.bia);
    EXPECT_ERR(e.bia_cookie, "POST", "/api/habits", HAB("X") ",\"projeto_id\":\"0123456789abcdef\"}", 500, "projects_unreadable", NULL);
    hf_close(&e);
}

/* Conteúdo dos arquivos de projetos, tarefas e hábitos do usuário, em sequência (free). */
static char *files_of(hf_env *e, const char *uid) {
    static const char *const names[] = {"projetos.json", "tarefas.log", "habitos.json", "registros.log"};
    char *s = NULL;
    size_t l;
    FILE *f = open_memstream(&s, &l);
    for (int i = 0; i < 4; i++) {
        char *b = hf_read(e, uid, names[i], NULL);
        fprintf(f, "%s:%s\n", names[i], b ? b : "(ausente)");
        free(b);
    }
    fclose(f);
    return s;
}

SUITE(projects_api_isolation) {
    hf_env e;
    CHECK_INT_EQ(serve(&e), 0);
    const char *ana = e.ana_cookie, *bia = e.bia_cookie;
    char pa[17], ta[17], ha[17], pb[17], tb[17], hb[17], t[256], body[640];
    CHECK_INT_EQ(post(&e, ana, "/api/projects", "projeto", CURSO, pa), 201);
    snprintf(body, sizeof body,
             "{\"titulo\":\"Segredo\",\"projeto_id\":\"%s\",\"data_prevista\":\"2026-12-20\",\"data_evento\":\"2026-12-18\"}", pa);
    CHECK_INT_EQ(post(&e, ana, "/api/tasks", "tarefa", body, ta), 201);
    snprintf(body, sizeof body, HAB("Segredo") ",\"projeto_id\":\"%s\"}", pa);
    CHECK_INT_EQ(post(&e, ana, "/api/habits", "habito", body, ha), 201);
    CHECK_INT_EQ(post(&e, bia, "/api/projects", "projeto", CURSO, pb), 201);
    snprintf(body, sizeof body, "{\"titulo\":\"b\",\"projeto_id\":\"%s\",\"data_evento\":\"2026-12-18\"}", pb);
    CHECK_INT_EQ(post(&e, bia, "/api/tasks", "tarefa", body, tb), 201);
    CHECK_INT_EQ(post(&e, bia, "/api/habits", "habito", HAB("b") "}", hb), 201);
    char *antes = files_of(&e, e.ana);
    int variantes = 0;

    /* ID de ana e ID que não existe dão exatamente a mesma resposta. */
    const char *pids[] = {pa, "0123456789abcdef"}, *tids[] = {ta, "0123456789abcdef"};
    for (int i = 0; i < 2; i++) {
        snprintf(t, sizeof t, "/api/projects/%s", pids[i]);
        EXPECT_ERR(bia, "GET", t, NULL, 404, "project_not_found", NULL);
        EXPECT_ERR(bia, "PUT", t,
                   "{\"nome\":\"X\",\"escopo\":\"x\",\"inicio\":\"2026-12-01\",\"prazo\":\"2026-12-31\",\"status\":\"abandonado\"}",
                   404, "project_not_found", NULL);
        snprintf(t, sizeof t, "/api/projects/%s/history?date=2026-12-20", pids[i]);
        EXPECT_ERR(bia, "GET", t, NULL, 404, "project_not_found", NULL);
        snprintf(t, sizeof t, "/api/tasks?project_id=%s", pids[i]);
        EXPECT_ERR(bia, "GET", t, NULL, 404, "project_not_found", NULL);
        snprintf(t, sizeof t, "/api/tasks/%s", tids[i]);
        EXPECT_ERR(bia, "PUT", t, pf_task_body("X", NULL, NULL, "descartada", "2026-12-20"), 404, "task_not_found", NULL);
        /* projeto_id de ana em tarefa nova, em tarefa de bia e em hábito (criar e alterar). */
        snprintf(body, sizeof body, "{\"titulo\":\"x\",\"projeto_id\":\"%s\",\"data_evento\":\"2026-12-18\"}", pids[i]);
        EXPECT_ERR(bia, "POST", "/api/tasks", body, 400, "invalid_project", "projeto_id");
        snprintf(t, sizeof t, "/api/tasks/%s", tb);
        EXPECT_ERR(bia, "PUT", t, pf_task_body("b", pids[i], NULL, "aberta", "2026-12-20"), 400, "invalid_project", "projeto_id");
        snprintf(body, sizeof body, HAB("x") ",\"projeto_id\":\"%s\"}", pids[i]);
        EXPECT_ERR(bia, "POST", "/api/habits", body, 400, "invalid_project", "projeto_id");
        snprintf(t, sizeof t, "/api/habits/%s", hb);
        snprintf(body, sizeof body, HAB("b") ",\"arquivado\":false,\"projeto_id\":\"%s\"}", pids[i]);
        EXPECT_ERR(bia, "PUT", t, body, 400, "invalid_project", "projeto_id");
        if (i == 0) variantes += 9;
    }

    /* user_id no corpo, na query e em cabeçalho é ignorado: tudo cai em bia. */
    char novo[17];
    snprintf(body, sizeof body,
             "{\"user_id\":\"%s\",\"usuario\":\"%s\",\"nome\":\"X\",\"escopo\":\"x\",\"inicio\":\"2026-12-01\",\"prazo\":\"2026-12-31\"}",
             e.ana, e.ana);
    CHECK_INT_EQ(post(&e, bia, "/api/projects", "projeto", body, novo), 201);
    snprintf(body, sizeof body, "{\"user_id\":\"%s\",\"titulo\":\"x\",\"data_evento\":\"2026-12-18\"}", e.ana);
    CHECK_INT_EQ(post(&e, bia, "/api/tasks", "tarefa", body, novo), 201);
    variantes += 2;
    const char *leituras[] = {"/api/projects?user_id=%s", "/api/tasks?user_id=%s",
                              "/api/today?date=2026-12-20&user_id=%s"};
    for (int i = 0; i < 3; i++) {
        char *b = NULL;
        int n = snprintf(t, sizeof t, "%.*s%s", (int)(strlen(leituras[i]) - 2), leituras[i], e.ana);
        CHECK(n > 0);
        CHECK_INT_EQ(call(&e, bia, "GET", t, NULL, NULL, &b), 200);
        CHECK(b != NULL && strstr(b, pa) == NULL && strstr(b, ta) == NULL && strstr(b, ha) == NULL &&
              strstr(b, "Segredo") == NULL);
        free(b);
        variantes++;
    }
    snprintf(body, sizeof body,
             "GET /api/projects/%s HTTP/1.1\r\nHost: h\r\nX-User-Id: %s\r\nUser-Id: %s\r\nCookie: %s\r\n\r\n",
             pa, e.ana, e.ana, bia);
    net_response *r = net_request_str(e.port, body);
    CHECK(r != NULL && r->status == 404);
    net_response_free(r);
    variantes++;
    CHECK(variantes >= 10);

    char *depois = files_of(&e, e.ana);
    CHECK_STR_EQ(depois, antes);
    free(antes);
    free(depois);
    /* Nada de ana foi parar nos arquivos de bia. */
    char *de_bia = files_of(&e, e.bia);
    CHECK(strstr(de_bia, pa) == NULL && strstr(de_bia, ta) == NULL && strstr(de_bia, ha) == NULL);
    free(de_bia);
    hf_close(&e);
}
