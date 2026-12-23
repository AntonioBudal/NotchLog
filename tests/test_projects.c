/*
 * test_projects.c — domínio de projetos e tarefas sem HTTP: cadastro de projetos (projects_crud),
 * ciclo de vida das tarefas (tasks_crud), tarefas de Hoje (today_tasks) e histórico de escopo
 * (projects_history) e vínculo com hábitos (projects_habits).
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "harness.h"
#include "projects_fixture.h"

/* Corpo de projeto com datas dadas; st = "" (POST) ou ",\"status\":\"…\"" (PUT). */
#define PROJ(nome, escopo, ini, fim, st)                                                  \
    "{\"nome\":\"" nome "\",\"escopo\":\"" escopo "\",\"inicio\":\"" ini "\",\"prazo\":\"" fim "\"" st "}"
#define ST(s) ",\"status\":\"" s "\""
#define OKP(st) PROJ("A", "b", "2026-12-01", "2026-12-31", st)

#define EXPECT_NEW(uid, body, want, campo_)                                               \
    do {                                                                                  \
        projects_error er_;                                                               \
        CHECK_INT_EQ(pf_project(&e, uid, body, NULL, &er_), want);                        \
        CHECK_STR_EQ(er_.campo, campo_);                                                  \
    } while (0)

#define EXPECT_PUT(uid, pid, body, want, campo_)                                          \
    do {                                                                                  \
        projects_error er_;                                                               \
        CHECK_INT_EQ(pf_project_put(&e, uid, pid, body, &er_), want);                     \
        CHECK_STR_EQ(er_.campo, campo_);                                                  \
    } while (0)

/* Confere o texto (consumido) de uma resposta. */
#define EXPECT_TEXT(call, want)                                                           \
    do {                                                                                  \
        char *t_ = (call);                                                                \
        CHECK_STR_EQ(t_, want);                                                           \
        free(t_);                                                                         \
    } while (0)

/* Corpo de projeto com nome de n vezes `nc` e escopo de m vezes `ec` (free). */
static char *sized(const char *nc, size_t n, const char *ec, size_t m) {
    size_t cap = n * strlen(nc) + m * strlen(ec) + 128;
    char *b = malloc(cap), *w = b;
    w += sprintf(w, "{\"nome\":\"");
    for (size_t i = 0; i < n; i++) w += sprintf(w, "%s", nc);
    w += sprintf(w, "\",\"escopo\":\"");
    for (size_t i = 0; i < m; i++) w += sprintf(w, "%s", ec);
    sprintf(w, "\",\"inicio\":\"2026-12-01\",\"prazo\":\"2026-12-01\"}");
    return b;
}

static void expect_sized(hf_env *e, const char *uid, const char *nc, size_t n, const char *ec,
                         size_t m, projects_result want) {
    char *b = sized(nc, n, ec, m);
    CHECK_INT_EQ(pf_project(e, uid, b, NULL, NULL), want);
    free(b);
}

/* projetos.json danificado: toda operação falha, com aviso, e os bytes não mudam. */
static void check_unreadable(hf_env *e, const char *uid, const char *doc, const char *why) {
    size_t len = strlen(doc);
    CHECK_INT_EQ(hf_write(e, uid, "projetos.json", doc, len), 0);
    projects_test_forget(e->p, uid);
    size_t mark = hf_log_mark(e);
    EXPECT_TEXT(pf_list_text(e, uid), "projects_unreadable");
    const char *log = hf_log_since(e, mark);
    if (strstr(log, uid) == NULL || strstr(log, "projetos.json ilegível") == NULL ||
        strstr(log, why) == NULL) {
        fprintf(stderr, "  aviso: %s\n", log);
        CHECK(false);
    }
    EXPECT_TEXT(pf_get_text(e, uid, "0000000000000001"), "projects_unreadable");
    CHECK_INT_EQ(pf_project(e, uid, OKP(""), NULL, NULL), PROJECTS_ERR_PROJECTS_UNREADABLE);
    CHECK_INT_EQ(pf_project_put(e, uid, "0000000000000001", OKP(ST("ativo")), NULL),
                 PROJECTS_ERR_PROJECTS_UNREADABLE);
    CHECK(pf_file_is(e, uid, "projetos.json", doc, len));
}

