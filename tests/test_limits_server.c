/*
 * test_limits_server.c — limites e prazos ponta a ponta: conexão ociosa, cabeça parcial,
 * conta-gotas, corpo grande, desconexões abruptas e cada classe de status do contrato.
 * Servidor com read_timeout_ms = 300 e request_deadline_ms = 600.
 */
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "fixtures.h"
#include "harness.h"
#include "net_util.h"

#define READ_MS 300
#define DEADLINE_MS 600
#define MARGIN_MS 400 /* folga para ASan/TSan */

static uint16_t port;

static bool health_ok(void) {
    net_response *r = net_request_str(port, "GET /api/health HTTP/1.1\r\nHost: h\r\n\r\n");
    bool ok = r && r->status == 200 && r->body_len == 21;
    net_response_free(r);
    return ok;
}

static void expect_status_raw(const char *data, size_t len, int status) {
    net_response *r = net_request(port, data, len);
    CHECK(r != NULL);
    if (r == NULL) return;
    CHECK_INT_EQ(r->status, status);
    CHECK_STR_EQ(net_header(r, "Content-Type"), "application/json");
    CHECK_STR_EQ(net_header(r, "Connection"), "close");
    CHECK(r->eof);
    net_response_free(r);
}

static void expect_status(const char *req, int status) {
    expect_status_raw(req, strlen(req), status);
}

SUITE(limits_server) {
    fixture f;
    if (fixture_create(&f) != 0) {
        CHECK(!"fixture_create falhou");
        return;
    }
    server *s = fixture_server_start(&f, 4, READ_MS, DEADLINE_MS);
    CHECK(s != NULL);
    if (s == NULL) {
        fixture_destroy(&f);
        return;
    }
    port = server_port(s);

    /* Conexão ociosa: fechada sem resposta em ~READ_MS. */
    int fd = net_connect(port);
    CHECK(fd >= 0);
    if (fd >= 0) {
        net_response *r = net_read_response(fd, 3000);
        CHECK(r && r->eof);
        CHECK(r && r->raw_len == 0);
        CHECK(r && r->elapsed_ms <= READ_MS + MARGIN_MS);
        net_response_free(r);
        close(fd);
    }

    /* Meia cabeça e silêncio → 408. */
    fd = net_connect(port);
    if (fd >= 0) {
        net_send_all(fd, "GET / HTTP/1.1\r\nHo", 18);
        net_response *r = net_read_response(fd, 3000);
        CHECK(r != NULL && r->status == 408);
        CHECK(r && r->body_len == 33 &&
              memcmp(r->body, "{\"error\":\"request_timeout\",\"v\":1}", 33) == 0);
        CHECK(r && r->elapsed_ms <= READ_MS + MARGIN_MS);
        net_response_free(r);
        close(fd);
    }

    /* Conta-gotas: 1 byte a cada 200 ms → 408 no prazo total. */
    fd = net_connect(port);
    if (fd >= 0) {
        const char *req = "GET /api/health HTTP/1.1\r\nHost: localhost\r\n\r\n";
        double t0 = net_now_ms();
        for (size_t i = 0; i < strlen(req); i++) {
            if (net_send_all(fd, req + i, 1) != 0) break;
            struct pollfd p = {.fd = fd, .events = POLLIN};
            if (poll(&p, 1, 200) > 0) break; /* o servidor respondeu */
            if (net_now_ms() - t0 > 3000) break;
        }
        net_response *r = net_read_response(fd, 3000);
        CHECK(r != NULL && r->status == 408);
        CHECK(net_now_ms() - t0 <= DEADLINE_MS + MARGIN_MS);
        net_response_free(r);
        close(fd);
    }

    /* Corpo grande anunciado → 413 sem enviar o corpo. */
    expect_status("POST /api/health HTTP/1.1\r\nHost: h\r\nContent-Length: 2000000\r\n\r\n", 413);

    /* Corpo anunciado e lido → roteia normalmente. */
    expect_status("POST /api/health HTTP/1.1\r\nHost: h\r\nContent-Length: 5\r\n\r\nhello", 405);
    /* Corpo incompleto → 408. */
    expect_status("POST /api/health HTTP/1.1\r\nHost: h\r\nContent-Length: 10\r\n\r\nhello", 408);

    /* Requisição byte a byte dentro do prazo → 200. */
    fd = net_connect(port);
    if (fd >= 0) {
        const char *req = "GET /api/health HTTP/1.0\r\n\r\n";
        CHECK_INT_EQ(net_send_slow(fd, req, strlen(req), 5), 0);
        net_response *r = net_read_response(fd, 3000);
        CHECK(r != NULL && r->status == 200);
        net_response_free(r);
        close(fd);
    }

    /* Cliente fecha no meio da requisição. */
    fd = net_connect(port);
    if (fd >= 0) {
        net_send_all(fd, "GET /api/hea", 12);
        close(fd);
    }
    CHECK(health_ok());

    /* Cliente fecha (com RST) antes de ler uma resposta grande. */
    for (int i = 0; i < 3; i++) {
        fd = net_connect(port);
        if (fd < 0) continue;
        net_send_all(fd, "GET /grande.bin HTTP/1.1\r\nHost: h\r\n\r\n", 37);
        struct linger lg = {1, 0};
        setsockopt(fd, SOL_SOCKET, SO_LINGER, &lg, sizeof lg);
        close(fd);
    }
    CHECK(health_ok());

    /* Um cliente ocioso não atrasa os outros. */
    int idle = net_connect(port);
    CHECK(idle >= 0);
    double t0 = net_now_ms();
    CHECK(health_ok());
    CHECK(net_now_ms() - t0 < 1000.0);
    if (idle >= 0) close(idle);

    /* Cada classe do contrato ponta a ponta. */
    size_t cap = 20000;
    char *big = malloc(cap);
    if (big) {
        /* 414: linha de 8193 bytes. */
        size_t n = 0;
        n += (size_t)sprintf(big, "GET /");
        memset(big + n, 'a', 8193 - 14);
        n += 8193 - 14;
        n += (size_t)sprintf(big + n, " HTTP/1.1\r\nHost: h\r\n\r\n");
        expect_status_raw(big, n, 414);
        /* 431: 65 cabeçalhos. */
        n = (size_t)sprintf(big, "GET / HTTP/1.1\r\nHost: h\r\n");
        for (int i = 0; i < 64; i++) n += (size_t)sprintf(big + n, "X-%d: v\r\n", i);
        n += (size_t)sprintf(big + n, "\r\n");
        expect_status_raw(big, n, 431);
        /* 431: cabeça acima de 16 KiB. */
        n = (size_t)sprintf(big, "GET / HTTP/1.1\r\nHost: h\r\n");
        for (int i = 0; i < 3; i++) {
            n += (size_t)sprintf(big + n, "X-%d: ", i);
            memset(big + n, 'v', 6000);
            n += 6000;
            n += (size_t)sprintf(big + n, "\r\n");
        }
        n += (size_t)sprintf(big + n, "\r\n");
        expect_status_raw(big, n, 431);
        free(big);
    }
    expect_status("POST / HTTP/1.1\r\nHost: h\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n", 501);
    expect_status("GET / HTTP/1.1\r\n\r\n", 400);
    expect_status("GET / HTTP/1.1\r\nHost: h\r\nContent-Length: x\r\n\r\n", 400);
    expect_status("GET / HTTP/2.0\r\nHost: h\r\n\r\n", 505);

    /* Tudo continua funcionando. */
    CHECK(health_ok());

    server_stop(s);
    fixture_destroy(&f);
}
