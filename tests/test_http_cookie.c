/*
 * test_http_cookie.c — http_cookie_get e http_is_json_content_type (research R10/R11).
 */
#include <stdio.h>
#include <string.h>

#include "harness.h"
#include "http.h"

/* Monta e analisa uma requisição com os cabeçalhos dados (cada um terminado em CRLF). */
static bool parse(const char *headers, char *buf, size_t cap, http_request *req) {
    int n = snprintf(buf, cap, "GET / HTTP/1.1\r\nHost: h\r\n%s\r\n", headers);
    if (n < 0 || (size_t)n >= cap) return false;
    int st = 0;
    return http_parse_head(buf, (size_t)n, NULL, req, &st) == HTTP_PARSE_OK;
}

static void cookie_case(const char *headers, const char *name, size_t want_count,
                        const char *want_value) {
    char buf[1024];
    http_request req;
    CHECK(parse(headers, buf, sizeof buf, &req));
    char out[80] = "lixo";
    size_t n = http_cookie_get(&req, name, out, sizeof out);
    CHECK_INT_EQ(n, want_count);
    if (want_value != NULL) CHECK_STR_EQ(out, want_value);
}

static void json_case(const char *headers, bool want) {
    char buf[1024];
    http_request req;
    CHECK(parse(headers, buf, sizeof buf, &req));
    CHECK_INT_EQ(http_is_json_content_type(&req), want);
}

SUITE(http_cookie) {
    /* Ausente. */
    cookie_case("", "notchlog_session", 0, NULL);
    cookie_case("Cookie: outro=1\r\n", "notchlog_session", 0, NULL);
    /* Um cookie. */
    cookie_case("Cookie: notchlog_session=abc\r\n", "notchlog_session", 1, "abc");
    /* Vários pares com espaços. */
    cookie_case("Cookie: a=1;  notchlog_session=xyz  ; b=2\r\n", "notchlog_session", 1, "xyz");
    cookie_case("Cookie: a=1;b=2;notchlog_session=fim\r\n", "notchlog_session", 1, "fim");
    /* Valor vazio. */
    cookie_case("Cookie: notchlog_session=\r\n", "notchlog_session", 1, "");
    /* Repetido no mesmo cabeçalho e em dois cabeçalhos. */
    cookie_case("Cookie: notchlog_session=a; notchlog_session=b\r\n", "notchlog_session", 2,
                NULL);
    cookie_case("Cookie: notchlog_session=a\r\nCookie: notchlog_session=b\r\n",
                "notchlog_session", 2, NULL);
    cookie_case("Cookie: x=1\r\nCookie: notchlog_session=segundo\r\n", "notchlog_session", 1,
                "segundo");
    /* Nome que é prefixo de outro (e vice-versa). */
    cookie_case("Cookie: notchlog_session_x=abc\r\n", "notchlog_session", 0, NULL);
    cookie_case("Cookie: xnotchlog_session=abc\r\n", "notchlog_session", 0, NULL);
    cookie_case("Cookie: notchlog_session_x=abc; notchlog_session=ok\r\n", "notchlog_session",
                1, "ok");
    /* Par sem '=' é ignorado. */
    cookie_case("Cookie: notchlog_session; a=1\r\n", "notchlog_session", 0, NULL);
    /* Nome do cabeçalho sem diferenciar maiúsculas. */
    cookie_case("cOOKIE: notchlog_session=m\r\n", "notchlog_session", 1, "m");

    /* Valor que não cabe em out: conta, mas out fica vazio. */
    {
        char buf[1024];
        http_request req;
        CHECK(parse("Cookie: notchlog_session=0123456789\r\n", buf, sizeof buf, &req));
        char small[8] = "lixo";
        CHECK_INT_EQ(http_cookie_get(&req, "notchlog_session", small, sizeof small), 1);
        CHECK_STR_EQ(small, "");
        char exact[11];
        CHECK_INT_EQ(http_cookie_get(&req, "notchlog_session", exact, sizeof exact), 1);
        CHECK_STR_EQ(exact, "0123456789");
    }

    /* Content-Type. */
    json_case("Content-Type: application/json\r\n", true);
    json_case("Content-Type: Application/JSON; charset=utf-8\r\n", true);
    json_case("Content-Type:  application/json \r\n", true);
    json_case("Content-Type: application/json ; charset=utf-8\r\n", true);
    json_case("Content-Type: application/jsonp\r\n", false);
    json_case("Content-Type: application/json-patch+json\r\n", false);
    json_case("Content-Type: text/plain\r\n", false);
    json_case("Content-Type: \r\n", false);
    json_case("", false);
}