SUITE(projects_crud) {
    hf_env e;
    CHECK_INT_EQ(hf_open(&e), 0);
    char u[17], p[17], p2[17], want[1024];
    CHECK_INT_EQ(hf_new_user(&e, u), 0);

    /* habits_open exige projects. */
    habits *h = NULL;
    errno = 0;
    CHECK_INT_EQ(habits_open(e.env.st, NULL, NULL, NULL, &h), -1);
    CHECK(h == NULL && errno == EINVAL);

    /* US1.1: lista vazia sem criar arquivo. */
    EXPECT_TEXT(pf_list_text(&e, u), "{\"v\":1,\"projetos\":[]}");
    CHECK(hf_read(&e, u, "projetos.json", NULL) == NULL);

    /* US1.2: criação; id, status e concluido_em enviados são ignorados; textos aparados. */
    json_value *b = hf_parse("{\"id\":\"0000000000000001\",\"status\":\"concluido\",\"concluido_em\":1,"
                             "\"nome\":\" Curso de C \",\"escopo\":\"\\n12 capítulos\\n\\te projeto \\n\","
                             "\"inicio\":\"2026-12-01\",\"prazo\":\"2026-12-31\",\"extra\":[]}");
    json_value *out = NULL;
    CHECK_INT_EQ(projects_create(e.p, u, b, &out, NULL), PROJECTS_OK);
    json_free(b);
    snprintf(p, sizeof p, "%s",
             json_string(json_object_get(json_object_get(out, "projeto"), "id"), NULL));
    CHECK(storage_valid_id(p) && strcmp(p, "0000000000000001") != 0);
    snprintf(want, sizeof want,
             "{\"v\":1,\"projeto\":{\"id\":\"%s\",\"nome\":\"Curso de C\","
             "\"escopo\":\"12 capítulos\\n\\te projeto\",\"inicio\":\"2026-12-01\","
             "\"prazo\":\"2026-12-31\",\"status\":\"ativo\",\"concluido_em\":null}}",
             p);
    EXPECT_TEXT(hf_text(out), want);
    json_free(out);
    snprintf(want, sizeof want,
             "{\"v\":1,\"projetos\":[{\"id\":\"%s\",\"nome\":\"Curso de C\","
             "\"escopo\":\"12 capítulos\\n\\te projeto\",\"inicio\":\"2026-12-01\","
             "\"prazo\":\"2026-12-31\",\"status\":\"ativo\",\"concluido_em\":null}]}",
             p);
    CHECK(pf_file_is(&e, u, "projetos.json", want, strlen(want)));
    EXPECT_TEXT(pf_list_text(&e, u), want);

    /* US1.3: prazo antes do início; igual é aceito. */
    EXPECT_NEW(u, PROJ("A", "b", "2026-12-02", "2026-12-01", ""), PROJECTS_ERR_INVALID_DEADLINE, "prazo");
    EXPECT_PUT(u, p, PROJ("A", "b", "2026-12-02", "2026-12-01", ST("ativo")),
               PROJECTS_ERR_INVALID_DEADLINE, "prazo");
    CHECK(pf_file_is(&e, u, "projetos.json", want, strlen(want)));
    CHECK_INT_EQ(pf_project(&e, u, PROJ("B", "b", "2026-12-02", "2026-12-02", ""), p2, NULL), PROJECTS_OK);
    CHECK(pf_same_after_forget(&e, u));

    /* US1.4 e US1.5: concluido_em nasce, é preservado e some. */
#define GET_P2(st, em)                                                                    \
    do {                                                                                  \
        snprintf(want, sizeof want,                                                       \
                 "{\"v\":1,\"projeto\":{\"id\":\"%s\",\"nome\":\"B2\",\"escopo\":\"c\","  \
                 "\"inicio\":\"2026-11-01\",\"prazo\":\"2027-01-31\",\"status\":\"" st    \
                 "\",\"concluido_em\":" em "},", p2);                                     \
        char *t_ = pf_get_text(&e, u, p2);                                                \
        CHECK(t_ != NULL && strncmp(t_, want, strlen(want) - 1) == 0);                    \
        free(t_);                                                                         \
        CHECK(pf_same_after_forget(&e, u));                                               \
    } while (0)
#define B2(st) PROJ("B2", "c", "2026-11-01", "2027-01-31", ST(st) ",\"concluido_em\":\"x\"")
    EXPECT_PUT(u, p2, B2("concluido"), PROJECTS_OK, "");
    GET_P2("concluido", "\"2026-12-20T12:00:00.000Z\"");
    hf_set_day(&e, "2026-12-21");
    EXPECT_PUT(u, p2, B2("concluido"), PROJECTS_OK, "");
    GET_P2("concluido", "\"2026-12-20T12:00:00.000Z\"");
    EXPECT_PUT(u, p2, B2("abandonado"), PROJECTS_OK, "");
    GET_P2("abandonado", "null");
    EXPECT_PUT(u, p2, B2("concluido"), PROJECTS_OK, "");
    GET_P2("concluido", "\"2026-12-21T12:00:00.000Z\"");
    EXPECT_PUT(u, p2, B2("ativo"), PROJECTS_OK, "");
    GET_P2("ativo", "null");
    EXPECT_PUT(u, p2, B2("abandonado"), PROJECTS_OK, "");
    EXPECT_PUT(u, p2, B2("ativo"), PROJECTS_OK, "");
    GET_P2("ativo", "null");

    /* Cada 400 com o campo; chaves obrigatórias. */
    EXPECT_NEW(u, "[]", PROJECTS_ERR_INVALID_BODY, "");
    EXPECT_NEW(u, "{\"escopo\":\"b\",\"inicio\":\"2026-12-01\",\"prazo\":\"2026-12-01\"}",
               PROJECTS_ERR_INVALID_BODY, "nome");
    EXPECT_NEW(u, "{\"nome\":\"a\",\"inicio\":\"2026-12-01\",\"prazo\":\"2026-12-01\"}",
               PROJECTS_ERR_INVALID_BODY, "escopo");
    EXPECT_NEW(u, "{\"nome\":\"a\",\"escopo\":\"b\",\"prazo\":\"2026-12-01\"}", PROJECTS_ERR_INVALID_BODY,
               "inicio");
    EXPECT_NEW(u, "{\"nome\":\"a\",\"escopo\":\"b\",\"inicio\":\"2026-12-01\"}", PROJECTS_ERR_INVALID_BODY,
               "prazo");
    EXPECT_PUT(u, p, OKP(""), PROJECTS_ERR_INVALID_BODY, "status");
    EXPECT_PUT(u, p, OKP(ST("Ativo")), PROJECTS_ERR_INVALID_STATUS, "status");
    EXPECT_PUT(u, p, OKP(",\"status\":null"), PROJECTS_ERR_INVALID_STATUS, "status");
    EXPECT_NEW(u, PROJ("a\\n", "b", "2026-12-01", "2026-12-01", ""), PROJECTS_ERR_INVALID_NAME, "nome");
    EXPECT_NEW(u, PROJ("  ", "b", "2026-12-01", "2026-12-01", ""), PROJECTS_ERR_INVALID_NAME, "nome");
    EXPECT_NEW(u, PROJ("a", " \\n\\t", "2026-12-01", "2026-12-01", ""), PROJECTS_ERR_INVALID_SCOPE, "escopo");
    EXPECT_NEW(u, PROJ("a", "b\\u0002", "2026-12-01", "2026-12-01", ""), PROJECTS_ERR_INVALID_SCOPE, "escopo");
    EXPECT_NEW(u, PROJ("a", "b", "2026-02-29", "2026-12-01", ""), PROJECTS_ERR_INVALID_DATE, "inicio");
    EXPECT_NEW(u, PROJ("a", "b", "1969-12-31", "2026-12-01", ""), PROJECTS_ERR_INVALID_DATE, "inicio");
    EXPECT_NEW(u, PROJ("a", "b", "2026-12-01", "01/12/2026", ""), PROJECTS_ERR_INVALID_DATE, "prazo");
    EXPECT_NEW(u, "{\"nome\":\"a\",\"escopo\":\"b\",\"inicio\":null,\"prazo\":\"2026-12-01\"}",
               PROJECTS_ERR_INVALID_DATE, "inicio");
    /* Precedência: nome → escopo → inicio → prazo → prazo < inicio → status. */
    EXPECT_PUT(u, p, PROJ("", "", "x", "x", ST("x")), PROJECTS_ERR_INVALID_NAME, "nome");
    EXPECT_PUT(u, p, PROJ("a", "", "x", "x", ST("x")), PROJECTS_ERR_INVALID_SCOPE, "escopo");
    EXPECT_PUT(u, p, PROJ("a", "b", "x", "x", ST("x")), PROJECTS_ERR_INVALID_DATE, "inicio");
    EXPECT_PUT(u, p, PROJ("a", "b", "2026-12-02", "x", ST("x")), PROJECTS_ERR_INVALID_DATE, "prazo");
    EXPECT_PUT(u, p, PROJ("a", "b", "2026-12-02", "2026-12-01", ST("x")), PROJECTS_ERR_INVALID_DEADLINE,
               "prazo");
    /* Validação do corpo antes do 404; malformado e inexistente iguais. */
    EXPECT_PUT(u, "ffffffffffffffff", OKP(ST("x")), PROJECTS_ERR_INVALID_STATUS, "status");
    EXPECT_PUT(u, "ffffffffffffffff", OKP(ST("ativo")), PROJECTS_ERR_PROJECT_NOT_FOUND, "");
    EXPECT_PUT(u, "../x", OKP(ST("ativo")), PROJECTS_ERR_PROJECT_NOT_FOUND, "");
    EXPECT_TEXT(pf_get_text(&e, u, "ffffffffffffffff"), "project_not_found");
    EXPECT_TEXT(pf_get_text(&e, u, "X"), "project_not_found");

    /* Limites de texto, em pontos de código. */
    char v[17];
    CHECK_INT_EQ(hf_new_user(&e, v), 0);
    expect_sized(&e, v, "ç", 100, "ã", 4000, PROJECTS_OK);
    expect_sized(&e, v, "ç", 101, "ã", 1, PROJECTS_ERR_INVALID_NAME);
    expect_sized(&e, v, "ç", 1, "ã", 4001, PROJECTS_ERR_INVALID_SCOPE);
    CHECK(pf_same_after_forget(&e, v));

    /* 1024 projetos: o último cabe, o seguinte não. */
    CHECK_INT_EQ(pf_seed_projects(&e, v, PROJECTS_MAX - 1, 1), 0);
    EXPECT_NEW(v, OKP(""), PROJECTS_OK, "");
    EXPECT_NEW(v, OKP(""), PROJECTS_ERR_LIMIT_REACHED, "");
    EXPECT_PUT(v, "0000000000000001", OKP(ST("ativo")), PROJECTS_OK, "");

    /* Documento que passaria de 1 MiB: recusado sem gravar, também no PUT. */
    CHECK_INT_EQ(pf_seed_projects(&e, v, 255, 3950), 0);
    size_t len;
    char *antes = hf_read(&e, v, "projetos.json", &len);
    CHECK(antes != NULL && len < 1024 * 1024 && len > 1024 * 1024 - 8000);
    expect_sized(&e, v, "a", 1, "ã", 4000, PROJECTS_ERR_LIMIT_REACHED);
    CHECK(pf_file_is(&e, v, "projetos.json", antes, len));
    free(antes);
    CHECK(pf_same_after_forget(&e, v));

    /* Falha de disco em cada etapa antes do rename: 500 e nada muda. */
    antes = pf_snapshot(&e, u);
    const storage_stage etapas[] = {STORAGE_STAGE_WRITE, STORAGE_STAGE_FSYNC, STORAGE_STAGE_CLOSE,
                                    STORAGE_STAGE_RENAME};
    for (size_t i = 0; i < sizeof etapas / sizeof etapas[0]; i++) {
        storage_test_fail_at(etapas[i], ENOSPC, false);
        EXPECT_NEW(u, OKP(""), PROJECTS_ERR_INTERNAL, "");
        EXPECT_TEXT(pf_snapshot(&e, u), antes);
        storage_test_fail_at(etapas[i], EIO, false);
        EXPECT_PUT(u, p, OKP(ST("concluido")), PROJECTS_ERR_INTERNAL, "");
        EXPECT_TEXT(pf_snapshot(&e, u), antes);
    }
    storage_test_fail_at(STORAGE_STAGE_NONE, 0, false);
    free(antes);

    /* Arquivo danificado, de outra versão, com ID repetido ou incoerente. */
#define PJ(id, resto) "{\"id\":\"" id "\",\"nome\":\"a\",\"escopo\":\"b\",\"inicio\":\"2026-12-01\",\"prazo\":\"2026-12-02\"" resto "}"
#define ATIVO ",\"status\":\"ativo\",\"concluido_em\":null"
#define DOC(x) "{\"v\":1,\"projetos\":[" x "]}"
    CHECK_INT_EQ(hf_new_user(&e, v), 0);
    check_unreadable(&e, v, "{\"v\":1,\"projetos\":[", "");
    check_unreadable(&e, v, "{\"v\":2,\"projetos\":[]}", "");
    check_unreadable(&e, v, "{\"v\":1}", "projetos");
    check_unreadable(&e, v, "{\"v\":1,\"projetos\":{}}", "projetos");
    check_unreadable(&e, v, DOC("7"), "projeto 0");
    check_unreadable(&e, v, DOC(PJ("0000000000000001", ATIVO) "," PJ("0000000000000001", ATIVO)), "projeto 1: id");
    check_unreadable(&e, v, DOC(PJ("000000000000000X", ATIVO)), "projeto 0: id");
    check_unreadable(&e, v, DOC(PJ("0000000000000001", ",\"status\":\"ativo\"")), "concluido_em");
    check_unreadable(&e, v, DOC(PJ("0000000000000001", ",\"status\":\"concluido\",\"concluido_em\":null")),
                     "concluido_em");
    check_unreadable(&e, v,
                     DOC(PJ("0000000000000001",
                            ",\"status\":\"ativo\",\"concluido_em\":\"2026-12-20T12:00:00.000Z\"")),
                     "concluido_em");
    check_unreadable(&e, v, DOC(PJ("0000000000000001", ",\"status\":\"concluido\",\"concluido_em\":\"ontem\"")),
                     "concluido_em");
    check_unreadable(&e, v, DOC(PJ("0000000000000001", ",\"status\":\"x\",\"concluido_em\":null")),
                     "invalid_status");
    /* Consertado o arquivo, tudo volta sem reiniciar. */
    const char *bom = DOC(PJ("0000000000000001", ATIVO));
    CHECK_INT_EQ(hf_write(&e, v, "projetos.json", bom, strlen(bom)), 0);
    EXPECT_TEXT(pf_list_text(&e, v), bom);

    /* Resultados desconhecidos. */
    CHECK_STR_EQ(projects_result_code((projects_result)999), "internal");
    CHECK_INT_EQ(projects_result_status((projects_result)999), 500);
    hf_close(&e);
}

