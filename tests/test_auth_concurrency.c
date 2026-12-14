/*
 * test_auth_concurrency.c — concorrência de auth e storage (suites auth_concurrency e
 * storage_concurrency; SC-004, SC-005, FR-034–FR-036).
 *
 * Regra do harness: threads auxiliares só guardam resultados em structs próprias; a thread
 * principal faz os CHECK depois do join.
 */
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "auth_fixture.h"
#include "cli.h"
#include "fixtures.h"
#include "harness.h"
#include "net_util.h"

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define SANITIZED 1
#else
#define SANITIZED 0
#endif

static const char PW[] = "senha-de-teste-1";

static server *start_server(af_env *env, fixture *fx, unsigned threads) {
    if (fixture_create(fx) != 0) return NULL;
    server_config sc;
    server_config_default(&sc);
    sc.port = 0;
    sc.log = NULL;
    sc.threads = threads;
    sc.web_root = fx->web_root;
    sc.vendor_root = fx->vendor_root;
    sc.read_timeout_ms = 5000;
    sc.request_deadline_ms = 10000;
    sc.auth = env->a;
    sc.storage = env->st;
    server *s = NULL;
    if (server_start(&sc, &s) != 0) return NULL;
    return s;
}

/* ------------------------------------------------------------------------------------ */
/* 20 cadastros simultâneos do mesmo nome                                                */

#define REG_THREADS 20

typedef struct {
    uint16_t port;
    const char *name;
    pthread_barrier_t *barrier;
    int status;
} reg_job;

static void *reg_main(void *arg) {
    reg_job *j = arg;
    char body[128], buf[512];
    int bl = snprintf(body, sizeof body, "{\"username\":\"%s\",\"password\":\"%s\"}", j->name, PW);
    int n = snprintf(buf, sizeof buf,
                     "POST /api/auth/register HTTP/1.1\r\nHost: h\r\nContent-Type: "
                     "application/json\r\nContent-Length: %d\r\n\r\n%s",
                     bl, body);
    pthread_barrier_wait(j->barrier);
    net_response *r = net_request(j->port, buf, (size_t)n);
    j->status = r ? r->status : 0;
    net_response_free(r);
    return NULL;
}

static size_t count_occurrences(const char *hay, const char *needle) {
    size_t n = 0;
    for (const char *p = hay; hay && (p = strstr(p, needle)) != NULL; p++) n++;
    return n;
}

/* ------------------------------------------------------------------------------------ */
/* Logins com Argon2i real enquanto health/me são medidos                                */

#define LOGINS 8

typedef struct {
    auth *a;
    char name[24];
    pthread_barrier_t *barrier;
    auth_result result;
} login_job;

static void *login_main(void *arg) {
    login_job *j = arg;
    char tok[AUTH_TOKEN_HEX_LEN + 1];
    pthread_barrier_wait(j->barrier);
    j->result = auth_login(j->a, j->name, strlen(j->name), (const uint8_t *)PW, strlen(PW), NULL,
                           tok, NULL);
    return NULL;
}

typedef struct {
    uint16_t port;
    const char *cookie_header; /* "Cookie: ...\r\n" */
    atomic_bool *stop;
    int samples, failures;
    double worst_ms;
} probe_job;

static void *probe_main(void *arg) {
    probe_job *j = arg;
    char me[256];
    snprintf(me, sizeof me, "GET /api/auth/me HTTP/1.1\r\nHost: h\r\n%s\r\n", j->cookie_header);
    const char *health = "GET /api/health HTTP/1.1\r\nHost: h\r\n\r\n";
    while (!atomic_load(j->stop)) {
        for (int k = 0; k < 2; k++) {
            double t0 = net_now_ms();
            net_response *r = net_request_str(j->port, k == 0 ? health : me);
            double dt = net_now_ms() - t0;
            if (r == NULL || r->status != 200) j->failures++;
            if (dt > j->worst_ms) j->worst_ms = dt;
            j->samples++;
            net_response_free(r);
        }
        net_sleep_ms(20);
    }
    return NULL;
}

