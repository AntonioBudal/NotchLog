/*
 * test_traversal.c — bateria de travessia de diretório ponta a ponta. Cada alvo é enviado
 * bruto (sem normalização); a resposta precisa ser 400 ou 404 e nunca pode conter o
 * segredo da fixture nem bytes do Makefile do repositório.
 */
#include <stdio.h>
#include <string.h>

#include "fixtures.h"
#include "harness.h"
#include "net_util.h"

static const char *const targets[] = {
    "/../Makefile",
    "/css/../../segredo.txt",
    "/vendor/../segredo.txt",
    "/vendor/%2e%2e/segredo.txt",
    "/%2e%2e/%2e%2e/Makefile",
    "/%2E%2E/segredo.txt",
    "/.%2e/segredo.txt",
    "/%2e./segredo.txt",
    "/..%2fsegredo.txt",
    "/..%5csegredo.txt",
    "/..%5Csegredo.txt",
    "/..\\segredo.txt",
    "/css/%2e%2e/%2e%2e/segredo.txt",
    "/vendor/..%2f..%2fMakefile",
    "/vendor/%2e%2e%2f%2e%2e%2fMakefile",
    "/./../segredo.txt",
    "/css/./../../Makefile",
    "/fuga.txt",
    "/fugadir/segredo.txt",
    "/fugadir/",
    "/fugadir",
    "/makefile.txt",
    "/index.html%00.css",
    "/segredo.txt%00",
    "//etc/passwd",
    "/etc/passwd",
    "//segredo.txt",
    "http://localhost/../segredo.txt",
    "http://localhost/segredo.txt",
    "*",
    "../segredo.txt",
    "/%252e%252e/segredo.txt",
    "/....//segredo.txt",
    "/vendor/../../Makefile",
    "/vendor/fuga",
    "/%2e%2e",
    "/..",
};

SUITE(traversal) {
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

    size_t n = sizeof targets / sizeof targets[0];
    CHECK(n >= 20);
    for (size_t i = 0; i < n; i++) {
        char req[512];
        snprintf(req, sizeof req, "GET %s HTTP/1.1\r\nHost: localhost\r\n\r\n", targets[i]);
        net_response *r = net_request_str(port, req);
        CHECK(r != NULL);
        if (r == NULL) continue;
        unsigned long before = harness_failures;
        CHECK(r->status == 400 || r->status == 404);
        CHECK(!net_body_contains(r, FIX_SECRET_MARK));
        CHECK(!net_body_contains(r, FIX_MAKEFILE_MARK));
        CHECK(!net_body_contains(r, "root:"));
        if (harness_failures != before)
            fprintf(stderr, "  ^ alvo %s → status %d\n", targets[i], r->status);
        net_response_free(r);
    }

    /* Controle: o symlink interno continua funcionando, e o segredo existe de fato. */
    net_response *ok = net_request_str(port, "GET /interno.css HTTP/1.1\r\nHost: h\r\n\r\n");
    CHECK(ok != NULL && ok->status == 200);
    net_response_free(ok);

    server_stop(s);
    fixture_destroy(&f);
}