/* ------------------------------------------------------------------------------------ */
/* Tarefas                                                                               */

#define B pf_task_body
#define EXPECT_TNEW(uid, body, want, campo_)                                              \
    do {                                                                                  \
        projects_error er_;                                                               \
        CHECK_INT_EQ(pf_task(&e, uid, body, NULL, &er_), want);                           \
        CHECK_STR_EQ(er_.campo, campo_);                                                  \
    } while (0)
#define EXPECT_TPUT(uid, tid, body, want, campo_)                                         \
    do {                                                                                  \
        projects_error er_;                                                               \
        CHECK_INT_EQ(pf_task_put(&e, uid, tid, body, &er_), want);                        \
        CHECK_STR_EQ(er_.campo, campo_);                                                  \
    } while (0)

/* Confere status e marcas de tempo da tarefa (concl e desc em JSON: "null" ou com aspas). */
static void expect_marks(hf_env *e, const char *uid, const char *tid, const char *status,
                         const char *data, const char *concl, const char *desc, int line) {
    char want[256];
    snprintf(want, sizeof want,
             "\"status\":\"%s\",\"criada_em\":\"2026-12-20T12:00:00.000Z\",\"data_evento\":\"%s\","
             "\"concluida_em\":%s,\"descartada_em\":%s,",
             status, data, concl, desc);
    char *t = pf_task_text(e, uid, tid);
    if (t == NULL || strstr(t, want) == NULL) {
        fprintf(stderr, "  (linha %d) %s\n", line, t ? t : "(ausente)");
        CHECK(false);
    }
    free(t);
}
#define MARKS(tid, st, data, c, d) expect_marks(&e, u, tid, st, data, c, d, __LINE__)

/* Quantidade de tarefas com o filtro, ou −1 em erro. */
static int count_tasks(hf_env *e, const char *uid, const char *pid, bool avulsas, int status) {
    task_status st = (task_status)status;
    tasks_filter f = {.projeto_id = pid, .avulsas = avulsas, .status = status < 0 ? NULL : &st};
    json_value *out = NULL;
    if (tasks_list(e->p, uid, &f, &out) != PROJECTS_OK) return -1;
    int n = (int)json_array_len(json_object_get(out, "tarefas"));
    json_free(out);
    return n;
}