SUITE(auth_concurrency) {
    /* SC-005: 20 cadastros simultâneos do mesmo nome, 5 vezes. */
    af_env env;
    auth_config cfg;
    memset(&env, 0, sizeof env);
    af_config(&cfg, &env, false);
    cfg.allow_signup = true;
    CHECK_INT_EQ(af_open(&env, &cfg), 0);
    fixture fx;
    memset(&fx, 0, sizeof fx);
    server *s = env.a ? start_server(&env, &fx, 8) : NULL;
    CHECK(s != NULL);
    if (s != NULL) {
        for (int round = 0; round < 5; round++) {
            char name[24];
            snprintf(name, sizeof name, "nome%d", round);
            pthread_barrier_t barrier;
            pthread_barrier_init(&barrier, NULL, REG_THREADS);
            reg_job jobs[REG_THREADS];
            pthread_t th[REG_THREADS];
            for (int i = 0; i < REG_THREADS; i++) {
                jobs[i] = (reg_job){.port = server_port(s), .name = name, .barrier = &barrier};
                pthread_create(&th[i], NULL, reg_main, &jobs[i]);
            }
            int created = 0, taken = 0;
            for (int i = 0; i < REG_THREADS; i++) {
                pthread_join(th[i], NULL);
                if (jobs[i].status == 201) created++;
                else if (jobs[i].status == 409) taken++;
            }
            pthread_barrier_destroy(&barrier);
            CHECK_INT_EQ(created, 1);
            CHECK_INT_EQ(taken, REG_THREADS - 1);
            char p[256], needle[64];
            snprintf(p, sizeof p, "%s/users.json", env.dir);
            snprintf(needle, sizeof needle, "\"username\":\"%s\"", name);
            char *idx = fx_read_file(p, NULL);
            CHECK_INT_EQ(count_occurrences(idx, needle), 1);
            free(idx);
        }
        server_stop(s);
    }
    fixture_destroy(&fx);
    af_close(&env);

    /* SC-004: 8 logins simultâneos com Argon2i real (contas diferentes) enquanto outra thread
     * mede /api/health e /api/auth/me a cada 20 ms. Os logins chamam auth_login direto: o pool
     * HTTP tem no máximo 8 workers, e 8 logins via HTTP ocupariam todas (ver relatório da
     * feature); aqui o que se verifica é que o Argon2i não segura nenhum lock nem impede o
     * servidor de responder. */
    memset(&env, 0, sizeof env);
    auth_config_default(&cfg);
    CHECK_INT_EQ(af_open(&env, &cfg), 0);
    memset(&fx, 0, sizeof fx);
    s = env.a ? start_server(&env, &fx, 4) : NULL;
    CHECK(s != NULL);
    if (s != NULL) {
        /* Contas criadas com custo real (antes da medição). */
        for (int i = 0; i < LOGINS; i++) {
            char name[24];
            snprintf(name, sizeof name, "conta%d", i);
            CHECK_INT_EQ(af_add_user(&env, name, PW, NULL), AUTH_OK);
        }
        double t0 = net_now_ms();
        char tok[AUTH_TOKEN_HEX_LEN + 1];
        CHECK_INT_EQ(auth_login(env.a, "conta0", 6, (const uint8_t *)PW, strlen(PW), NULL, tok,
                                NULL),
                     AUTH_OK);
        double one_login = net_now_ms() - t0;
        if (!SANITIZED) CHECK(one_login < 1000.0); /* SC-004, primeira parte */
        char cookie[128];
        snprintf(cookie, sizeof cookie, "Cookie: notchlog_session=%s\r\n", tok);

        atomic_bool stop;
        atomic_init(&stop, false);
        probe_job probe = {.port = server_port(s), .cookie_header = cookie, .stop = &stop};
        pthread_t pth;
        pthread_create(&pth, NULL, probe_main, &probe);
        net_sleep_ms(60); /* algumas amostras antes */

        pthread_barrier_t barrier;
        pthread_barrier_init(&barrier, NULL, LOGINS);
        login_job jobs[LOGINS];
        pthread_t th[LOGINS];
        for (int i = 0; i < LOGINS; i++) {
            jobs[i] = (login_job){.a = env.a, .barrier = &barrier};
            snprintf(jobs[i].name, sizeof jobs[i].name, "conta%d", i);
            pthread_create(&th[i], NULL, login_main, &jobs[i]);
        }
        int ok = 0;
        for (int i = 0; i < LOGINS; i++) {
            pthread_join(th[i], NULL);
            if (jobs[i].result == AUTH_OK) ok++;
        }
        pthread_barrier_destroy(&barrier);
        atomic_store(&stop, true);
        pthread_join(pth, NULL);
        CHECK_INT_EQ(ok, LOGINS);
        CHECK(probe.samples >= 4);
        CHECK_INT_EQ(probe.failures, 0);
        if (!SANITIZED) {
            CHECK(probe.worst_ms < 100.0);
            if (probe.worst_ms >= 100.0)
                fprintf(stderr, "  pior latência durante os logins: %.1f ms\n", probe.worst_ms);
        }
        server_stop(s);
    }
    fixture_destroy(&fx);
    af_close(&env);

    /* Argon2i fora de lock: cadastro (HTTP), login (HTTP e direto) e user-add. */
    unsigned long before = auth_test_lock_violations();
    memset(&env, 0, sizeof env);
    af_config(&cfg, &env, false);
    cfg.allow_signup = true;
    CHECK_INT_EQ(af_open(&env, &cfg), 0);
    memset(&fx, 0, sizeof fx);
    s = env.a ? start_server(&env, &fx, 4) : NULL;
    CHECK(s != NULL);
    if (s != NULL) {
        char body[128], buf[512];
        int bl = snprintf(body, sizeof body, "{\"username\":\"ana\",\"password\":\"%s\"}", PW);
        const char *paths[] = {"/api/auth/register", "/api/auth/login", "/api/auth/register"};
        for (int i = 0; i < 3; i++) {
            int n = snprintf(buf, sizeof buf,
                             "POST %s HTTP/1.1\r\nHost: h\r\nContent-Type: application/json\r\n"
                             "Content-Length: %d\r\n\r\n%s",
                             paths[i], bl, body);
            net_response *r = net_request(server_port(s), buf, (size_t)n);
            CHECK(r != NULL);
            net_response_free(r);
        }
        char tok[AUTH_TOKEN_HEX_LEN + 1];
        CHECK_INT_EQ(auth_login(env.a, "ana", 3, (const uint8_t *)"senha-errada-1", 14, NULL,
                                tok, NULL),
                     AUTH_ERR_INVALID_CREDENTIALS);
        CHECK_INT_EQ(auth_login(env.a, "zeca", 4, (const uint8_t *)PW, strlen(PW), NULL, tok,
                                NULL),
                     AUTH_ERR_INVALID_CREDENTIALS);
        server_stop(s);
    }
    fixture_destroy(&fx);
    af_close(&env);
    {
        char *base = fx_data_dir_new();
        char dir[128];
        snprintf(dir, sizeof dir, "%s/d", base ? base : "tmp/x");
        static const char line[] = "senha-de-teste-1\n";
        FILE *in = fmemopen((void *)line, strlen(line), "r");
        FILE *devnull = fopen("/dev/null", "w");
        char *argv[] = {(char *)"user-add", (char *)"--data-dir", dir, (char *)"bia", NULL};
        auth_config kdf;
        auth_config_default(&kdf);
        kdf.kdf_blocks = 8;
        kdf.kdf_passes = 1;
        CHECK_INT_EQ(cli_user_add(4, argv, in, devnull, devnull, false, &kdf), 0);
        fclose(in);
        fclose(devnull);
        if (base) fx_rm_tree(base);
        free(base);
    }
    CHECK_INT_EQ(auth_test_lock_violations() - before, 0);
}

