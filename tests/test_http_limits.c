/*
 * test_http_limits.c — cada limite do parser HTTP no valor exato (aceito) e com um byte ou
 * item a mais (rejeitado), validação de sintaxe e precedência de status (research.md R4).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "harness.h"
#include "http.h"

typedef struct {
    char *b;
    size_t len, cap;
} buf;

static void put(buf *x, const char *s, size_t n) {
    if (x->len + n + 1 > x->cap) {
        size_t nc = x->cap ? x->cap : 256;
        while (nc < x->len + n + 1) nc *= 2;
        char *nb = realloc(x->b, nc);
        if (nb == NULL) abort();
        x->b = nb;
        x->cap = nc;
    }
    memcpy(x->b + x->len, s, n);
    x->len += n;
    x->b[x->len] = '\0';
}
static void puts_(buf *x, const char *s) { put(x, s, strlen(s)); }
static void fill(buf *x, char c, size_t n) {
    for (size_t i = 0; i < n; i++) put(x, &c, 1);
}

static http_request req;

/* Analisa x e devolve o status: 0 para OK, 1 para INCOMPLETE, ou o código de erro. */
static int run(const buf *x) {
    int st = 0;
    http_parse_result r = http_parse_head(x->b, x->len, NULL, &req, &st);
    if (r == HTTP_PARSE_OK) return 0;
    if (r == HTTP_PARSE_INCOMPLETE) return 1;
    return st;
}
static int run_s(const char *s) {
    buf x = {0};
    puts_(&x, s);
    int r = run(&x);
    free(x.b);
    return r;
}

/* Linha de requisição com exatamente `line` bytes (sem CRLF). */
static void request_line(buf *x, size_t line) {
    puts_(x, "GET /");
    fill(x, 'a', line - strlen("GET / HTTP/1.1"));
    puts_(x, " HTTP/1.1");
}