/* {"concluidas":c,"total":t} no detalhe do projeto. */
static void expect_counts(hf_env *e, const char *uid, const char *pid, int c, int t) {
    char want[64];
    snprintf(want, sizeof want, "\"tarefas\":{\"concluidas\":%d,\"total\":%d}}", c, t);
    char *d = pf_get_text(e, uid, pid);
    CHECK(d != NULL && strstr(d, want) != NULL);
    free(d);
}

SUITE(tasks_crud) {
    hf_env e;
    CHECK_INT_EQ(hf_open(&e), 0);
    char u[17], v[17], p[17], q[17], pv[17], t[17], t2[17], want[1024];
    CHECK_INT_EQ(hf_new_user(&e, u), 0);
    CHECK_INT_EQ(hf_new_user(&e, v), 0);
    pf_new_project(&e, u, p);
    pf_new_project(&e, u, q);
    pf_new_project(&e, v, pv);

    EXPECT_TEXT(pf_tasks_text(&e, u, NULL), "{\"v\":1,\"tarefas\":[]}");
    CHECK(hf_read(&e, u, "tarefas.log", NULL) == NULL);

    /* US2.1: criação mínima; marcas, status e id enviados são ignorados. */
    json_value *b = hf_parse("{\"titulo\":\" Ler \",\"data_evento\":\"2026-12-19\",\"id\":\"0000000000000001\","
                             "\"status\":\"concluida\",\"criada_em\":\"x\",\"concluida_em\":\"x\","
                             "\"descartada_em\":\"x\"}");
    json_value *out = NULL;
    CHECK_INT_EQ(tasks_create(e.p, u, b, &out, NULL), PROJECTS_OK);
    json_free(b);
    snprintf(t, sizeof t, "%s",
             json_string(json_object_get(json_object_get(out, "tarefa"), "id"), NULL));
    CHECK(storage_valid_id(t) && strcmp(t, "0000000000000001") != 0);
#define NOVA                                                                              \
    "{\"id\":\"%s\",\"titulo\":\"Ler\",\"projeto_id\":null,\"status\":\"aberta\","        \
    "\"criada_em\":\"2026-12-20T12:00:00.000Z\",\"data_evento\":\"2026-12-19\","          \
    "\"concluida_em\":null,\"descartada_em\":null,\"data_prevista\":null}"
    snprintf(want, sizeof want, "{\"v\":1,\"tarefa\":" NOVA "}", t);
    EXPECT_TEXT(hf_text(out), want);
    json_free(out);
    snprintf(want, sizeof want,
             "{\"v\":1,\"evento\":\"criar\",\"momento_do_registro\":\"2026-12-20T12:00:00.000Z\","
             "\"tarefa\":" NOVA "}\n", t);
    CHECK(pf_file_is(&e, u, "tarefas.log", want, strlen(want)));

    /* US2.2 a 2.4: todas as passagens entre os status e as marcas. */
#define M21 "\"2026-12-21T12:00:00.000Z\""
#define M22 "\"2026-12-22T12:00:00.000Z\""
    hf_set_day(&e, "2026-12-21");
    EXPECT_TPUT(u, t, B("Ler", NULL, NULL, "concluida", "2026-12-20"), PROJECTS_OK, "");
    MARKS(t, "concluida", "2026-12-20", M21, "null");
    hf_set_day(&e, "2026-12-22");
    EXPECT_TPUT(u, t, B("Ler mais", NULL, NULL, "concluida", "2026-12-20"), PROJECTS_OK, "");
    MARKS(t, "concluida", "2026-12-20", M21, "null"); /* preservada */
    EXPECT_TPUT(u, t, B("Ler", NULL, NULL, "descartada", "2026-12-20"), PROJECTS_OK, "");
    MARKS(t, "descartada", "2026-12-20", "null", M22);
    EXPECT_TPUT(u, t, B("Ler", NULL, NULL, "concluida", "2026-12-20"), PROJECTS_OK, "");
    MARKS(t, "concluida", "2026-12-20", M22, "null");
    EXPECT_TPUT(u, t, B("Ler", NULL, NULL, "aberta", "2026-12-20"), PROJECTS_OK, "");
    MARKS(t, "aberta", "2026-12-20", "null", "null");
    EXPECT_TPUT(u, t, B("Ler", NULL, NULL, "descartada", "2026-12-21"), PROJECTS_OK, "");
    MARKS(t, "descartada", "2026-12-21", "null", M22);
    EXPECT_TPUT(u, t, B("Ler", NULL, NULL, "aberta", "2026-12-21"), PROJECTS_OK, "");
    MARKS(t, "aberta", "2026-12-21", "null", "null");
    CHECK_INT_EQ(pf_log_lines(&e, u), 8);
    CHECK(pf_same_after_forget(&e, u));

    /* US2.6: sem mudança nada é gravado, mesmo com outra data (até anterior à transição). */
    EXPECT_TPUT(u, t, B(" Ler ", NULL, NULL, "aberta", "2026-12-21"), PROJECTS_OK, "");
    EXPECT_TPUT(u, t, B("Ler", NULL, NULL, "aberta", "2020-01-01"), PROJECTS_OK, "");
    MARKS(t, "aberta", "2026-12-21", "null", "null");
    CHECK_INT_EQ(pf_log_lines(&e, u), 8);

    /* US2.7: transição igual à anterior é aceita, antes dela não; edição é livre. */
    EXPECT_TPUT(u, t, B("Ler", NULL, NULL, "concluida", "2026-12-20"), PROJECTS_ERR_INVALID_DATE, "data_evento");
    EXPECT_TPUT(u, t, B("Ler", p, NULL, "aberta", "2026-12-20"), PROJECTS_ERR_INVALID_DATE, "data_evento");
    EXPECT_TPUT(u, t, B("Ler", NULL, "2027-01-05", "aberta", "2026-12-01"), PROJECTS_OK, "");
    MARKS(t, "aberta", "2026-12-01", "null", "null");
    /* A edição não muda a data da última transição (12-21). */
    EXPECT_TPUT(u, t, B("Ler", p, "2027-01-05", "aberta", "2026-12-20"), PROJECTS_ERR_INVALID_DATE, "data_evento");
    CHECK(pf_same_after_forget(&e, u));
    EXPECT_TPUT(u, t, B("Ler", p, "2027-01-05", "aberta", "2026-12-20"), PROJECTS_ERR_INVALID_DATE, "data_evento");
    EXPECT_TPUT(u, t, B("Ler", p, "2027-01-05", "aberta", "2026-12-21"), PROJECTS_OK, "");
    CHECK_INT_EQ(pf_log_lines(&e, u), 10);

    /* data_evento: até amanhã (UTC); o limite vale também para edição. */
    EXPECT_TNEW(u, B("x", NULL, NULL, NULL, "2026-12-24"), PROJECTS_ERR_INVALID_DATE, "data_evento");
    EXPECT_TPUT(u, t, B("y", p, NULL, "aberta", "2026-12-24"), PROJECTS_ERR_INVALID_DATE, "data_evento");
    CHECK_INT_EQ(pf_task(&e, u, B("amanhã", NULL, NULL, NULL, "2026-12-23"), t2, NULL), PROJECTS_OK);
    hf_set_day(&e, "2026-12-20"); /* relógio recuado: o log continua legível */
    CHECK(pf_same_after_forget(&e, u));
    hf_set_day(&e, "2026-12-22");

    /* US2.5: projeto inexistente ou de outro usuário; encerrado é aceito. */
    size_t linhas = pf_log_lines(&e, u);
    EXPECT_TPUT(u, t, B("Ler", "ffffffffffffffff", NULL, "aberta", "2026-12-22"), PROJECTS_ERR_INVALID_PROJECT, "projeto_id");
    EXPECT_TPUT(u, t, B("Ler", pv, NULL, "aberta", "2026-12-22"), PROJECTS_ERR_INVALID_PROJECT, "projeto_id");
    EXPECT_TPUT(u, t, B("Ler", "P", NULL, "aberta", "2026-12-22"), PROJECTS_ERR_INVALID_PROJECT, "projeto_id");
    EXPECT_TNEW(u, B("x", pv, NULL, NULL, "2026-12-22"), PROJECTS_ERR_INVALID_PROJECT, "projeto_id");
    CHECK_INT_EQ(pf_log_lines(&e, u), linhas);
    CHECK(hf_read(&e, v, "tarefas.log", NULL) == NULL);
    EXPECT_PUT(u, q, OKP(ST("concluido")), PROJECTS_OK, "");
    char tq[17];
    CHECK_INT_EQ(pf_task(&e, u, B("em encerrado", q, NULL, NULL, "2026-12-22"), tq, NULL), PROJECTS_OK);
    EXPECT_TPUT(u, t2, B("amanhã", q, NULL, "concluida", "2026-12-23"), PROJECTS_OK, "");
    expect_counts(&e, u, q, 1, 2);
    expect_counts(&e, u, p, 0, 1);

    /* US1.6 / FR-005: mudar o status do projeto não toca em tarefas, hábitos nem no log. */
    size_t len;
    char *log = hf_read(&e, u, "tarefas.log", &len), *lista = pf_tasks_text(&e, u, NULL);
    CHECK_INT_EQ(hf_create(&e, u, "{\"nome\":\"H\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\"}", NULL), HABITS_OK);
    size_t hl;
    char *hdoc = hf_read(&e, u, "habitos.json", &hl);
    static const char *const sts[] = {OKP(ST("concluido")), OKP(ST("abandonado")), OKP(ST("ativo"))};
    for (int i = 0; i < 3; i++) {
        EXPECT_PUT(u, p, sts[i], PROJECTS_OK, "");
        EXPECT_TEXT(pf_tasks_text(&e, u, NULL), lista);
        CHECK(pf_file_is(&e, u, "tarefas.log", log, len));
        CHECK(pf_file_is(&e, u, "habitos.json", hdoc, hl));
    }
    free(log);
    free(lista);
    free(hdoc);

    /* US2.8: filtros. Agora: t em p (aberta), t2 em q (concluida), tq em q (aberta) + avulsas. */
    char a1[17], a2[17];
    pf_new_task(&e, u, NULL, NULL, "2026-12-20", a1);
    pf_new_task(&e, u, NULL, NULL, "2026-12-20", a2);
    EXPECT_TPUT(u, a2, B("T", NULL, NULL, "descartada", "2026-12-20"), PROJECTS_OK, "");
    CHECK_INT_EQ(count_tasks(&e, u, NULL, false, -1), 5);
    CHECK_INT_EQ(count_tasks(&e, u, p, false, -1), 1);
    CHECK_INT_EQ(count_tasks(&e, u, q, false, -1), 2);
    CHECK_INT_EQ(count_tasks(&e, u, q, false, TASK_CONCLUIDA), 1);
    CHECK_INT_EQ(count_tasks(&e, u, q, false, TASK_DESCARTADA), 0);
    CHECK_INT_EQ(count_tasks(&e, u, NULL, true, -1), 2);
    CHECK_INT_EQ(count_tasks(&e, u, NULL, true, TASK_DESCARTADA), 1);
    CHECK_INT_EQ(count_tasks(&e, u, NULL, false, TASK_ABERTA), 3);
    tasks_filter f = {.projeto_id = pv};
    EXPECT_TEXT(pf_tasks_text(&e, u, &f), "project_not_found");
    f.projeto_id = "x";
    EXPECT_TEXT(pf_tasks_text(&e, u, &f), "project_not_found");
    f = (tasks_filter){.projeto_id = p, .avulsas = true};
    EXPECT_TEXT(pf_tasks_text(&e, u, &f), "invalid_query");
    CHECK(pf_same_after_forget(&e, u));

    /* Contagens: descartada não conta. */
    EXPECT_TPUT(u, tq, B("em encerrado", q, NULL, "descartada", "2026-12-22"), PROJECTS_OK, "");
    expect_counts(&e, u, q, 1, 1);

    /* Corpo: chaves obrigatórias do PUT e do POST. */
    static const char *const chaves[] = {"titulo", "projeto_id", "data_prevista", "status", "data_evento"};
    for (int k = 0; k < 5; k++) {
        json_value *todo = hf_parse(B("Z", NULL, NULL, "aberta", "2026-12-22")), *menos = json_new_object();
        for (size_t i = 0; i < json_object_len(todo); i++) {
            const char *key = json_object_key_at(todo, i, NULL);
            if (strcmp(key, chaves[k]) != 0)
                json_object_put(&menos, key, json_clone(json_object_value_at(todo, i)));
        }
        char *txt = hf_text(menos);
        EXPECT_TPUT(u, a1, txt, PROJECTS_ERR_INVALID_BODY, chaves[k]);
        free(txt);
        json_free(todo);
        json_free(menos);
    }
    EXPECT_TPUT(u, a1, "7", PROJECTS_ERR_INVALID_BODY, "");
    EXPECT_TNEW(u, "{\"data_evento\":\"2026-12-22\"}", PROJECTS_ERR_INVALID_BODY, "titulo");
    EXPECT_TNEW(u, "{\"titulo\":\"a\"}", PROJECTS_ERR_INVALID_BODY, "data_evento");
    /* Cada código e a precedência. */
    EXPECT_TPUT(u, a1, B("", "x", "x", "x", "x"), PROJECTS_ERR_INVALID_TITLE, "titulo");
    EXPECT_TPUT(u, a1, B("a\\tb", NULL, NULL, "aberta", "2026-12-22"), PROJECTS_ERR_INVALID_TITLE, "titulo");
    EXPECT_TPUT(u, a1, B("a", "x", "x", "x", "x"), PROJECTS_ERR_INVALID_PROJECT, "projeto_id");
    EXPECT_TPUT(u, a1, B("a", pv, "2026-02-30", "x", "x"), PROJECTS_ERR_INVALID_DATE, "data_prevista");
    EXPECT_TPUT(u, a1, B("a", pv, NULL, "x", "x"), PROJECTS_ERR_INVALID_STATUS, "status");
    EXPECT_TPUT(u, a1, B("a", pv, NULL, "aberta", "x"), PROJECTS_ERR_INVALID_DATE, "data_evento");
    EXPECT_TPUT(u, a1, B("a", pv, NULL, "aberta", "1969-12-31"), PROJECTS_ERR_INVALID_DATE, "data_evento");
    EXPECT_TPUT(u, "ffffffffffffffff", B("a", pv, NULL, "aberta", "2020-01-01"), PROJECTS_ERR_TASK_NOT_FOUND, "");
    EXPECT_TPUT(u, a1, B("a", pv, NULL, "aberta", "2020-01-01"), PROJECTS_ERR_INVALID_PROJECT, "projeto_id");
    EXPECT_TPUT(u, a1, B("a", p, NULL, "aberta", "2020-01-01"), PROJECTS_ERR_INVALID_DATE, "data_evento");
    EXPECT_TPUT(u, "x", B("a", NULL, NULL, "aberta", "2026-12-22"), PROJECTS_ERR_TASK_NOT_FOUND, "");
    EXPECT_TPUT(v, a1, B("a", NULL, NULL, "aberta", "2026-12-22"), PROJECTS_ERR_TASK_NOT_FOUND, "");
    /* data_prevista passada ou bem futura é aceita. */
    EXPECT_TPUT(u, a1, B("T", NULL, "1970-01-01", "aberta", "2026-12-22"), PROJECTS_OK, "");
    EXPECT_TPUT(u, a1, B("T", NULL, "9999-12-31", "aberta", "2026-12-22"), PROJECTS_OK, "");

    /* Título: 200 caracteres, multibyte. */
    char big[512] = "", body[700];
    for (int i = 0; i < 200; i++) strcat(big, "ç");
    snprintf(body, sizeof body, "{\"titulo\":\"%s\",\"data_evento\":\"2026-12-22\"}", big);
    EXPECT_TNEW(u, body, PROJECTS_OK, "");
    snprintf(body, sizeof body, "{\"titulo\":\"%sx\",\"data_evento\":\"2026-12-22\"}", big);
    EXPECT_TNEW(u, body, PROJECTS_ERR_INVALID_TITLE, "titulo");
    CHECK(pf_same_after_forget(&e, u));

    /* 10.000 tarefas: a última cabe, a seguinte não; editar continua possível. */
    char *buf = NULL;
    size_t blen = 0;
    FILE *m = open_memstream(&buf, &blen);
    for (int i = 1; i < TASKS_MAX; i++) {
        char line[512], id[17];
        snprintf(id, sizeof id, "%016x", i);
        pf_event(line, sizeof line, "criar", "2026-12-20T12:00:00.000Z", id, "T", NULL, "aberta",
                 "2026-12-20T12:00:00.000Z", "2026-12-20", NULL, NULL, NULL);
        fputs(line, m);
    }
    fclose(m);
    CHECK_INT_EQ(hf_write(&e, v, "tarefas.log", buf, blen), 0);
    free(buf);
    projects_test_forget(e.p, v);
    EXPECT_TNEW(v, B("a", NULL, NULL, NULL, "2026-12-22"), PROJECTS_OK, "");
    EXPECT_TNEW(v, B("a", NULL, NULL, NULL, "2026-12-22"), PROJECTS_ERR_LIMIT_REACHED, "");
    EXPECT_TPUT(v, "0000000000000001", B("b", NULL, NULL, "aberta", "2026-12-22"), PROJECTS_OK, "");
    CHECK_INT_EQ(count_tasks(&e, v, NULL, false, -1), TASKS_MAX);
    hf_close(&e);
}