/* ------------------------------------------------------------------------------------ */
/* Anexos concorrentes                                                                   */

#define LOG_THREADS 8
#define LOG_EVENTS 50
#define UID_A "aaaaaaaaaaaaaaaa"

typedef struct {
    storage *st;
    const char *uid;
    int thread;
    int events;
    int hold_ms; /* tempo dormindo com o lock seguro, por evento */
    int errors;
} append_job;

static void sleep_ms(int ms) {
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}

static void *append_main(void *arg) {
    append_job *j = arg;
    for (int n = 0; n < j->events; n++) {
        char buf[96];
        snprintf(buf, sizeof buf, "{\"v\":1,\"t\":%d,\"n\":%d}", j->thread, n);
        json_value *e = json_parse(buf, strlen(buf), NULL, NULL);
        if (e == NULL || storage_user_lock(j->st, j->uid) != 0) {
            j->errors++;
            json_free(e);
            continue;
        }
        if (storage_log_append(j->st, j->uid, "eventos.log", e) != 0) j->errors++;
        if (j->hold_ms > 0) sleep_ms(j->hold_ms);
        storage_user_unlock(j->st, j->uid);
        json_free(e);
    }
    return NULL;
}

typedef struct {
    bool seen[LOG_THREADS][LOG_EVENTS];
    int count, bad;
} seen_ctx;