SUITE(http_limits) {
    buf x = {0};

    /* Linha de requisição: 8192 OK, 8193 → 414. */
    request_line(&x, 8192);
    puts_(&x, "\r\nHost: h\r\n\r\n");
    CHECK_INT_EQ(run(&x), 0);
    x.len = 0;
    request_line(&x, 8193);
    puts_(&x, "\r\nHost: h\r\n\r\n");
    CHECK_INT_EQ(run(&x), 414);
    /* Parcial, sem \n. */
    x.len = 0;
    request_line(&x, 8192);
    CHECK_INT_EQ(run(&x), 1);
    puts_(&x, "\r");
    CHECK_INT_EQ(run(&x), 1);
    x.len = 0;
    request_line(&x, 8193);
    CHECK_INT_EQ(run(&x), 414);

    /* Número de cabeçalhos: 64 OK, 65 → 431. */
    x.len = 0;
    puts_(&x, "GET / HTTP/1.1\r\nHost: h\r\n");
    for (int i = 0; i < 63; i++) {
        char h[32];
        snprintf(h, sizeof h, "X-%d: v\r\n", i);
        puts_(&x, h);
    }
    puts_(&x, "\r\n");
    CHECK_INT_EQ(run(&x), 0);
    CHECK_INT_EQ(req.header_count, 64);
    x.len -= 2;
    puts_(&x, "X-extra: v\r\n");
    CHECK_INT_EQ(run(&x), 431); /* já em dados parciais */
    puts_(&x, "\r\n");
    CHECK_INT_EQ(run(&x), 431);

    /* Linha de cabeçalho: 8192 OK, 8193 → 431. */
    x.len = 0;
    puts_(&x, "GET / HTTP/1.1\r\nHost: h\r\nX: ");
    fill(&x, 'v', 8192 - 3);
    puts_(&x, "\r\n\r\n");
    CHECK_INT_EQ(run(&x), 0);
    x.len = 0;
    puts_(&x, "GET / HTTP/1.1\r\nHost: h\r\nX: ");
    fill(&x, 'v', 8193 - 3);
    CHECK_INT_EQ(run(&x), 431); /* parcial */
    puts_(&x, "\r\n\r\n");
    CHECK_INT_EQ(run(&x), 431);

    /* Cabeça inteira: 16384 OK, 16385 → 431. Base: 16 + 9 + 2 = 27 bytes. */
    for (int extra = 0; extra <= 1; extra++) {
        x.len = 0;
        puts_(&x, "GET / HTTP/1.1\r\nHost: h\r\n");
        size_t rest = 16384 - 27 - 3 * 7; /* três "X-?: " + CRLF */
        size_t v[3] = {rest / 3, rest / 3, rest - 2 * (rest / 3) + (size_t)extra};
        for (int i = 0; i < 3; i++) {
            char n[8];
            snprintf(n, sizeof n, "X-%c: ", 'A' + i);
            puts_(&x, n);
            fill(&x, 'v', v[i]);
            puts_(&x, "\r\n");
        }
        puts_(&x, "\r\n");
        CHECK_INT_EQ(x.len, 16384 + (size_t)extra);
        CHECK_INT_EQ(run(&x), extra ? 431 : 0);
        if (!extra) CHECK_INT_EQ(req.head_len, 16384);
    }
    /* Parcial que já passou de 16384 sem terminar. */
    x.len = 0;
    puts_(&x, "GET / HTTP/1.1\r\nHost: h\r\n");
    for (int i = 0; i < 3; i++) {
        puts_(&x, "X-A: ");
        fill(&x, 'v', 6000);
        puts_(&x, "\r\n");
    }
    CHECK_INT_EQ(run(&x), 431);

    /* Content-Length. */
    CHECK_INT_EQ(run_s("POST / HTTP/1.1\r\nHost: h\r\nContent-Length: 1048576\r\n\r\n"), 0);
    CHECK_INT_EQ(req.content_length, 1048576);
    CHECK_INT_EQ(run_s("POST / HTTP/1.1\r\nHost: h\r\nContent-Length: 1048577\r\n\r\n"), 413);
    static const char *const bad_cl[] = {"+1", "-1", "1 2", "abc", "", "99999999999999999999999",
                                         "0x10", "1,1"};
    for (size_t i = 0; i < sizeof bad_cl / sizeof bad_cl[0]; i++) {
        char r[128];
        snprintf(r, sizeof r, "POST / HTTP/1.1\r\nHost: h\r\nContent-Length: %s\r\n\r\n",
                 bad_cl[i]);
        CHECK_INT_EQ(run_s(r), 400);
    }
    CHECK_INT_EQ(run_s("POST / HTTP/1.1\r\nHost: h\r\nContent-Length: 5\r\n"
                       "content-length: 5\r\n\r\n"),
                 0);
    CHECK_INT_EQ(req.content_length, 5);
    CHECK_INT_EQ(run_s("POST / HTTP/1.1\r\nHost: h\r\nContent-Length: 5\r\n"
                       "Content-Length: 6\r\n\r\n"),
                 400);
    CHECK_INT_EQ(run_s("POST / HTTP/1.1\r\nHost: h\r\nContent-Length: 0\r\n\r\n"), 0);

    /* Transfer-Encoding. */
    CHECK_INT_EQ(run_s("POST / HTTP/1.1\r\nHost: h\r\nTransfer-Encoding: chunked\r\n\r\n"), 501);
    CHECK_INT_EQ(run_s("POST / HTTP/1.1\r\nHost: h\r\nTransfer-Encoding: chunked\r\n"
                       "Content-Length: 3\r\n\r\n"),
                 501);
    CHECK_INT_EQ(run_s("POST / HTTP/1.1\r\nHost: h\r\ntransfer-encoding: gzip\r\n\r\n"), 501);

    /* Host e versão. */
    CHECK_INT_EQ(run_s("GET / HTTP/1.1\r\n\r\n"), 400);
    CHECK_INT_EQ(run_s("GET / HTTP/1.1\r\nHost: a\r\nHost: b\r\n\r\n"), 400);
    CHECK_INT_EQ(run_s("GET / HTTP/1.0\r\n\r\n"), 0);
    CHECK_INT_EQ(run_s("GET / HTTP/2.0\r\nHost: h\r\n\r\n"), 505);
    CHECK_INT_EQ(run_s("GET / HTTP/1.2\r\nHost: h\r\n\r\n"), 505);
    CHECK_INT_EQ(run_s("GET / HTTP/0.9\r\n\r\n"), 505);
    CHECK_INT_EQ(run_s("GET / HTTP/1\r\nHost: h\r\n\r\n"), 400);
    CHECK_INT_EQ(run_s("GET / HTTP/1.x\r\nHost: h\r\n\r\n"), 400);
    CHECK_INT_EQ(run_s("GET / http/1.1\r\nHost: h\r\n\r\n"), 400);
    CHECK_INT_EQ(run_s("GET / HTTP/1.10\r\nHost: h\r\n\r\n"), 400);

    /* Sintaxe. */
    CHECK_INT_EQ(run_s("GET / HTTP/1.1\r\nHost: h\r\nX: a\r\n b\r\n\r\n"), 400);
    CHECK_INT_EQ(run_s("GET / HTTP/1.1\r\nHost: h\r\nX: a\r\n\tb\r\n\r\n"), 400);
    CHECK_INT_EQ(run_s("GET / HTTP/1.1\r\nHost : h\r\n\r\n"), 400);
    CHECK_INT_EQ(run_s("GET / HTTP/1.1\r\nHost: h\r\nSemDoisPontos\r\n\r\n"), 400);
    CHECK_INT_EQ(run_s("GET / HTTP/1.1\r\nHost: h\r\n: vazio\r\n\r\n"), 400);
    CHECK_INT_EQ(run_s("GET / HTTP/1.1\r\nHost: h\rX: y\r\n\r\n"), 400);
    CHECK_INT_EQ(run_s("GET / HTTP/1.1\r\nHost: h\r\nX: a\rb\r\n\r\n"), 400);
    CHECK_INT_EQ(run_s("GET /\r HTTP/1.1\r\nHost: h\r\n\r\n"), 400);
    CHECK_INT_EQ(run_s("get / HTTP/1.1\r\nHost: h\r\n\r\n"), 400);
    CHECK_INT_EQ(run_s("ABCDEFGHIJKLMNOP / HTTP/1.1\r\nHost: h\r\n\r\n"), 400);
    CHECK_INT_EQ(run_s("ABCDEFGHIJKLMNO / HTTP/1.1\r\nHost: h\r\n\r\n"), 0);
    CHECK_STR_EQ(req.method, "ABCDEFGHIJKLMNO");
    CHECK_INT_EQ(run_s("GET  / HTTP/1.1\r\nHost: h\r\n\r\n"), 400);
    CHECK_INT_EQ(run_s("GET /  HTTP/1.1\r\nHost: h\r\n\r\n"), 400);
    CHECK_INT_EQ(run_s(" GET / HTTP/1.1\r\nHost: h\r\n\r\n"), 400);
    CHECK_INT_EQ(run_s("GET * HTTP/1.1\r\nHost: h\r\n\r\n"), 400);
    CHECK_INT_EQ(run_s("GET http://h/x HTTP/1.1\r\nHost: h\r\n\r\n"), 400);
    CHECK_INT_EQ(run_s("GET /\x80 HTTP/1.1\r\nHost: h\r\n\r\n"), 400);
    /* Valor com obs-text e espaços internos é aceito. */
    CHECK_INT_EQ(run_s("GET / HTTP/1.1\r\nHost: h\r\nX: a b\xc3\xa9\r\n\r\n"), 0);

    /* Precedência. */
    x.len = 0;
    request_line(&x, 8193);
    puts_(&x, "\r\n");
    for (int i = 0; i < 70; i++) puts_(&x, "X: v\r\n");
    puts_(&x, "\r\n");
    CHECK_INT_EQ(run(&x), 414);
    CHECK_INT_EQ(run_s("POST / HTTP/1.1\r\nHost: h\r\nTransfer-Encoding: chunked\r\n"
                       "Content-Length: abc\r\n\r\n"),
                 501);
    CHECK_INT_EQ(run_s("GET / HTTP/2.0\r\nHost : h\r\n\r\n"), 505);
    CHECK_INT_EQ(run_s("POST / HTTP/1.1\r\nContent-Length: 2000000\r\n\r\n"), 413);
    CHECK_INT_EQ(run_s("POST / HTTP/1.1\r\nHost : h\r\nTransfer-Encoding: chunked\r\n\r\n"), 400);
    x.len = 0;
    puts_(&x, "GET / HTTP/1.1\r\nHost : h\r\n");
    for (int i = 0; i < 70; i++) puts_(&x, "X: v\r\n");
    puts_(&x, "\r\n");
    CHECK_INT_EQ(run(&x), 431);

    /* Limites customizados pelo chamador. */
    http_limits lim;
    http_limits_default(&lim);
    lim.max_headers = 2;
    int st = 0;
    const char *three = "GET / HTTP/1.1\r\nHost: h\r\nA: 1\r\nB: 2\r\n\r\n";
    CHECK_INT_EQ(http_parse_head(three, strlen(three), &lim, &req, &st), HTTP_PARSE_ERROR);
    CHECK_INT_EQ(st, 431);

    free(x.b);
}