/* ------------------------------------------------------------------------------------ */
/* Hoje                                                                                  */

/* "título:dias_atraso ..." do grupo de Hoje, para conferir seleção e ordem (free). */
static char *today_brief(hf_env *e, const char *uid, const char *date) {
    json_value *out = NULL;
    if (projects_today(e->p, uid, hf_day(date), &out) != PROJECTS_OK) return NULL;
    char *s = NULL;
    size_t l;
    FILE *f = open_memstream(&s, &l);
    for (size_t i = 0; i < json_array_len(out); i++) {
        const json_value *it = json_array_get(out, i);
        fprintf(f, "%s%s:%d", i ? " " : "",
                json_string(json_object_get(json_object_get(it, "tarefa"), "titulo"), NULL),
                (int)json_number(json_object_get(it, "dias_atraso")));
    }
    fclose(f);
    json_free(out);
    return s;
}

SUITE(today_tasks) {
    hf_env e;
    CHECK_INT_EQ(hf_open(&e), 0);
    char u[17], p[17], t[17], id[17], want[1024];
    CHECK_INT_EQ(hf_new_user(&e, u), 0);
    pf_new_project(&e, u, p);
    EXPECT_TEXT(pf_today_text(&e, u, "2026-12-22"), "[]");

    /* US3.1: prevista para o dia, depois e antes; formato completo. */
    CHECK_INT_EQ(pf_task(&e, u, B("a", p, "2026-12-22", NULL, "2026-12-20"), t, NULL), PROJECTS_OK);
    EXPECT_TEXT(today_brief(&e, u, "2026-12-22"), "a:0");
    EXPECT_TEXT(today_brief(&e, u, "2026-12-25"), "a:3");
    EXPECT_TEXT(today_brief(&e, u, "2026-12-21"), "");
#define ITEM_A                                                                            \
    "{\"tarefa\":{\"id\":\"%s\",\"titulo\":\"a\",\"projeto_id\":\"%s\",\"status\":\"aberta\"," \
    "\"criada_em\":\"2026-12-20T12:00:00.000Z\",\"data_evento\":\"2026-12-20\","          \
    "\"concluida_em\":null,\"descartada_em\":null,\"data_prevista\":\"2026-12-22\"},"     \
    "\"projeto_nome\":\"P\",\"dias_atraso\":3}"
    snprintf(want, sizeof want, "[" ITEM_A "]", t, p);
    EXPECT_TEXT(pf_today_text(&e, u, "2026-12-25"), want);

    /* US3.2: sem data prevista, concluída ou descartada não aparece; reaberta volta. */
    CHECK_INT_EQ(pf_task(&e, u, B("sem", p, NULL, NULL, "2026-12-20"), NULL, NULL), PROJECTS_OK);
    EXPECT_TPUT(u, t, B("a", p, "2026-12-22", "concluida", "2026-12-20"), PROJECTS_OK, "");
    EXPECT_TEXT(today_brief(&e, u, "2026-12-25"), "");
    EXPECT_TPUT(u, t, B("a", p, "2026-12-22", "descartada", "2026-12-20"), PROJECTS_OK, "");
    EXPECT_TEXT(today_brief(&e, u, "2026-12-25"), "");
    EXPECT_TPUT(u, t, B("a", p, "2026-12-22", "aberta", "2026-12-20"), PROJECTS_OK, "");
    EXPECT_TEXT(today_brief(&e, u, "2026-12-25"), "a:3");

    /* US3.3: projeto encerrado esconde; reativado mostra. */
    EXPECT_PUT(u, p, OKP(ST("concluido")), PROJECTS_OK, "");
    EXPECT_TEXT(today_brief(&e, u, "2026-12-25"), "");
    EXPECT_PUT(u, p, OKP(ST("abandonado")), PROJECTS_OK, "");
    EXPECT_TEXT(today_brief(&e, u, "2026-12-25"), "");
    EXPECT_PUT(u, p, OKP(ST("ativo")), PROJECTS_OK, "");
    EXPECT_TEXT(today_brief(&e, u, "2026-12-25"), "a:3");

    /* Ordem: data prevista e, em empate, criação; avulsa tem projeto_nome nulo. */
    CHECK_INT_EQ(pf_task(&e, u, B("b", NULL, "2026-12-22", NULL, "2026-12-20"), NULL, NULL), PROJECTS_OK);
    CHECK_INT_EQ(pf_task(&e, u, B("c", NULL, "2026-12-01", NULL, "2026-12-20"), id, NULL), PROJECTS_OK);
    CHECK_INT_EQ(pf_task(&e, u, B("d", p, "2026-12-22", NULL, "2026-12-19"), NULL, NULL), PROJECTS_OK);
    CHECK_INT_EQ(pf_task(&e, u, B("e", p, "2026-12-26", NULL, "2026-12-19"), NULL, NULL), PROJECTS_OK);
    EXPECT_TEXT(today_brief(&e, u, "2026-12-25"), "c:24 a:3 b:3 d:3");
    char *txt = pf_today_text(&e, u, "2026-12-01");
    CHECK(txt != NULL && strstr(txt, id) != NULL &&
          strstr(txt, "\"projeto_nome\":null,\"dias_atraso\":0}]") != NULL);
    free(txt);
    CHECK(pf_same_after_forget(&e, u));

    /* Virada de ano e 29 de fevereiro. */
    char w[17];
    CHECK_INT_EQ(hf_new_user(&e, w), 0);
    CHECK_INT_EQ(pf_task(&e, w, B("ano", NULL, "2026-12-31", NULL, "2026-12-20"), NULL, NULL), PROJECTS_OK);
    EXPECT_TEXT(today_brief(&e, w, "2027-01-01"), "ano:1");
    CHECK_INT_EQ(pf_task(&e, w, B("bis", NULL, "2028-02-28", NULL, "2026-12-20"), NULL, NULL), PROJECTS_OK);
    EXPECT_TEXT(today_brief(&e, w, "2028-02-29"), "ano:425 bis:1");
    EXPECT_TEXT(today_brief(&e, w, "2028-03-01"), "ano:426 bis:2");
    hf_close(&e);
}

