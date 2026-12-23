/*
 * test_projects_concurrency.c — projetos, tarefas e hábitos sob uso simultâneo contra o servidor
 * real (projects_concurrency). As threads só fazem requisições e guardam resultados; todas as
 * verificações acontecem na thread principal, depois do join.
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "harness.h"
#include "projects_fixture.h"

#define JSON "application/json"
#define MAX_REPS 10
#define MAX_JOBS 16

typedef struct {
    hf_env *e;
    const char *cookie;
    const char *method; /* NULL = encadeado: projeto novo, tarefa nele, hábito nele */
    char target[160];
    char body[320];
    int reps;
    pthread_barrier_t *bar;
    /* resultados */
    int status[MAX_REPS];
    char ids[MAX_REPS][17]; /* da tarefa, ou do projeto no encadeado */
} job;

/* Uma requisição; copia para id o id de projeto, tarefa ou hábito da resposta ("" se não houver). */
static int request(job *j, const char *method, const char *target, const char *body, char id[17]) {
    net_response *r = hf_req(j->e->port, method, target, JSON, body, j->cookie);
    int st = r ? r->status : 0;
    json_value *v = hf_body(r);
    static const char *const keys[] = {"projeto", "tarefa", "habito"};
    id[0] = '\0';
    for (int i = 0; i < 3; i++) {
        const char *s = json_string(json_object_get(json_object_get(v, keys[i]), "id"), NULL);
        if (s != NULL) snprintf(id, 17, "%s", s);
    }
    json_free(v);
    net_response_free(r);
    return st;
}

#define PROJETO                                                                           \
    "{\"nome\":\"N\",\"escopo\":\"x\",\"inicio\":\"2026-12-01\",\"prazo\":\"2026-12-31\"}"

/* Cria um projeto e já vincula uma tarefa e um hábito a ele; 201 só se os três derem certo. */
static int chain(job *j, char id[17]) {
    char body[320], outro[17];
    int st = request(j, "POST", "/api/projects", PROJETO, id);
    if (st != 201) return st;
    snprintf(body, sizeof body,
             "{\"titulo\":\"t\",\"projeto_id\":\"%s\",\"data_prevista\":\"2026-12-20\","
             "\"data_evento\":\"2026-12-20\"}", id);
    st = request(j, "POST", "/api/tasks", body, outro);
    if (st != 201) return st;
    snprintf(body, sizeof body,
             "{\"nome\":\"h\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\",\"projeto_id\":\"%s\"}", id);
    return request(j, "POST", "/api/habits", body, outro);
}

static void *run_job(void *arg) {
    job *j = arg;
    pthread_barrier_wait(j->bar);
    for (int i = 0; i < j->reps; i++)
        j->status[i] = j->method == NULL ? chain(j, j->ids[i])
                                         : request(j, j->method, j->target, j->body[0] ? j->body : NULL, j->ids[i]);
    return NULL;
}

typedef struct {
    job js[MAX_JOBS];
    int n;
} batch;

static void add(batch *b, hf_env *e, const char *cookie, const char *method, const char *target,
                const char *body, int reps) {
    job *j = &b->js[b->n++];
    memset(j, 0, sizeof *j);
    j->e = e;
    j->cookie = cookie;
    j->method = method;
    snprintf(j->target, sizeof j->target, "%s", target ? target : "");
    snprintf(j->body, sizeof j->body, "%s", body ? body : "");
    j->reps = reps;
}

/* Roda os jobs em paralelo, largando juntos, e espera todos. */
static void run(batch *b) {
    pthread_t th[MAX_JOBS];
    pthread_barrier_t bar;
    pthread_barrier_init(&bar, NULL, (unsigned)b->n);
    for (int i = 0; i < b->n; i++) {
        b->js[i].bar = &bar;
        if (pthread_create(&th[i], NULL, run_job, &b->js[i]) != 0) abort();
    }
    for (int i = 0; i < b->n; i++) pthread_join(th[i], NULL);
    pthread_barrier_destroy(&bar);
}

/* Respostas do job diferentes de want. */
static int others(const job *j, int want) {
    int n = 0;
    for (int i = 0; i < j->reps; i++) n += j->status[i] != want;
    return n;
}

static size_t count(json_value *doc, const char *key) {
    size_t n = json_array_len(json_object_get(doc, key));
    json_free(doc);
    return n;
}

static size_t count_tasks(hf_env *e, const char *uid) {
    json_value *out = NULL;
    CHECK_INT_EQ(tasks_list(e->p, uid, NULL, &out), PROJECTS_OK);
    return count(out, "tarefas");
}