static int seen_cb(void *ctx, const json_value *ev, size_t line) {
    (void)line;
    seen_ctx *s = ctx;
    const json_value *t = json_object_get(ev, "t"), *n = json_object_get(ev, "n");
    s->count++;
    if (t == NULL || n == NULL) {
        s->bad++;
        return 0;
    }
    int ti = (int)json_number(t), ni = (int)json_number(n);
    if (ti < 0 || ti >= LOG_THREADS || ni < 0 || ni >= LOG_EVENTS || s->seen[ti][ni]) s->bad++;
    else s->seen[ti][ni] = true;
    return 0;
}

static double run_jobs(append_job *jobs, int n) {
    pthread_t th[LOG_THREADS];
    double t0 = net_now_ms();
    for (int i = 0; i < n; i++) pthread_create(&th[i], NULL, append_main, &jobs[i]);
    for (int i = 0; i < n; i++) pthread_join(th[i], NULL);
    return net_now_ms() - t0;
}

SUITE(storage_concurrency) {
    char *base = fx_data_dir_new();
    CHECK(base != NULL);
    if (base == NULL) return;
    char dir[128];
    snprintf(dir, sizeof dir, "%s/d", base);
    storage *st = NULL;
    CHECK_INT_EQ(storage_open(dir, NULL, &st, NULL, NULL, 0), 0);
    if (st == NULL) {
        fx_rm_tree(base);
        free(base);
        return;
    }

    /* 8 threads × 50 eventos no mesmo log do mesmo usuário. */
    CHECK_INT_EQ(storage_user_create(st, UID_A), 0);
    append_job jobs[LOG_THREADS];
    for (int i = 0; i < LOG_THREADS; i++)
        jobs[i] = (append_job){.st = st, .uid = UID_A, .thread = i, .events = LOG_EVENTS};
    run_jobs(jobs, LOG_THREADS);
    int errors = 0;
    for (int i = 0; i < LOG_THREADS; i++) errors += jobs[i].errors;
    CHECK_INT_EQ(errors, 0);
    seen_ctx *seen = calloc(1, sizeof *seen);
    CHECK_INT_EQ(storage_user_lock(st, UID_A), 0);
    size_t bad_line = 0;
    CHECK_INT_EQ(storage_log_read(st, UID_A, "eventos.log", seen_cb, seen, &bad_line), 0);
    storage_user_unlock(st, UID_A);
    CHECK_INT_EQ(seen->count, LOG_THREADS * LOG_EVENTS);
    CHECK_INT_EQ(seen->bad, 0);
    int missing = 0;
    for (int t = 0; t < LOG_THREADS; t++)
        for (int n = 0; n < LOG_EVENTS; n++) missing += !seen->seen[t][n];
    CHECK_INT_EQ(missing, 0);
    free(seen);

    /* 4 usuários diferentes não se bloqueiam: cada evento segura o lock por 20 ms; em
     * paralelo o total fica bem abaixo da soma sequencial. */
    const char *uids[4] = {"1111111111111111", "2222222222222222", "3333333333333333",
                           "4444444444444444"};
    append_job par[4];
    double seq = 0;
    for (int i = 0; i < 4; i++) {
        CHECK_INT_EQ(storage_user_create(st, uids[i]), 0);
        par[i] = (append_job){.st = st, .uid = uids[i], .thread = i, .events = 5, .hold_ms = 20};
    }
    for (int i = 0; i < 4; i++) seq += run_jobs(&par[i], 1);
    double parallel = run_jobs(par, 4);
    CHECK(parallel < seq * 0.75);
    if (parallel >= seq * 0.75)
        fprintf(stderr, "  paralelo %.1f ms, sequencial %.1f ms\n", parallel, seq);
    errors = 0;
    for (int i = 0; i < 4; i++) errors += par[i].errors;
    CHECK_INT_EQ(errors, 0);

    storage_close(st);
    fx_rm_tree(base);
    free(base);
}