/* ------------------------------------------------------------------------------------ */
/* Histórico de escopo                                                                   */

SUITE(projects_history) {
    hf_env e;
    CHECK_INT_EQ(hf_open(&e), 0);
    char u[17], p[17], q[17], t[5][17], want[1024];
    CHECK_INT_EQ(hf_new_user(&e, u), 0);
    pf_new_project(&e, u, p);
    pf_new_project(&e, u, q);
#define HIST(pid, data, desde, ate, c, tot, serie)                                        \
    do {                                                                                  \
        snprintf(want, sizeof want,                                                       \
                 "{\"v\":1,\"projeto_id\":\"%s\",\"data\":\"" data "\",\"inicio\":\"2026-12-01\"," \
                 "\"prazo\":\"2026-12-31\",\"dias_desde_inicio\":%d,\"dias_ate_prazo\":%d," \
                 "\"concluidas\":%d,\"total\":%d,\"serie\":[%s]}",                        \
                 pid, desde, ate, c, tot, serie);                                         \
        EXPECT_TEXT(pf_history_text(&e, u, pid, data), want);                             \
    } while (0)
#define PT(d, c, t) "{\"data\":\"2026-12-" d "\",\"concluidas\":" #c ",\"total\":" #t "}"

    /* Sem tarefas; posição com sinal (US4.6). */
    HIST(p, "2026-12-11", 10, 20, 0, 0, "");
    HIST(p, "2027-01-02", 32, -2, 0, 0, "");
    HIST(p, "2026-11-30", -1, 31, 0, 0, "");

    /* US4.1, com tudo anotado depois (retroativo) e fora de ordem entre tarefas. */
    pf_new_task(&e, u, p, NULL, "2026-12-05", t[3]);
    pf_new_task(&e, u, p, NULL, "2026-12-05", t[4]);
    for (int i = 0; i < 3; i++) pf_new_task(&e, u, p, NULL, "2026-12-01", t[i]);
    EXPECT_TPUT(u, t[0], B("T", p, NULL, "concluida", "2026-12-03"), PROJECTS_OK, "");
    HIST(p, "2026-12-10", 9, 21, 1, 5, PT("01", 0, 3) "," PT("03", 1, 3) "," PT("05", 1, 5));
    /* US4.7: corte por data, também na situação devolvida. */
    HIST(p, "2026-12-04", 3, 27, 1, 3, PT("01", 0, 3) "," PT("03", 1, 3));
    HIST(p, "2026-12-01", 0, 30, 0, 3, PT("01", 0, 3));

    /* Editar título ou data prevista não muda a série, nem com outra data. */
    EXPECT_TPUT(u, t[1], B("Outro", p, "2026-12-30", "aberta", "2026-12-09"), PROJECTS_OK, "");
    HIST(p, "2026-12-10", 9, 21, 1, 5, PT("01", 0, 3) "," PT("03", 1, 3) "," PT("05", 1, 5));
    CHECK(pf_same_after_forget(&e, u));

    /* US4.4: concluída movida; hábitos vinculados não entram. */
    EXPECT_TPUT(u, t[0], B("T", q, NULL, "concluida", "2026-12-08"), PROJECTS_OK, "");
    HIST(p, "2026-12-10", 9, 21, 0, 4,
         PT("01", 0, 3) "," PT("03", 1, 3) "," PT("05", 1, 5) "," PT("08", 0, 4));
    HIST(q, "2026-12-10", 9, 21, 1, 1, PT("08", 1, 1));
    CHECK(pf_same_after_forget(&e, u));

    EXPECT_TEXT(pf_history_text(&e, u, "ffffffffffffffff", "2026-12-10"), "project_not_found");
    EXPECT_TEXT(pf_history_text(&e, u, "x", "2026-12-10"), "project_not_found");
    hf_close(&e);
}

