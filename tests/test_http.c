/*
 * test_http.c — parser HTTP básico, tabela de MIME e decodificação de caminho (http.h).
 */
#include <string.h>

#include "harness.h"
#include "http.h"

static http_parse_result parse(const char *s, http_request *req, int *st) {
    *st = 0;
    return http_parse_head(s, strlen(s), NULL, req, st);
}

static int hdr_eq(const http_request *req, const char *name, const char *want) {
    size_t n;
    const char *v = http_header_get(req, name, &n);
    return v != NULL && n == strlen(want) && memcmp(v, want, n) == 0;
}

SUITE(http_basic) {
    static http_request req;
    int st;

    /* GET válido com CRLF. */
    const char *r1 = "GET /a/b?x=1 HTTP/1.1\r\nHost: localhost\r\nX-Teste:  valor \t\r\n\r\nCORPO";
    CHECK_INT_EQ(parse(r1, &req, &st), HTTP_PARSE_OK);
    CHECK_STR_EQ(req.method, "GET");
    CHECK_INT_EQ(req.target_len, strlen("/a/b?x=1"));
    CHECK_MEM_EQ(req.target, "/a/b?x=1", req.target_len);
    CHECK_INT_EQ(req.version_minor, 1);
    CHECK_INT_EQ(req.header_count, 2);
    CHECK_INT_EQ(req.head_len, strlen(r1) - strlen("CORPO"));
    CHECK(hdr_eq(&req, "Host", "localhost"));
    CHECK(hdr_eq(&req, "x-teste", "valor"));
    CHECK(hdr_eq(&req, "X-TESTE", "valor"));
    CHECK(http_header_get(&req, "Ausente", NULL) == NULL);
    CHECK(!req.has_content_length);

    /* Só com LF. */
    const char *r2 = "HEAD / HTTP/1.0\nUser-Agent: t\n\n";
    CHECK_INT_EQ(parse(r2, &req, &st), HTTP_PARSE_OK);
    CHECK_STR_EQ(req.method, "HEAD");
    CHECK_INT_EQ(req.version_minor, 0);
    CHECK_INT_EQ(req.head_len, strlen(r2));
    CHECK(hdr_eq(&req, "user-agent", "t"));

    /* Content-Length. */
    CHECK_INT_EQ(parse("POST /x HTTP/1.1\r\nHost: h\r\nContent-Length: 42\r\n\r\n", &req, &st),
                 HTTP_PARSE_OK);
    CHECK(req.has_content_length);
    CHECK_INT_EQ(req.content_length, 42);

    /* Cabeça parcial. */
    CHECK_INT_EQ(parse("GET / HTTP/1.1\r\nHost: h\r\n", &req, &st), HTTP_PARSE_INCOMPLETE);
    CHECK_INT_EQ(parse("GET / HTT", &req, &st), HTTP_PARSE_INCOMPLETE);
    CHECK_INT_EQ(parse("", &req, &st), HTTP_PARSE_INCOMPLETE);
    CHECK_INT_EQ(parse("GET / HTTP/1.1\r\nHost: h\r\n\r", &req, &st), HTTP_PARSE_INCOMPLETE);

    /* Lixo → 400. */
    CHECK_INT_EQ(parse("lixo\r\n\r\n", &req, &st), HTTP_PARSE_ERROR);
    CHECK_INT_EQ(st, 400);
    CHECK_INT_EQ(parse("GET /\r\n\r\n", &req, &st), HTTP_PARSE_ERROR);
    CHECK_INT_EQ(st, 400);

    /* http_format_head. */
    char out[512];
    size_t n = http_format_head(out, sizeof out, 200, "application/json", 21, NULL);
    const char *want = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                       "Content-Length: 21\r\nConnection: close\r\n"
                       "X-Content-Type-Options: nosniff\r\nCache-Control: no-store\r\n\r\n";
    CHECK_INT_EQ(n, strlen(want));
    CHECK_STR_EQ(out, want);
    n = http_format_head(out, sizeof out, 405, "application/json", 5, "Allow: GET\r\n");
    CHECK(n > 0);
    CHECK(strstr(out, "HTTP/1.1 405 Method Not Allowed\r\n") == out);
    CHECK(strstr(out, "\r\nAllow: GET\r\n\r\n") != NULL);
    CHECK_INT_EQ(n, strlen(out));
    size_t full = http_format_head(out, sizeof out, 200, "text/css", 3, NULL);
    CHECK_INT_EQ(http_format_head(out, full, 200, "text/css", 3, NULL), 0);
    CHECK_INT_EQ(http_format_head(out, full + 1, 200, "text/css", 3, NULL), full);
    CHECK_INT_EQ(http_format_head(out, 10, 200, "text/css", 3, NULL), 0);

    /* http_reason e http_error_code para todos os status do contrato. */
    static const struct {
        int st;
        const char *reason, *code;
    } t[] = {
        {400, "Bad Request", "bad_request"},
        {404, "Not Found", "not_found"},
        {405, "Method Not Allowed", "method_not_allowed"},
        {408, "Request Timeout", "request_timeout"},
        {413, "Content Too Large", "payload_too_large"},
        {414, "URI Too Long", "uri_too_long"},
        {431, "Request Header Fields Too Large", "header_fields_too_large"},
        {500, "Internal Server Error", "internal_error"},
        {501, "Not Implemented", "not_implemented"},
        {505, "HTTP Version Not Supported", "version_not_supported"},
    };
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
        CHECK_STR_EQ(http_reason(t[i].st), t[i].reason);
        CHECK_STR_EQ(http_error_code(t[i].st), t[i].code);
    }
    CHECK_STR_EQ(http_reason(200), "OK");
    CHECK_STR_EQ(http_reason(299), "Unknown");
}

