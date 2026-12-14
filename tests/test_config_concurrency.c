/*
 * test_config_concurrency.c — US6: PUT /api/config e POST /api/quiz/submit em paralelo no
 * mesmo usuário nunca misturam campos; dois usuários progridem juntos; leitores de
 * /api/content e /api/quiz rodam ao mesmo tempo. Feito para rodar sob TSan (wsl make
 * test-tsan). As threads só contam resultados; as verificações ficam na thread principal,
 * depois do join (regra do harness.h).
 */
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "auth_fixture.h"
#include "config.h"
#include "content_fixture.h"
#include "fixtures.h"
#include "harness.h"
#include "net_util.h"

static const char PW[] = "senha-de-teste-1";
#define RUN_MS 2000
#define WRITERS_A 6
#define WRITERS_B 2
#define READERS 2

/* PUT: todas as áreas visíveis, fonte mono, paleta claro. */
static const char PUT_BODY[] =
    "{\"areas\":["
    "{\"id\":\"tarefas\",\"visivel\":true,\"visualizacao\":\"lista\"},"
    "{\"id\":\"projetos\",\"visivel\":true,\"visualizacao\":\"lista\"},"
    "{\"id\":\"habitos_criar\",\"visivel\":true,\"visualizacao\":\"lista\"},"
    "{\"id\":\"habitos_perder\",\"visivel\":true,\"visualizacao\":\"lista\"}],"
    "\"visualizacoes_habitos\":{},"
    "\"tema\":{\"paleta\":\"claro\",\"fonte\":\"mono\",\"densidade\":\"compacta\"}}";
/* Submit: só tarefas visível, paleta escuro (+ calendário em habitos_criar pela regra 5). */
static const char SUBMIT_BODY[] =
    "{\"respostas\":{\"areas\":[\"tarefas\"],\"paleta\":\"escuro\"}}";

typedef struct {
    uint16_t port;
    const char *cookie;
    int kind;                 /* 0 escritor, 1 leitor */
    unsigned idx;
    _Atomic bool *stop;
    unsigned ok_put, ok_submit, ok_read, bad; /* lidos só depois do join */
} worker;

static net_response *send_req(uint16_t port, const char *method, const char *target,
                              const char *cookie, const char *body) {
    char buf[4096];
    int n;
    if (body != NULL)
        n = snprintf(buf, sizeof buf,
                     "%s %s HTTP/1.1\r\nHost: h\r\nCookie: %s\r\nContent-Type: application/json\r\n"
                     "Content-Length: %zu\r\n\r\n%s",
                     method, target, cookie, strlen(body), body);
    else
        n = snprintf(buf, sizeof buf, "%s %s HTTP/1.1\r\nHost: h\r\nCookie: %s\r\n\r\n", method,
                     target, cookie);
    return net_request(port, buf, (size_t)n);
}

static void *run(void *arg) {
    worker *w = arg;
    unsigned i = w->idx;
    while (!atomic_load(w->stop)) {
        net_response *r;
        if (w->kind == 1) {
            r = send_req(w->port, "GET", (i++ & 1) ? "/api/content" : "/api/quiz", w->cookie, NULL);
            if (r != NULL && r->status == 200) w->ok_read++;
            else w->bad++;
        } else if (i++ & 1) {
            r = send_req(w->port, "PUT", "/api/config", w->cookie, PUT_BODY);
            if (r != NULL && r->status == 200) w->ok_put++;
            else w->bad++;
        } else {
            r = send_req(w->port, "POST", "/api/quiz/submit", w->cookie, SUBMIT_BODY);
            if (r != NULL && r->status == 200) w->ok_submit++;
            else w->bad++;
        }
        net_response_free(r);
    }
    return NULL;
}

/* O documento final é exatamente um PUT inteiro (com campos do quiz preservados) ou um
 * submit aplicado sobre o estado anterior — nunca uma mistura. */
