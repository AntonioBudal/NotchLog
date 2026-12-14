/*
 * test_concurrency.c — 50 clientes × 20 requisições contra um pool de 4 threads e parada
 * do servidor sob carga. As threads clientes NÃO usam as macros CHECK: devolvem contagens
 * na própria estrutura e a thread principal verifica depois do join.
 */
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "fixtures.h"
#include "harness.h"
#include "net_util.h"

#define CLIENTS 50
#define PER_CLIENT 20

typedef struct {
    uint16_t port;
    int id;
    int ok, bad;
} client_job;

static const char HEALTH_REQ[] = "GET /api/health HTTP/1.1\r\nHost: h\r\n\r\n";
static const char CSS_REQ[] = "GET /css/base.css HTTP/1.1\r\nHost: h\r\n\r\n";
static const char HEALTH_BODY[] = "{\"status\":\"ok\",\"v\":1}";

static bool exact(const net_response *r, const char *ctype, const char *body, size_t blen) {
    if (r == NULL || r->status != 200 || !r->eof) return false;
    const char *ct = net_header(r, "Content-Type"), *cl = net_header(r, "Content-Length");
    char want[32];
    snprintf(want, sizeof want, "%zu", blen);
    return ct && strcmp(ct, ctype) == 0 && cl && strcmp(cl, want) == 0 && r->body_len == blen &&
           memcmp(r->body, body, blen) == 0;
}

static void *client_main(void *arg) {
    client_job *j = arg;
    for (int i = 0; i < PER_CLIENT; i++) {
        bool health = (i + j->id) % 2 == 0;
        net_response *r = net_request_str(j->port, health ? HEALTH_REQ : CSS_REQ);
        bool good = health ? exact(r, "application/json", HEALTH_BODY, sizeof HEALTH_BODY - 1)
                           : exact(r, "text/css; charset=utf-8", FIX_BASE_CSS,
                                   strlen(FIX_BASE_CSS));
        if (good) j->ok++;
        else j->bad++;
        net_response_free(r);
    }
    return NULL;
}

typedef struct {
    uint16_t port;
    atomic_bool *stop;
    int done;
} storm_job;

static void *storm_main(void *arg) {
    storm_job *j = arg;
    while (!atomic_load(j->stop)) {
        net_response *r = net_request_str(j->port, HEALTH_REQ);
        net_response_free(r);
        j->done++;
    }
    return NULL;
}

SUITE(concurrency) {
    fixture f;
    if (fixture_create(&f) != 0) {
        CHECK(!"fixture_create falhou");
        return;
    }
    server *s = fixture_server_start(&f, 4, 2000, 4000);
    CHECK(s != NULL);
    if (s == NULL) {
        fixture_destroy(&f);
        return;
    }

    /* Carga: 50 × 20 = 1000 requisições, todas exatas. */
    static client_job jobs[CLIENTS];
    pthread_t th[CLIENTS];
    int started = 0;
    for (int i = 0; i < CLIENTS; i++) {
        jobs[i] = (client_job){.port = server_port(s), .id = i};
        if (pthread_create(&th[i], NULL, client_main, &jobs[i]) != 0) break;
        started++;
    }
    CHECK_INT_EQ(started, CLIENTS);
    int ok = 0, bad = 0;
    for (int i = 0; i < started; i++) {
        pthread_join(th[i], NULL);
        ok += jobs[i].ok;
        bad += jobs[i].bad;
    }
    CHECK_INT_EQ(ok, CLIENTS * PER_CLIENT);
    CHECK_INT_EQ(bad, 0);
    server_stop(s);

    /* Parada sob carga: 20 clientes martelando enquanto server_stop roda. */
    s = fixture_server_start(&f, 4, 2000, 4000);
    CHECK(s != NULL);
    if (s != NULL) {
        atomic_bool stop;
        atomic_init(&stop, false);
        static storm_job storm[20];
        pthread_t st[20];
        int n = 0;
        for (int i = 0; i < 20; i++) {
            storm[i] = (storm_job){.port = server_port(s), .stop = &stop};
            if (pthread_create(&st[i], NULL, storm_main, &storm[i]) != 0) break;
            n++;
        }
        net_sleep_ms(100);
        double t0 = net_now_ms();
        server_stop(s);
        double took = net_now_ms() - t0;
        CHECK(took < 3000.0);
        atomic_store(&stop, true);
        int total = 0;
        for (int i = 0; i < n; i++) {
            pthread_join(st[i], NULL);
            total += storm[i].done;
        }
        CHECK_INT_EQ(n, 20);
        CHECK(total > 0);
    }

    fixture_destroy(&f);
}