SUITE(http_mime) {
    CHECK_STR_EQ(http_mime_for_path("/index.html"), "text/html; charset=utf-8");
    CHECK_STR_EQ(http_mime_for_path("/css/base.css"), "text/css; charset=utf-8");
    CHECK_STR_EQ(http_mime_for_path("/js/app.js"), "text/javascript; charset=utf-8");
    CHECK_STR_EQ(http_mime_for_path("/img/icone.svg"), "image/svg+xml");
    CHECK_STR_EQ(http_mime_for_path("/dados.json"), "application/json");
    CHECK_STR_EQ(http_mime_for_path("/CAIXA.CSS"), "text/css; charset=utf-8");
    CHECK_STR_EQ(http_mime_for_path("/a.Js"), "text/javascript; charset=utf-8");
    CHECK_STR_EQ(http_mime_for_path("/a.HTML"), "text/html; charset=utf-8");
    CHECK_STR_EQ(http_mime_for_path("/LEIAME"), "application/octet-stream");
    CHECK_STR_EQ(http_mime_for_path("/arquivo.bin"), "application/octet-stream");
    CHECK_STR_EQ(http_mime_for_path("/fim."), "application/octet-stream");
    CHECK_STR_EQ(http_mime_for_path("/dir.css/arquivo"), "application/octet-stream");
    CHECK_STR_EQ(http_mime_for_path("/a.jsx"), "application/octet-stream");
    CHECK_STR_EQ(http_mime_for_path("/a.cs"), "application/octet-stream");
    CHECK_STR_EQ(http_mime_for_path("/vue.esm-browser.prod.js"), "text/javascript; charset=utf-8");
}

SUITE(http_path) {
    static const char *const rejected[] = {
        "/..",        "/../x",      "/a/../b",   "/a/..",      "/%2e%2e/x", "/%2E%2e/x",
        "/.%2e/x",    "/%2e./x",    "/a%2f..%2fb", "/a%5c..%5cb", "/a\\b",   "/a%00b",
        "/a%0ab",     "/a%zz",      "/a%2",      "/a%",        "x",         "*",
        "http://h/x", "",           "/a%7f",     "/a%5C",      "/%2e%2e",   "/a\tb",
        "/a%2?x",
    };
    char out[256];
    for (size_t i = 0; i < sizeof rejected / sizeof rejected[0]; i++) {
        int rc = http_decode_path(rejected[i], strlen(rejected[i]), out, sizeof out);
        CHECK_INT_EQ(rc, 400);
        if (rc != 400) CHECK_STR_EQ(rejected[i], "(deveria ser rejeitado)");
    }

    static const struct {
        const char *in, *out;
    } accepted[] = {
        {"/a..b", "/a..b"},
        {"/..a", "/..a"},
        {"/a/.../b", "/a/.../b"},
        {"/%41.txt", "/A.txt"},
        {"/x?../..", "/x"},
        {"/x#../..", "/x"},
        {"/", "/"},
        {"/css/base.css?v=2", "/css/base.css"},
        {"/a%20b", "/a b"},
        {"/%C3%A9", "/\xc3\xa9"},
        {"/./a", "/./a"},
    };
    for (size_t i = 0; i < sizeof accepted / sizeof accepted[0]; i++) {
        int rc = http_decode_path(accepted[i].in, strlen(accepted[i].in), out, sizeof out);
        CHECK_INT_EQ(rc, 0);
        if (rc == 0) CHECK_STR_EQ(out, accepted[i].out);
    }

    /* out_cap: "/abc" precisa de 5 bytes. */
    CHECK_INT_EQ(http_decode_path("/abc", 4, out, 4), 400);
    CHECK_INT_EQ(http_decode_path("/abc", 4, out, 5), 0);
    CHECK_STR_EQ(out, "/abc");
    CHECK_INT_EQ(http_decode_path("/%41", 4, out, 3), 0);
    CHECK_INT_EQ(http_decode_path("/%41", 4, out, 2), 400);
    /* Respeita target_len (sem NUL). */
    CHECK_INT_EQ(http_decode_path("/ab/../c", 3, out, sizeof out), 0);
    CHECK_STR_EQ(out, "/ab");
}
