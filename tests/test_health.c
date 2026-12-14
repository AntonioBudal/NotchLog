/*
 * test_health.c — GET /api/health, 405 com Allow e 404 em rotas /api desconhecidas.
 */
#include <stdio.h>
#include <string.h>

#include "fixtures.h"
#include "harness.h"
#include "net_util.h"

static void check_common(const net_response *r) {
    CHECK_STR_EQ(net_header(r, "Connection"), "close");
    CHECK_STR_EQ(net_header(r, "X-Content-Type-Options"), "nosniff");
    CHECK_STR_EQ(net_header(r, "Cache-Control"), "no-store");
    CHECK(r->eof);
}

static void expect_error(uint16_t port, const char *req, int status, const char *code,
                         const char *allow) {
    net_response *r = net_request_str(port, req);
    CHECK(r != NULL);
    if (r == NULL) return;
    CHECK_INT_EQ(r->status, status);
    check_common(r);
    CHECK_STR_EQ(net_header(r, "Content-Type"), "application/json");
    CHECK_STR_EQ(net_header(r, "Allow"), allow);
    char body[96];
    snprintf(body, sizeof body, "{\"error\":\"%s\",\"v\":1}", code);
    bool head = strncmp(req, "HEAD ", 5) == 0;
    CHECK_INT_EQ(r->body_len, head ? 0 : strlen(body));
    if (!head && r->body_len == strlen(body)) CHECK_MEM_EQ(r->body, body, r->body_len);
    net_response_free(r);
}

static void expect_health(uint16_t port, const char *req) {
    static const char body[] = "{\"status\":\"ok\",\"v\":1}";
    net_response *r = net_request_str(port, req);
    CHECK(r != NULL);
    if (r == NULL) return;
    CHECK_INT_EQ(r->status, 200);
    check_common(r);
    CHECK_STR_EQ(net_header(r, "Content-Type"), "application/json");
    CHECK_STR_EQ(net_header(r, "Content-Length"), "21");
    CHECK_INT_EQ(r->body_len, 21);
    CHECK_MEM_EQ(r->body, body, 21);
    net_response_free(r);
}

SUITE(health) {
    fixture f;
    if (fixture_create(&f) != 0) {
        CHECK(!"fixture_create falhou");
        return;
    }
    server *s = fixture_server_start(&f, 4, 300, 600);
    CHECK(s != NULL);
    if (s == NULL) {
        fixture_destroy(&f);
        return;
    }
    uint16_t port = server_port(s);

    double t0 = net_now_ms();
    expect_health(port, "GET /api/health HTTP/1.1\r\nHost: localhost\r\n\r\n");
    CHECK(net_now_ms() - t0 < 100.0); /* SC-001 */
    expect_health(port, "GET /api/health HTTP/1.0\r\n\r\n");
    expect_health(port, "GET /api/health?x=1 HTTP/1.1\r\nHost: h\r\n\r\n");
    expect_health(port, "GET /api/%68ealth HTTP/1.1\r\nHost: h\r\n\r\n");

    expect_error(port, "POST /api/health HTTP/1.1\r\nHost: h\r\nContent-Length: 0\r\n\r\n", 405,
                 "method_not_allowed", "GET");
    expect_error(port, "HEAD /api/health HTTP/1.1\r\nHost: h\r\n\r\n", 405, "method_not_allowed",
                 "GET");
    expect_error(port, "DELETE /api/health HTTP/1.1\r\nHost: h\r\n\r\n", 405,
                 "method_not_allowed", "GET");
    expect_error(port, "GET /api/nada HTTP/1.1\r\nHost: h\r\n\r\n", 404, "not_found", NULL);
    expect_error(port, "GET /api/ HTTP/1.1\r\nHost: h\r\n\r\n", 404, "not_found", NULL);
    expect_error(port, "GET /api/health/ HTTP/1.1\r\nHost: h\r\n\r\n", 404, "not_found", NULL);
    expect_error(port, "POST /api/nada HTTP/1.1\r\nHost: h\r\n\r\n", 404, "not_found", NULL);

    server_stop(s);
    fixture_destroy(&f);
}
