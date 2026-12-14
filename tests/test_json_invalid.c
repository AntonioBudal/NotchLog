/*
 * test_json_invalid.c — documentos JSON inválidos: código de erro e posição exata
 * (offset, linha, coluna), chaves duplicadas e limites de profundidade e tamanho.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "harness.h"
#include "json.h"

typedef struct {
    const char *doc;
    json_err_code code;
    size_t offset, line, column;
} bad_case;

/* Documentos de uma linha: coluna = offset + 1. */
#define L1(d, c, off) {d, c, off, 1, (off) + 1}

static const bad_case cases[] = {
    /* Sintaxe e estrutura */
    L1("[1,2,]", JSON_ERR_SYNTAX, 5),
    L1("{\"a\":1,}", JSON_ERR_SYNTAX, 7),
    L1("['a']", JSON_ERR_SYNTAX, 1),
    L1("{a:1}", JSON_ERR_SYNTAX, 1),
    L1("{\"a\" 1}", JSON_ERR_SYNTAX, 5),
    L1("{\"a\"}", JSON_ERR_SYNTAX, 4),
    L1("[1 2]", JSON_ERR_SYNTAX, 3),
    L1("1 2", JSON_ERR_TRAILING, 2),
    L1("{} x", JSON_ERR_TRAILING, 3),
    L1("", JSON_ERR_UNEXPECTED_END, 0),
    L1("   ", JSON_ERR_UNEXPECTED_END, 3),
    L1("\"abc", JSON_ERR_UNEXPECTED_END, 4),
    L1("\"abc\\", JSON_ERR_UNEXPECTED_END, 5),
    L1("[1,2", JSON_ERR_UNEXPECTED_END, 4),
    L1("{\"a\":1", JSON_ERR_UNEXPECTED_END, 6),
    L1("[1]//c", JSON_ERR_TRAILING, 3),
    L1("/* c */ 1", JSON_ERR_SYNTAX, 0),
    L1("True", JSON_ERR_SYNTAX, 0),
    L1("nul", JSON_ERR_UNEXPECTED_END, 3),
    L1("[tru]", JSON_ERR_SYNTAX, 1),
    L1("\xef\xbb\xbf{}", JSON_ERR_SYNTAX, 0),
    /* Números */
    L1("01", JSON_ERR_NUMBER, 1),
    L1("+1", JSON_ERR_SYNTAX, 0),
    L1(".5", JSON_ERR_SYNTAX, 0),
    L1("1.", JSON_ERR_NUMBER, 2),
    L1("1e", JSON_ERR_NUMBER, 2),
    L1("1.5e+", JSON_ERR_NUMBER, 5),
    L1("NaN", JSON_ERR_SYNTAX, 0),
    L1("Infinity", JSON_ERR_SYNTAX, 0),
    L1("-", JSON_ERR_NUMBER, 1),
    L1("[-]", JSON_ERR_NUMBER, 2),
    L1("0x1F", JSON_ERR_TRAILING, 1),
    L1("1e309", JSON_ERR_NUMBER_RANGE, 0),
    L1("[1,-1e400000]", JSON_ERR_NUMBER_RANGE, 3),
    /* Strings, escapes e UTF-8 */
    L1("\"\\x\"", JSON_ERR_BAD_ESCAPE, 1),
    L1("\"\\u12\"", JSON_ERR_BAD_ESCAPE, 1),
    L1("\"\\u12zz\"", JSON_ERR_BAD_ESCAPE, 1),
    L1("\"\\ud800\"", JSON_ERR_BAD_SURROGATE, 1),
    L1("\"\\udc00\"", JSON_ERR_BAD_SURROGATE, 1),
    L1("\"\\ud800\\u0041\"", JSON_ERR_BAD_SURROGATE, 1),
    L1("\"a\tb\"", JSON_ERR_CONTROL_CHAR, 2),
    L1("\"a\nb\"", JSON_ERR_CONTROL_CHAR, 2),
    L1("\"\xc0\xaf\"", JSON_ERR_BAD_UTF8, 1),
    L1("\"a\x80\"", JSON_ERR_BAD_UTF8, 2),
    L1("\"\xc3\"", JSON_ERR_BAD_UTF8, 1),
    L1("\"\xe2\x82", JSON_ERR_BAD_UTF8, 1),
    L1("\"\xed\xa0\x80\"", JSON_ERR_BAD_UTF8, 1),
    L1("\"\xf4\x90\x80\x80\"", JSON_ERR_BAD_UTF8, 1),
    L1("\"\xff\"", JSON_ERR_BAD_UTF8, 1),
    /* Chaves duplicadas */
    L1("{\"a\":1,\"a\":2}", JSON_ERR_DUP_KEY, 7),
    L1("{\"x\":{\"b\":1,\"b\":2}}", JSON_ERR_DUP_KEY, 12),
    L1("{\"a\":1,\"b\":2,\"a\":3,\"b\":4}", JSON_ERR_DUP_KEY, 13),
    /* Posição em documento de várias linhas */
    {"{\n  \"a\": 1,\n  \"b\": tru\n}", JSON_ERR_SYNTAX, 19, 3, 8},
    {"[\n1,\n2,\n]", JSON_ERR_SYNTAX, 8, 4, 1},
};

