/*
 * test_server_lifecycle.c — start/stop, configuração inválida e respostas de erro em JSON.
 */
#include <errno.h>
#include <string.h>
#include <unistd.h>

#include "fixtures.h"
#include "harness.h"
#include "net_util.h"
#include "server.h"

static void base_cfg(server_config *cfg, const fixture *f) {
    server_config_default(cfg);
    cfg->port = 0;
    cfg->log = NULL;
    cfg->web_root = f->web_root;
    cfg->vendor_root = f->vendor_root;
    cfg->read_timeout_ms = 300;
    cfg->request_deadline_ms = 600;
}

static void expect_start_fails(const server_config *cfg) {
    server *s = (server *)1;
    CHECK_INT_EQ(server_start(cfg, &s), -1);
    CHECK(s == NULL);
    if (s != NULL && s != (server *)1) server_stop(s);
}

SUITE(server_lifecycle) {
    fixture f;
    if (fixture_create(&f) != 0) {
        CHECK(!"fixture_create falhou");
        return;
    }
    server_config cfg;
    base_cfg(&cfg, &f);
    server_config def;
    server_config_default(&def);
    CHECK_STR_EQ(def.bind_addr, "127.0.0.1");
    CHECK_INT_EQ(def.port, 8080);
    CHECK_INT_EQ(def.threads, 4);
    CHECK_INT_EQ(def.read_timeout_ms, 5000);
    CHECK_INT_EQ(def.request_deadline_ms, 10000);
    CHECK_INT_EQ(def.limits.max_body, 1048576);

    server *s = NULL;
    CHECK_INT_EQ(server_start(&cfg, &s), 0);
    CHECK(s != NULL);
    if (s == NULL) {
        fixture_destroy(&f);
        return;
    }
    uint16_t port = server_port(s);
    CHECK(port > 0);

    /* Qualquer rota desconhecida → 404 JSON com cabeçalhos obrigatórios. */
    net_response *r = net_request_str(port, "GET /api/qualquer HTTP/1.1\r\nHost: x\r\n\r\n");
    CHECK(r != NULL);
    if (r) {
        CHECK_INT_EQ(r->status, 404);
        CHECK_STR_EQ(net_header(r, "Content-Type"), "application/json");
        CHECK_STR_EQ(net_header(r, "Content-Length"), "27");
        CHECK_STR_EQ(net_header(r, "Connection"), "close");
        CHECK_STR_EQ(net_header(r, "X-Content-Type-Options"), "nosniff");
        CHECK_STR_EQ(net_header(r, "Cache-Control"), "no-store");
        CHECK_INT_EQ(r->body_len, 27);
        CHECK_MEM_EQ(r->body, "{\"error\":\"not_found\",\"v\":1}", 27);
        CHECK(r->eof);
    }
    net_response_free(r);

    /* Lixo → 400. */
    r = net_request_str(port, "isto nao e http\r\n\r\n");
    CHECK(r != NULL);
    if (r) {
        CHECK_INT_EQ(r->status, 400);
        CHECK_INT_EQ(r->body_len, 29);
        CHECK_MEM_EQ(r->body, "{\"error\":\"bad_request\",\"v\":1}", 29);
    }
    net_response_free(r);

    /* server_stop é rápido mesmo com um cliente conectado e ocioso. */
    int idle = net_connect(port);
    CHECK(idle >= 0);
    net_sleep_ms(50); /* dá tempo de uma worker pegar a conexão */
    double t0 = net_now_ms();
    server_stop(s);
    double took = net_now_ms() - t0;
    CHECK(took < 250.0);
    if (idle >= 0) close(idle);
    CHECK(net_connect(port) < 0); /* não aceita mais */

    /* Stop com config padrão de timeouts (5 s): continua rápido. */
    server_config slow = cfg;
    slow.read_timeout_ms = 5000;
    slow.request_deadline_ms = 10000;
    CHECK_INT_EQ(server_start(&slow, &s), 0);
    if (s) {
        idle = net_connect(server_port(s));
        net_sleep_ms(50);
        t0 = net_now_ms();
        server_stop(s);
        CHECK(net_now_ms() - t0 < 1000.0);
        if (idle >= 0) close(idle);
    }
    server_stop(NULL);

    /* Configurações inválidas. */
    server_config bad = cfg;
    bad.threads = 3;
    expect_start_fails(&bad);
    bad.threads = 9;
    expect_start_fails(&bad);
    bad = cfg;
    bad.web_root = "tmp/nao-existe-xyz";
    expect_start_fails(&bad);
    bad = cfg;
    bad.vendor_root = "tmp/nao-existe-xyz";
    expect_start_fails(&bad);
    bad = cfg;
    bad.web_root = "Makefile"; /* existe, mas não é diretório */
    expect_start_fails(&bad);
    bad = cfg;
    bad.bind_addr = "localhost";
    expect_start_fails(&bad);
    CHECK_INT_EQ(errno, EINVAL);
    bad.bind_addr = "300.1.1.1";
    expect_start_fails(&bad);
    bad = cfg;
    bad.request_deadline_ms = bad.read_timeout_ms - 1;
    expect_start_fails(&bad);
    bad = cfg;
    bad.read_timeout_ms = 0;
    expect_start_fails(&bad);

    /* IPv6 literal. */
    bad = cfg;
    bad.bind_addr = "::1";
    s = NULL;
    if (server_start(&bad, &s) == 0) {
        CHECK(server_port(s) > 0);
        server_stop(s);
    } /* sem IPv6 no ambiente: não é falha do servidor */

    /* Porta ocupada → falha no bind. */
    CHECK_INT_EQ(server_start(&cfg, &s), 0);
    if (s) {
        server_config same = cfg;
        same.port = server_port(s);
        expect_start_fails(&same);
        CHECK_INT_EQ(errno, EADDRINUSE);
        server_stop(s);
    }

    fixture_destroy(&f);
}
