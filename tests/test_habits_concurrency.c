/*
 * test_habits_concurrency.c — hábitos sob uso simultâneo contra o servidor real
 * (habits_concurrency). As threads só fazem requisições e guardam resultados; todas as
 * verificações acontecem na thread principal, depois do join.
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "habits_fixture.h"
#include "harness.h"

#define JSON "application/json"

typedef struct {
    hf_env *e;
    const char *cookie;
    const char *method;
    char target[160];
    char body[256];
    int reps;
    pthread_barrier_t *bar;
    /* resultados */
    int status[64];
    char ids[64][17];
} job;

static void *run_job(void *arg) {
    job *j = arg;
    if (j->bar) pthread_barrier_wait(j->bar);
    for (int i = 0; i < j->reps; i++) {
        net_response *r = hf_req(j->e->port, j->method, j->target, JSON,
                                 j->body[0] ? j->body : NULL, j->cookie);
        j->status[i] = r ? r->status : 0;
        j->ids[i][0] = '\0';
        json_value *v = hf_body(r);
        const char *id = json_string(json_object_get(json_object_get(v, "registro"), "id"), NULL);
        if (id == NULL)
            id = json_string(json_object_get(json_object_get(v, "habito"), "id"), NULL);
        if (id != NULL) snprintf(j->ids[i], 17, "%s", id);
        json_free(v);
        net_response_free(r);
    }
    return NULL;
}

static void job_init(job *j, hf_env *e, const char *cookie, const char *method, const char *target,
                     const char *body, int reps, pthread_barrier_t *bar) {
    memset(j, 0, sizeof *j);
    j->e = e;
    j->cookie = cookie;
    j->method = method;
    snprintf(j->target, sizeof j->target, "%s", target);
    snprintf(j->body, sizeof j->body, "%s", body ? body : "");
    j->reps = reps;
    j->bar = bar;
}

/* Roda n jobs em paralelo (com barreira) e espera todos. */
static void run_all(job *js, int n) {
    pthread_t th[32];
    for (int i = 0; i < n; i++) pthread_create(&th[i], NULL, run_job, &js[i]);
    for (int i = 0; i < n; i++) pthread_join(th[i], NULL);
}

static int create_habit(hf_env *e, const char *ck, const char *body, char id[17]) {
    job j;
    job_init(&j, e, ck, "POST", "/api/habits", body, 1, NULL);
    run_job(&j);
    snprintf(id, 17, "%s", j.ids[0]);
    return j.status[0];
}