static void check_case(const bad_case *c, size_t len, const json_limits *lim) {
    json_error e;
    memset(&e, 0x5a, sizeof e);
    json_value *v = json_parse(c->doc, len, lim, &e);
    CHECK(v == NULL);
    json_free(v);
    CHECK_STR_EQ(json_err_name(e.code), json_err_name(c->code));
    CHECK_INT_EQ(e.offset, c->offset);
    CHECK_INT_EQ(e.line, c->line);
    CHECK_INT_EQ(e.column, c->column);
    CHECK(e.message[0] != '\0' && memchr(e.message, '\0', sizeof e.message) != NULL);
}

SUITE(json_invalid) {
    size_t n = sizeof cases / sizeof cases[0];
    CHECK(n >= 40);
    for (size_t i = 0; i < n; i++) {
        unsigned long before = harness_failures;
        check_case(&cases[i], strlen(cases[i].doc), NULL);
        if (harness_failures != before) fprintf(stderr, "  ^ caso %zu: %s\n", i, cases[i].doc);
    }
    /* Sem err: só devolve NULL. */
    CHECK(json_parse("[1,]", 4, NULL, NULL) == NULL);

    /* Profundidade: 32 OK, 33 → DEPTH. */
    char *deep = malloc(100000);
    if (deep == NULL) return;
    memset(deep, '[', 33);
    memset(deep + 33, ']', 33);
    bad_case d33 = {deep, JSON_ERR_DEPTH, 32, 1, 33};
    check_case(&d33, 66, NULL);
    json_value *ok = json_parse(deep + 1, 64, NULL, NULL); /* 32 '[' + 32 ']' */
    CHECK(ok != NULL);
    json_free(ok);
    /* 100000 '[' → DEPTH sem estourar a pilha. */
    memset(deep, '[', 100000);
    check_case(&d33, 100000, NULL);
    /* Limite menor passado pelo chamador. */
    json_limits lim = {.max_depth = 2, .max_size = 0};
    bad_case d3 = {"[[[]]]", JSON_ERR_DEPTH, 2, 1, 3};
    check_case(&d3, 6, &lim);
    ok = json_parse("[[]]", 4, &lim, NULL);
    CHECK(ok != NULL);
    json_free(ok);
    /* max_depth gigante é limitado ao teto: continua sem crash. */
    json_limits huge = {.max_depth = (size_t)-1, .max_size = 0};
    bad_case dcap = {deep, JSON_ERR_DEPTH, JSON_MAX_DEPTH_CAP, 1, JSON_MAX_DEPTH_CAP + 1};
    check_case(&dcap, 100000, &huge);
    free(deep);

    /* Tamanho: igual a max_size OK, +1 → SIZE. */
    json_limits small = {.max_depth = 0, .max_size = 7};
    ok = json_parse("[1,2,3]", 7, &small, NULL);
    CHECK(ok != NULL);
    json_free(ok);
    bad_case sz = {"[1,2,3] ", JSON_ERR_SIZE, 7, 1, 8};
    check_case(&sz, 8, &small);
    /* Padrão de 1 MiB. */
    size_t big_len = JSON_DEFAULT_MAX_SIZE + 1;
    char *big = malloc(big_len);
    if (big == NULL) return;
    memset(big, ' ', big_len);
    big[0] = '1';
    json_error e;
    CHECK(json_parse(big, big_len, NULL, &e) == NULL);
    CHECK_INT_EQ(e.code, JSON_ERR_SIZE);
    ok = json_parse(big, big_len - 1, NULL, &e);
    CHECK(ok != NULL);
    json_free(ok);
    free(big);

    /* Objeto com 100 mil chaves únicas é aceito; uma duplicata no fim é rejeitada. */
    size_t cap = 100000 * 16 + 64, len = 0;
    char *doc = malloc(cap);
    if (doc == NULL) return;
    doc[len++] = '{';
    for (int i = 0; i < 100000; i++)
        len += (size_t)sprintf(doc + len, "%s\"k%d\":%d", i ? "," : "", i, i);
    size_t close_at = len;
    doc[len++] = '}';
    json_limits big_lim = {.max_depth = 0, .max_size = 4u * 1024u * 1024u};
    json_value *obj = json_parse(doc, len, &big_lim, &e);
    CHECK(obj != NULL);
    CHECK_INT_EQ(json_object_len(obj), 100000);
    CHECK(json_number(json_object_get(obj, "k99999")) == 99999.0);
    json_free(obj);
    len = close_at;
    size_t dup_off = len + 1;
    len += (size_t)sprintf(doc + len, ",\"k5\":0}");
    CHECK(json_parse(doc, len, &big_lim, &e) == NULL);
    CHECK_INT_EQ(e.code, JSON_ERR_DUP_KEY);
    CHECK_INT_EQ(e.offset, dup_off);
    free(doc);
}