SUITE(projects_concurrency) {
    hf_env e;
    CHECK_INT_EQ(hf_open(&e), 0);
    CHECK_INT_EQ(hf_serve(&e), 0);
    const char *cookies[] = {e.ana_cookie, e.bia_cookie}, *uids[] = {e.ana, e.bia};
    char p[2][17], t[160], body[320];
    for (int u = 0; u < 2; u++) pf_new_project(&e, uids[u], p[u]);
    static batch b;

    /* US7.1: 50 tarefas em paralelo → 50 tarefas com IDs distintos. */
    b.n = 0;
    snprintf(body, sizeof body, "{\"titulo\":\"T\",\"projeto_id\":\"%s\",\"data_evento\":\"2026-12-10\"}", p[0]);
    for (int i = 0; i < 10; i++) add(&b, &e, cookies[0], "POST", "/api/tasks", body, 5);
    run(&b);
    char ids[50][17];
    int dup = 0;
    for (int i = 0; i < 10; i++) {
        CHECK_INT_EQ(others(&b.js[i], 201), 0);
        for (int k = 0; k < 5; k++) memcpy(ids[i * 5 + k], b.js[i].ids[k], 17);
    }
    for (int i = 0; i < 50; i++)
        for (int k = i + 1; k < 50; k++) dup += strcmp(ids[i], ids[k]) == 0;
    CHECK_INT_EQ(dup, 0);
    CHECK_INT_EQ(count_tasks(&e, e.ana), 50);
    CHECK_INT_EQ(pf_log_lines(&e, e.ana), 50);

    /* US7.2: duas conclusões iguais ao mesmo tempo → 200 nas duas e um evento só, repetido. */
    for (int rep = 0; rep < 20; rep++) {
        size_t antes = pf_log_lines(&e, e.ana);
        b.n = 0;
        snprintf(t, sizeof t, "/api/tasks/%.16s", ids[rep]);
        for (int i = 0; i < 2; i++)
            add(&b, &e, cookies[0], "PUT", t, pf_task_body("T", p[0], NULL, "concluida", "2026-12-11"), 1);
        run(&b);
        CHECK_INT_EQ(b.js[0].status[0], 200);
        CHECK_INT_EQ(b.js[1].status[0], 200);
        CHECK_INT_EQ(pf_log_lines(&e, e.ana), antes + 1);
    }

    /* Primeira carga do estado disputada por várias threads. */
    projects_test_forget(e.p, e.ana);
    habits_test_forget(e.h, e.ana);
    b.n = 0;
    for (int i = 0; i < 6; i++)
        add(&b, &e, cookies[0], "GET", i % 2 ? "/api/tasks" : "/api/today?date=2026-12-20", NULL, 2);
    run(&b);
    for (int i = 0; i < 6; i++) CHECK_INT_EQ(others(&b.js[i], 200), 0);

    /* US7.3: projetos, tarefas e hábitos dos dois usuários, com leituras compostas no meio. */
    b.n = 0;
    for (int u = 0; u < 2; u++) {
        const char *ck = cookies[u];
        add(&b, &e, ck, NULL, NULL, NULL, 5); /* projeto novo + tarefa + hábito */
        add(&b, &e, ck, "POST", "/api/tasks", pf_task_body("n", p[u], "2026-12-20", NULL, "2026-12-12"), 10);
        snprintf(body, sizeof body,
                 "{\"nome\":\"P\",\"escopo\":\"e%d\",\"inicio\":\"2026-12-01\",\"prazo\":\"2026-12-31\","
                 "\"status\":\"ativo\"}", u);
        snprintf(t, sizeof t, "/api/projects/%s", p[u]);
        add(&b, &e, ck, "PUT", t, body, 5);
        add(&b, &e, ck, "GET", t, NULL, 10);
        snprintf(t, sizeof t, "/api/projects/%s/history?date=2026-12-20", p[u]);
        add(&b, &e, ck, "GET", t, NULL, 10);
        add(&b, &e, ck, "GET", "/api/today?date=2026-12-20", NULL, 10);
    }
    run(&b);
    for (int i = 0; i < b.n; i++) {
        const job *j = &b.js[i];
        bool cria = j->method == NULL || strcmp(j->method, "POST") == 0;
        CHECK_INT_EQ(others(j, cria ? 201 : 200), 0);
    }
    for (int u = 0; u < 2; u++) {
        json_value *out = NULL;
        CHECK_INT_EQ(count_tasks(&e, uids[u]), (u == 0 ? 50 : 0) + 15);
        CHECK_INT_EQ(projects_list(e.p, uids[u], &out), PROJECTS_OK);
        CHECK_INT_EQ(count(out, "projetos"), 6);
        CHECK_INT_EQ(habits_list(e.h, uids[u], &out), HABITS_OK);
        CHECK_INT_EQ(count(out, "habitos"), 5);
        /* Cada projeto encadeado ficou com a sua tarefa e o seu hábito. */
        for (int k = 0; k < 5; k++) {
            const char *pid = b.js[u * 6].ids[k];
            char *g = pf_get_text(&e, uids[u], pid);
            CHECK(g != NULL && strstr(g, "\"tarefas\":{\"concluidas\":0,\"total\":1}") != NULL);
            free(g);
            CHECK_INT_EQ(habits_linked(e.h, uids[u], pid, &out), HABITS_OK);
            CHECK_INT_EQ(json_array_len(out), 1);
            json_free(out);
        }
        /* Ao final, memória = disco. */
        CHECK(pf_same_after_forget(&e, uids[u]));
        CHECK(hf_same_after_forget(&e, uids[u]));
    }
    hf_close(&e);
}