/* ------------------------------------------------------------------------------------ */
/* Vínculo com hábitos                                                                   */

/* Hábito a perder; pid NULL = sem vínculo; resto = chaves extras. Buffer estático. */
static const char *habit_body(const char *nome, const char *tipo, const char *pid, const char *resto) {
    static char b[512];
    char proj[64] = "";
    if (pid != NULL) snprintf(proj, sizeof proj, ",\"projeto_id\":\"%s\"", pid);
    snprintf(b, sizeof b, "{\"nome\":\"%s\",\"direcao\":\"perder\",\"tipo_medida\":\"%s\"%s%s}", nome, tipo,
             proj, resto);
    return b;
}
#define ARQ ",\"arquivado\":false"

/* Nomes dos hábitos vinculados, separados por espaço, ou o código de erro (free). */
static char *linked(hf_env *e, const char *uid, const char *pid) {
    json_value *out = NULL;
    habits_result r = habits_linked(e->h, uid, pid, &out);
    if (r != HABITS_OK) {
        CHECK(out == NULL);
        return strdup(habits_result_code(r));
    }
    char *s = NULL;
    size_t l;
    FILE *f = open_memstream(&s, &l);
    for (size_t i = 0; i < json_array_len(out); i++)
        fprintf(f, "%s%s", i ? " " : "",
                json_string(json_object_get(json_array_get(out, i), "nome"), NULL));
    fclose(f);
    json_free(out);
    return s;
}