SUITE(habits_concurrency) {
    hf_env e;
    CHECK_INT_EQ(hf_open(&e), 0);
    CHECK_INT_EQ(hf_serve(&e), 0);
    const char *ana = e.ana_cookie, *bia = e.bia_cookie;
    char h[17], target[160];
    CHECK_INT_EQ(create_habit(&e, ana, "{\"nome\":\"D\",\"direcao\":\"perder\",\"tipo_medida\":\"duracao\"}", h), 201);

    /* 50 registros em paralelo → 50 vigentes com IDs distintos. */
    pthread_barrier_t bar;
    pthread_barrier_init(&bar, NULL, 10);
    job js[16];
    snprintf(target, sizeof target, "/api/habits/%s/entries", h);
    for (int i = 0; i < 10; i++)
        job_init(&js[i], &e, ana, "POST", target, "{\"data\":\"2026-12-20\",\"valor\":1}", 5, &bar);
    run_all(js, 10);
    pthread_barrier_destroy(&bar);
    char ids[50][17];
    int ok = 0;
    for (int i = 0; i < 10; i++)
        for (int k = 0; k < 5; k++) {
            ok += js[i].status[k] == 201;
            memcpy(ids[i * 5 + k], js[i].ids[k], 17);
        }
    CHECK_INT_EQ(ok, 50);
    int dup = 0;
    for (int a = 0; a < 50; a++)
        for (int b = a + 1; b < 50; b++) dup += strcmp(ids[a], ids[b]) == 0;
    CHECK_INT_EQ(dup, 0);
    json_value *out = NULL;
    CHECK_INT_EQ(habits_entries(e.h, e.ana, h, NULL, NULL, &out), HABITS_OK);
    CHECK_INT_EQ(json_array_len(json_object_get(out, "registros")), 50);
    json_free(out);

    /* Exclusão dupla → um 204 e um 409, repetido. */
    for (int rep = 0; rep < 10; rep++) {
        pthread_barrier_init(&bar, NULL, 2);
        snprintf(target, sizeof target, "/api/entries/%.16s", ids[rep]);
        job_init(&js[0], &e, ana, "DELETE", target, NULL, 1, &bar);
        job_init(&js[1], &e, ana, "DELETE", target, NULL, 1, &bar);
        run_all(js, 2);
        pthread_barrier_destroy(&bar);
        int a = js[0].status[0], b = js[1].status[0];
        CHECK((a == 204 && b == 409) || (a == 409 && b == 204));
    }

    /* Primeiro registro × mudança de unidade, ≥ 20 vezes: sempre uma das duas ordens. */
    int first_entry = 0, first_unit = 0;
    for (int rep = 0; rep < 20; rep++) {
        char q[17];
        CHECK_INT_EQ(create_habit(&e, ana, "{\"nome\":\"Q\",\"direcao\":\"perder\",\"tipo_medida\":\"quantidade\","
                                           "\"parametros\":{\"unidade\":\"ml\"}}",
                                  q),
                     201);
        pthread_barrier_init(&bar, NULL, 2);
        snprintf(target, sizeof target, "/api/habits/%s/entries", q);
        job_init(&js[0], &e, ana, "POST", target, "{\"data\":\"2026-12-20\",\"valor\":2}", 1, &bar);
        snprintf(target, sizeof target, "/api/habits/%s", q);
        job_init(&js[1], &e, ana, "PUT", target,
                 "{\"nome\":\"Q\",\"direcao\":\"perder\",\"tipo_medida\":\"quantidade\",\"arquivado\":false,"
                 "\"parametros\":{\"unidade\":\"l\"}}",
                 1, &bar);
        run_all(js, 2);
        pthread_barrier_destroy(&bar);
        CHECK_INT_EQ(js[0].status[0], 201);
        int put = js[1].status[0];
        CHECK(put == 200 || put == 409);
        CHECK_INT_EQ(habits_get(e.h, e.ana, q, &out), HABITS_OK);
        const char *uni = json_string(
            json_object_get(json_object_get(json_object_get(out, "habito"), "parametros"), "unidade"), NULL);
        CHECK_STR_EQ(uni, put == 200 ? "l" : "ml");
        json_free(out);
        if (put == 200) first_unit++;
        else first_entry++;
    }
    CHECK_INT_EQ(first_entry + first_unit, 20);

    /* Primeira carga do estado disputada por várias threads. */
    habits_test_forget(e.h, e.ana);
    pthread_barrier_init(&bar, NULL, 8);
    for (int i = 0; i < 8; i++) job_init(&js[i], &e, ana, "GET", "/api/habits", NULL, 2, &bar);
    run_all(js, 8);
    pthread_barrier_destroy(&bar);
    for (int i = 0; i < 8; i++) CHECK(js[i].status[0] == 200 && js[i].status[1] == 200);
    habits_test_forget(e.h, e.ana);
    pthread_barrier_init(&bar, NULL, 6);
    snprintf(target, sizeof target, "/api/habits/%s/entries", h);
    for (int i = 0; i < 6; i++) job_init(&js[i], &e, ana, "GET", target, NULL, 1, &bar);
    run_all(js, 6);
    pthread_barrier_destroy(&bar);
    for (int i = 0; i < 6; i++) CHECK_INT_EQ(js[i].status[0], 200);

    /* Leituras (today, calendar, series) durante escritas; e dois usuários ao mesmo tempo. */
    char hb[17];
    CHECK_INT_EQ(create_habit(&e, bia, "{\"nome\":\"B\",\"direcao\":\"criar\",\"tipo_medida\":\"escala\","
                                       "\"frequencia\":{\"tipo\":\"diaria\"}}",
                              hb),
                 201);
    pthread_barrier_init(&bar, NULL, 7);
    snprintf(target, sizeof target, "/api/habits/%s/entries", h);
    job_init(&js[0], &e, ana, "POST", target, "{\"data\":\"2026-12-19\",\"valor\":3}", 10, &bar);
    job_init(&js[1], &e, ana, "GET", "/api/today?date=2026-12-19", NULL, 10, &bar);
    snprintf(target, sizeof target, "/api/habits/%s/calendar?from=2026-12-01&to=2026-12-31", h);
    job_init(&js[2], &e, ana, "GET", target, NULL, 10, &bar);
    snprintf(target, sizeof target, "/api/habits/%s/series?bucket=week&from=2026-12-01&to=2026-12-31", h);
    job_init(&js[3], &e, ana, "GET", target, NULL, 10, &bar);
    snprintf(target, sizeof target, "/api/habits/%s/entries", hb);
    job_init(&js[4], &e, bia, "POST", target, "{\"data\":\"2026-12-19\",\"valor\":4}", 10, &bar);
    job_init(&js[5], &e, bia, "GET", "/api/today?date=2026-12-19", NULL, 10, &bar);
    job_init(&js[6], &e, bia, "POST", "/api/habits",
             "{\"nome\":\"N\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\"}", 5, &bar);
    run_all(js, 7);
    pthread_barrier_destroy(&bar);
    for (int k = 0; k < 10; k++) {
        CHECK_INT_EQ(js[0].status[k], 201);
        CHECK_INT_EQ(js[1].status[k], 200);
        CHECK_INT_EQ(js[2].status[k], 200);
        CHECK_INT_EQ(js[3].status[k], 200);
        CHECK_INT_EQ(js[4].status[k], 201);
        CHECK_INT_EQ(js[5].status[k], 200);
        if (k < 5) CHECK_INT_EQ(js[6].status[k], 201);
    }
    CHECK_INT_EQ(habits_entries(e.h, e.bia, hb, NULL, NULL, &out), HABITS_OK);
    CHECK_INT_EQ(json_array_len(json_object_get(out, "registros")), 10);
    json_free(out);
    CHECK_INT_EQ(habits_list(e.h, e.bia, &out), HABITS_OK);
    CHECK_INT_EQ(json_array_len(json_object_get(out, "habitos")), 6);
    json_free(out);

    /* Ao final, memória = disco. */
    CHECK(hf_same_after_forget(&e, e.ana));
    CHECK(hf_same_after_forget(&e, e.bia));
    hf_close(&e);
}