static void check_final(const char *path) {
    char *doc = fx_read_file(path, NULL);
    CHECK(doc != NULL);
    if (doc == NULL) return;
    json_value *v = json_parse(doc, strlen(doc), NULL, NULL);
    CHECK(v != NULL);
    json_free(v);
    CHECK(strstr(doc, "\"fonte\":\"mono\"") != NULL); /* só PUT define a fonte; submit preserva */
    CHECK(strstr(doc, "\"quiz_concluido\":true,\"quiz_respostas\":{\"areas\":[\"tarefas\"],"
                      "\"paleta\":\"escuro\"}") != NULL);
    bool from_put = strstr(doc, "\"paleta\":\"claro\"") != NULL;
    if (from_put) {
        CHECK(strstr(doc, "{\"id\":\"projetos\",\"visivel\":true,\"visualizacao\":\"lista\"}") != NULL);
        CHECK(strstr(doc, "{\"id\":\"habitos_criar\",\"visivel\":true,\"visualizacao\":\"lista\"}") != NULL);
    } else {
        CHECK(strstr(doc, "\"paleta\":\"escuro\"") != NULL);
        CHECK(strstr(doc, "{\"id\":\"projetos\",\"visivel\":false,\"visualizacao\":\"lista\"}") != NULL);
        CHECK(strstr(doc, "{\"id\":\"habitos_criar\",\"visivel\":false,"
                          "\"visualizacao\":\"calendario\"}") != NULL);
    }
    free(doc);
}

SUITE(config_concurrency) {
    af_env env;
    char *cdir = cf_dir_new();
    fixture fx;
    memset(&fx, 0, sizeof fx);
    server *srv = NULL;
    auth_config cfg;
    af_config(&cfg, &env, false);
    if (cdir == NULL || af_open_with_content(&env, &cfg, cdir) != 0 || fixture_create(&fx) != 0) {
        CHECK(!"setup falhou");
        af_close(&env);
        cf_free(cdir);
        return;
    }
    server_config sc;
    server_config_default(&sc);
    sc.port = 0;
    sc.log = NULL;
    sc.threads = 8;
    sc.web_root = fx.web_root;
    sc.vendor_root = fx.vendor_root;
    sc.auth = env.a;
    sc.storage = env.st;
    sc.content = env.c;
    CHECK_INT_EQ(server_start(&sc, &srv), 0);
    if (srv == NULL) {
        fixture_destroy(&fx);
        af_close(&env);
        cf_free(cdir);
        return;
    }
    uint16_t port = server_port(srv);
    auth_user ua, ub;
    char ca[128] = "", cb[128] = "";
    CHECK_INT_EQ(af_add_user(&env, "ana", PW, &ua), AUTH_OK);
    CHECK_INT_EQ(af_add_user(&env, "bia", PW, &ub), AUTH_OK);
    CHECK(af_login_cookie(&env, port, "ana", PW, ca));
    CHECK(af_login_cookie(&env, port, "bia", PW, cb));

    /* Estado inicial conhecido: um submit (quiz_respostas) e um PUT (fonte mono) em cada. */
    const char *cookies[2] = {ca, cb};
    for (int u = 0; u < 2; u++) {
        net_response *r = send_req(port, "POST", "/api/quiz/submit", cookies[u], SUBMIT_BODY);
        CHECK(r != NULL && r->status == 200);
        net_response_free(r);
        r = send_req(port, "PUT", "/api/config", cookies[u], PUT_BODY);
        CHECK(r != NULL && r->status == 200);
        net_response_free(r);
    }

    _Atomic bool stop = false;
    enum { N = WRITERS_A + WRITERS_B + READERS };
    worker ws[N];
    pthread_t th[N];
    for (unsigned i = 0; i < N; i++) {
        memset(&ws[i], 0, sizeof ws[i]);
        ws[i].port = port;
        ws[i].idx = i;
        ws[i].stop = &stop;
        ws[i].kind = i >= WRITERS_A + WRITERS_B ? 1 : 0;
        ws[i].cookie = i < WRITERS_A ? ca : cb;
        pthread_create(&th[i], NULL, run, &ws[i]);
    }
    net_sleep_ms(RUN_MS);
    atomic_store(&stop, true);
    for (unsigned i = 0; i < N; i++) pthread_join(th[i], NULL);
    server_stop(srv);

    unsigned put_a = 0, sub_a = 0, put_b = 0, sub_b = 0, reads = 0, bad = 0;
    for (unsigned i = 0; i < N; i++) {
        if (i < WRITERS_A) {
            put_a += ws[i].ok_put;
            sub_a += ws[i].ok_submit;
        } else {
            put_b += ws[i].ok_put;
            sub_b += ws[i].ok_submit;
        }
        reads += ws[i].ok_read;
        bad += ws[i].bad;
    }
    CHECK_INT_EQ(bad, 0);
    CHECK(put_a > 0 && sub_a > 0);
    CHECK(put_b > 0 && sub_b > 0);
    CHECK(reads > 0);

    char path[256];
    snprintf(path, sizeof path, "%s/users/%s/config.json", env.dir, ua.id);
    check_final(path);
    snprintf(path, sizeof path, "%s/users/%s/config.json", env.dir, ub.id);
    check_final(path);

    fixture_destroy(&fx);
    af_close(&env);
    cf_free(cdir);
}
