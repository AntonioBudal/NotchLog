/*
 * test_static.c — arquivos estáticos: conteúdo, MIME, HEAD, /vendor/, 404, 405, query,
 * symlink interno e arquivo grande.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fixtures.h"
#include "harness.h"
#include "net_util.h"

static uint16_t port;

static net_response *req(const char *method, const char *target) {
    char r[512];
    snprintf(r, sizeof r, "%s %s HTTP/1.1\r\nHost: localhost\r\n\r\n", method, target);
    return net_request_str(port, r);
}

static void expect_file(const char *target, const char *content, size_t len, const char *mime) {
    char want_len[32];
    snprintf(want_len, sizeof want_len, "%zu", len);

    net_response *g = req("GET", target);
    CHECK(g != NULL);
    if (g) {
        CHECK_INT_EQ(g->status, 200);
        CHECK_STR_EQ(net_header(g, "Content-Type"), mime);
        CHECK_STR_EQ(net_header(g, "Content-Length"), want_len);
        CHECK_STR_EQ(net_header(g, "Connection"), "close");
        CHECK_STR_EQ(net_header(g, "X-Content-Type-Options"), "nosniff");
        CHECK_STR_EQ(net_header(g, "Cache-Control"), "no-store");
        CHECK_INT_EQ(g->body_len, len);
        if (g->body_len == len) CHECK_MEM_EQ(g->body, content, len);
        if (g->status != 200) CHECK_STR_EQ(target, "(alvo que falhou)");
    }

    net_response *h = req("HEAD", target);
    CHECK(h != NULL);
    if (h && g) {
        CHECK_INT_EQ(h->status, 200);
        CHECK_STR_EQ(net_header(h, "Content-Type"), net_header(g, "Content-Type"));
        CHECK_STR_EQ(net_header(h, "Content-Length"), want_len);
        CHECK_INT_EQ(h->body_len, 0);
    }
    net_response_free(g);
    net_response_free(h);
}

static void expect_status(const char *method, const char *target, int status,
                          const char *allow) {
    net_response *r = req(method, target);
    CHECK(r != NULL);
    if (r == NULL) return;
    CHECK_INT_EQ(r->status, status);
    if (r->status != status) CHECK_STR_EQ(target, "(alvo que falhou)");
    CHECK_STR_EQ(net_header(r, "Allow"), allow);
    CHECK_STR_EQ(net_header(r, "Content-Type"), "application/json");
    net_response_free(r);
}

#define S(x) x, strlen(x)

SUITE(static) {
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
    port = server_port(s);

    expect_file("/", S(FIX_INDEX_HTML), "text/html; charset=utf-8");
    expect_file("/index.html", S(FIX_INDEX_HTML), "text/html; charset=utf-8");
    expect_file("/css/base.css", S(FIX_BASE_CSS), "text/css; charset=utf-8");
    expect_file("/js/app.js", S(FIX_APP_JS), "text/javascript; charset=utf-8");
    expect_file("/img/icone.svg", S(FIX_ICONE_SVG), "image/svg+xml");
    expect_file("/dados.json", S(FIX_DADOS_JSON), "application/json");
    expect_file("/arquivo.bin", S(FIX_ARQUIVO_BIN), "application/octet-stream");
    expect_file("/CAIXA.CSS", S(FIX_CAIXA_CSS), "text/css; charset=utf-8");
    expect_file("/vendor/vue.esm-browser.prod.js", S(FIX_VUE_JS),
                "text/javascript; charset=utf-8");
    expect_file("/css/base.css?v=2", S(FIX_BASE_CSS), "text/css; charset=utf-8");
    expect_file("/css/%62ase.css", S(FIX_BASE_CSS), "text/css; charset=utf-8");
    expect_file("/interno.css", S(FIX_BASE_CSS), "text/css; charset=utf-8");

    /* Arquivo maior que 16 KiB chega íntegro. */
    unsigned char *big = malloc(FIX_GRANDE_LEN);
    if (big) {
        for (size_t i = 0; i < FIX_GRANDE_LEN; i++) big[i] = fixture_grande_byte(i);
        expect_file("/grande.bin", (const char *)big, FIX_GRANDE_LEN, "application/octet-stream");
        free(big);
    }

    /* 404: inexistente, diretório, vendor sem arquivo. */
    expect_status("GET", "/nao-existe.html", 404, NULL);
    expect_status("GET", "/sub", 404, NULL);
    expect_status("GET", "/sub/", 404, NULL);
    expect_status("GET", "/css", 404, NULL);
    expect_status("GET", "/vendor/", 404, NULL);
    expect_status("GET", "/vendor/nao-existe.js", 404, NULL);
    expect_status("GET", "/vendor", 404, NULL);
    expect_status("HEAD", "/nao-existe.html", 404, NULL);

    /* 405 com Allow. */
    expect_status("POST", "/", 405, "GET, HEAD");
    expect_status("DELETE", "/css/base.css", 405, "GET, HEAD");
    expect_status("PUT", "/vendor/vue.esm-browser.prod.js", 405, "GET, HEAD");

    server_stop(s);
    fixture_destroy(&f);
}