SUITE(projects_habits) {
    hf_env e;
    CHECK_INT_EQ(hf_open(&e), 0);
    char u[17], v[17], p[17], q[17], pv[17], h[17], h2[17], t[17];
    CHECK_INT_EQ(hf_new_user(&e, u), 0);
    CHECK_INT_EQ(hf_new_user(&e, v), 0);
    pf_new_project(&e, u, p);
    pf_new_project(&e, u, q);
    pf_new_project(&e, v, pv);

    /* Criar com projeto existente, em qualquer status; os vinculados em ordem de criação. */
    CHECK_INT_EQ(hf_create(&e, u, habit_body("A", "duracao", p, ""), h), HABITS_OK);
    CHECK_INT_EQ(hf_create(&e, u, habit_body("B", "feito", NULL, ""), h2), HABITS_OK);
    EXPECT_PUT(u, p, OKP(ST("abandonado")), PROJECTS_OK, "");
    CHECK_INT_EQ(hf_create(&e, u, habit_body("C", "feito", p, ""), NULL), HABITS_OK);
    EXPECT_TEXT(linked(&e, u, p), "A C");
    EXPECT_TEXT(linked(&e, u, q), "");
    EXPECT_TEXT(linked(&e, u, "x"), "");

    /* US5.3: inexistente ou de outro usuário, sem gravar nada. */
    size_t len;
    char *antes = hf_read(&e, u, "habitos.json", &len);
    const char *ruins[] = {"ffffffffffffffff", pv};
    for (int i = 0; i < 2; i++) {
        habits_error er = {{0}};
        json_value *b = hf_parse(habit_body("X", "feito", ruins[i], "")), *out = NULL;
        CHECK_INT_EQ(habits_create(e.h, u, b, &out, &er), HABITS_ERR_INVALID_PROJECT);
        CHECK_STR_EQ(er.campo, "projeto_id");
        CHECK(out == NULL);
        json_free(b);
        CHECK_INT_EQ(hf_update(&e, u, h2, habit_body("X", "feito", ruins[i], ARQ), &er), HABITS_ERR_INVALID_PROJECT);
        CHECK_STR_EQ(er.campo, "projeto_id");
    }
    CHECK(pf_file_is(&e, u, "habitos.json", antes, len));
    free(antes);

    /* US5.2: registros não mexem em contagens nem no histórico. */
    pf_new_task(&e, u, p, NULL, "2026-12-10", t);
    char *foto = pf_snapshot(&e, u);
    CHECK_INT_EQ(hf_add(&e, u, h, "{\"data\":\"2026-12-20\",\"valor\":30}", NULL), HABITS_OK);
    EXPECT_TEXT(pf_snapshot(&e, u), foto);
    free(foto);

    /* Precedência: 404 → invalid_project → habit_locked (A já tem registro). */
    CHECK_INT_EQ(hf_update(&e, u, "ffffffffffffffff", habit_body("A", "feito", pv, ARQ), NULL), HABITS_ERR_HABIT_NOT_FOUND);
    CHECK_INT_EQ(hf_update(&e, u, h, habit_body("A", "feito", pv, ARQ), NULL), HABITS_ERR_INVALID_PROJECT);
    CHECK_INT_EQ(hf_update(&e, u, h, habit_body("A", "feito", p, ARQ), NULL), HABITS_ERR_HABIT_LOCKED);
    /* Mudar e tirar o vínculo. */
    CHECK_INT_EQ(hf_update(&e, u, h, habit_body("A", "duracao", q, ARQ), NULL), HABITS_OK);
    EXPECT_TEXT(linked(&e, u, p), "C");
    EXPECT_TEXT(linked(&e, u, q), "A");
    CHECK(hf_same_after_forget(&e, u));
    EXPECT_TEXT(linked(&e, u, q), "A");
    CHECK_INT_EQ(hf_update(&e, u, h, habit_body("A", "duracao", NULL, ARQ), NULL), HABITS_OK);
    EXPECT_TEXT(linked(&e, u, q), "");
    /* Arquivado continua vinculado. */
    CHECK_INT_EQ(hf_update(&e, u, h, habit_body("A", "duracao", q, ARQ), NULL), HABITS_OK);
    json_value *out = NULL;
    CHECK_INT_EQ(habits_archive(e.h, u, h, &out), HABITS_OK);
    json_free(out);
    EXPECT_TEXT(linked(&e, u, q), "A");

    /* Hábito antigo com projeto inexistente: legível, registrável e arquivável; o PUT exige correção. */
    char w[17];
    CHECK_INT_EQ(hf_new_user(&e, w), 0);
    static const char velho[] =
        "{\"v\":1,\"habitos\":[{\"id\":\"0000000000000001\",\"nome\":\"V\",\"direcao\":\"perder\","
        "\"tipo_medida\":\"feito\",\"parametros\":{},\"projeto_id\":\"a1b2c3d4e5f60718\","
        "\"preset\":\"personalizado\",\"arquivado\":false}]}";
    CHECK_INT_EQ(hf_write(&e, w, "habitos.json", velho, sizeof velho - 1), 0);
    const char *hw = "0000000000000001";
    char *s = hf_snapshot(&e, w);
    CHECK(s != NULL && strstr(s, "a1b2c3d4e5f60718") != NULL);
    free(s);
    CHECK_INT_EQ(hf_add(&e, w, hw, "{\"data\":\"2026-12-20\",\"valor\":true}", NULL), HABITS_OK);
    CHECK_INT_EQ(hf_update(&e, w, hw, habit_body("V2", "feito", "a1b2c3d4e5f60718", ARQ), NULL), HABITS_ERR_INVALID_PROJECT);
    CHECK_INT_EQ(habits_archive(e.h, w, hw, &out), HABITS_OK);
    json_free(out);
    CHECK_INT_EQ(hf_update(&e, w, hw, habit_body("V2", "feito", NULL, ARQ), NULL), HABITS_OK);

    /* projetos.json danificado: só atinge hábitos com projeto_id. */
    CHECK_INT_EQ(hf_write(&e, w, "projetos.json", "{\"v\":2}", 7), 0);
    projects_test_forget(e.p, w);
    CHECK_INT_EQ(hf_create(&e, w, habit_body("S", "feito", NULL, ""), NULL), HABITS_OK);
    CHECK_INT_EQ(hf_update(&e, w, hw, habit_body("V3", "feito", NULL, ARQ), NULL), HABITS_OK);
    CHECK_INT_EQ(hf_create(&e, w, habit_body("S", "feito", p, ""), NULL), HABITS_ERR_PROJECTS_UNREADABLE);
    CHECK_INT_EQ(hf_update(&e, w, hw, habit_body("V4", "feito", p, ARQ), NULL), HABITS_ERR_PROJECTS_UNREADABLE);
    CHECK_STR_EQ(habits_result_code(HABITS_ERR_PROJECTS_UNREADABLE), "projects_unreadable");
    CHECK_INT_EQ(habits_result_status(HABITS_ERR_PROJECTS_UNREADABLE), 500);
    CHECK(pf_file_is(&e, w, "projetos.json", "{\"v\":2}", 7));
    hf_close(&e);
}
