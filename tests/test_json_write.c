/*
 * test_json_write.c — construção, posse, serialização e ida e volta do JSON (json.h).
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "harness.h"
#include "json.h"
#include "json_corpus.h"

static void check_ser(const json_value *v, const char *want) {
    size_t n = 0;
    char *s = json_serialize(v, &n);
    CHECK_STR_EQ(s, want);
    if (s) CHECK_INT_EQ(n, strlen(want));
    free(s);
}

static void check_num(double d, const char *want) {
    json_value *v = json_new_number(d);
    CHECK(v != NULL);
    if (v) check_ser(v, want);
    json_free(v);
}

SUITE(json_write) {
    /* Construção e posse. */
    json_value *root = json_new_object();
    json_value *arr = json_new_array();
    CHECK(root && arr);
    CHECK_INT_EQ(json_array_append(arr, json_new_number(1)), 0);
    CHECK_INT_EQ(json_array_append(arr, json_new_bool(true)), 0);
    CHECK_INT_EQ(json_array_append(arr, json_new_null()), 0);
    CHECK_INT_EQ(json_array_append(arr, json_new_string("x", 1)), 0);
    CHECK_INT_EQ(json_object_set(root, "lista", 5, arr), 0);
    CHECK_INT_EQ(json_object_set(root, "n", 1, json_new_number(-2.5)), 0);
    check_ser(root, "{\"lista\":[1,true,null,\"x\"],\"n\":-2.5}");

    /* Chave duplicada: −1 e a posse fica com o chamador. */
    json_value *dup = json_new_string("d", 1);
    CHECK_INT_EQ(json_object_set(root, "n", 1, dup), -1);
    json_free(dup);
    /* Falhas de tipo: posse continua com o chamador. */
    json_value *loose = json_new_null();
    CHECK_INT_EQ(json_array_append(root, loose), -1);
    CHECK_INT_EQ(json_object_set(arr, "k", 1, loose), -1);
    CHECK_INT_EQ(json_array_append(arr, NULL), -1);
    CHECK_INT_EQ(json_array_append(arr, arr), -1);
    CHECK_INT_EQ(json_object_set(root, "\xff", 1, loose), -1);
    json_free(loose);
    json_free(root);

    /* json_new_string valida UTF-8 e aceita \0 interno. */
    CHECK(json_new_string("\xc3\x28", 2) == NULL);
    CHECK(json_new_string("\xed\xa0\x80", 3) == NULL);
    json_value *z = json_new_string("a\0b", 3);
    CHECK(z != NULL);
    if (z) check_ser(z, "\"a\\u0000b\"");
    json_free(z);

    /* Escapes. */
    const char raw[] = "\" \\ / \b \f \n \r \t \x1f \x01 \x7f \xc3\xa9";
    json_value *s = json_new_string(raw, sizeof raw - 1);
    CHECK(s != NULL);
    if (s) check_ser(s, "\"\\\" \\\\ / \\b \\f \\n \\r \\t \\u001f \\u0001 \x7f \xc3\xa9\"");
    json_free(s);

    /* Números. */
    check_num(0, "0");
    check_num(42, "42");
    check_num(-7, "-7");
    check_num(1e15, "1000000000000000");
    check_num(9007199254740992.0, "9007199254740992");
    check_num(9007199254740994.0, "9007199254740994");
    check_num(0.1, "0.1");
    check_num(5.5, "5.5");
    check_num(0.1 + 0.2, "0.30000000000000004");
    check_num(1e-06, "1e-06");
    check_num(123456789.123456, "123456789.123456");
    check_num(1.0 / 3.0, "0.3333333333333333");
    check_num(2.0 / 3.0, "0.6666666666666666");
    check_num(1.5, "1.5");
    check_num(1e300, "1e+300");
    check_num(-2.5e-300, "-2.5e-300");
    CHECK(json_new_number(NAN) == NULL);
    CHECK(json_new_number(INFINITY) == NULL);
    CHECK(json_new_number(-INFINITY) == NULL);

    /* Decimais: ida e volta bit a bit (semente fixa), e nunca mais longos que 17 dígitos. */
    {
        uint64_t x = 0x9e3779b97f4a7c15u;
        int exatos = 0, total = 0;
        for (int i = 0; i < 5000; i++) {
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
            double d;
            if (i % 3 == 0) d = (double)(x % 1000000000000u) / 1e6;      /* até 6 casas */
            else if (i % 3 == 1) d = (double)(x >> 11) / 9007199254740992.0 * 1e9;
            else {
                uint64_t bits = x & 0x7fefffffffffffffu; /* finito qualquer */
                memcpy(&d, &bits, sizeof d);
            }
            json_value *v = json_new_number(d);
            char *text = v ? json_serialize(v, NULL) : NULL;
            json_value *w = text ? json_parse(text, strlen(text), NULL, NULL) : NULL;
            double back = w ? json_number(w) : -1;
            total++;
            if (w && memcmp(&back, &d, sizeof d) == 0 && strlen(text) <= 24) exatos++;
            else if (text) fprintf(stderr, "decimal sem ida e volta: %s\n", text);
            json_free(w);
            free(text);
            json_free(v);
        }
        CHECK_INT_EQ(exatos, total);
    }

    /* json_clone: todos os tipos, aninhado, independente da origem, '\0' interno. */
    {
        const char doc[] = "{\"a\":[1,2.5,true,false,null,\"x\\u0000y\",{\"b\":{}}],\"c\":\"ção\","
                           "\"d\":[],\"e\":-0}";
        json_value *v = json_parse(doc, sizeof doc - 1, NULL, NULL);
        json_value *c = json_clone(v);
        CHECK(c != NULL && c != v);
        CHECK(json_equal(v, c));
        char *s1 = json_serialize(v, NULL);
        json_free(v); /* a cópia precisa sobreviver à origem */
        char *s2 = json_serialize(c, NULL);
        CHECK_STR_EQ(s2, s1);
        size_t n = 0;
        const char *xy = json_string(json_array_get(json_object_get(c, "a"), 5), &n);
        CHECK(xy != NULL && n == 3 && memcmp(xy, "x\0y", 4) == 0);
        CHECK_INT_EQ(json_array_append(json_object_get(c, "d"), json_new_null()), 0);
        free(s1);
        free(s2);
        json_free(c);
        CHECK(json_clone(NULL) == NULL);
        static const char *const leaves[] = {"null", "true", "false", "0", "-1.5", "\"\"", "[]", "{}"};
        for (size_t i = 0; i < sizeof leaves / sizeof leaves[0]; i++) {
            json_value *l = json_parse(leaves[i], strlen(leaves[i]), NULL, NULL);
            json_value *lc = json_clone(l);
            check_ser(lc, leaves[i]);
            json_free(l);
            json_free(lc);
        }
    }

    /* Montagem encadeada: consome sempre; NULL contamina e libera. */
    {
        json_value *o = json_new_object();
        json_object_put(&o, "a", json_new_number(1));
        json_value *arr = json_new_array();
        json_array_put(&arr, json_new_bool(true));
        json_object_put(&o, "b", arr);
        check_ser(o, "{\"a\":1,\"b\":[true]}");
        json_object_put(&o, "a", json_new_number(2)); /* chave repetida → falha */
        CHECK(o == NULL);
        json_object_put(&o, "c", json_new_null()); /* já NULL: só libera */
        CHECK(o == NULL);
        json_value *a2 = json_new_array();
        json_array_put(&a2, NULL);
        CHECK(a2 == NULL);
    }

    /* Profundidade: 32 serializa, 33 → NULL. */
    json_value *top = json_new_array(), *cur = top;
    for (int i = 1; i < 32; i++) {
        json_value *n = json_new_array();
        json_array_append(cur, n);
        cur = n;
    }
    char *out = json_serialize(top, NULL);
    CHECK(out != NULL);
    free(out);
    json_value *extra = json_new_object();
    CHECK_INT_EQ(json_array_append(cur, extra), 0);
    CHECK(json_serialize(top, NULL) == NULL);
    json_free(top);

    /* Ida e volta em todo o corpus válido. */
    for (size_t i = 0; i < json_valid_corpus_len; i++) {
        const char *doc = json_valid_corpus[i];
        json_value *v = json_parse(doc, strlen(doc), NULL, NULL);
        CHECK(v != NULL);
        if (v == NULL) continue;
        size_t n = 0;
        char *text = json_serialize(v, &n);
        CHECK(text != NULL);
        if (text) {
            CHECK_INT_EQ(strlen(text), n);
            json_value *w = json_parse(text, n, NULL, NULL);
            CHECK(json_equal(v, w));
            if (!json_equal(v, w)) CHECK_STR_EQ(text, doc);
            /* Serialização é estável. */
            char *again = json_serialize(w, NULL);
            CHECK_STR_EQ(again, text);
            free(again);
            json_free(w);
        }
        free(text);
        json_free(v);
    }
    /* -0 preserva o sinal. */
    json_value *nz = json_parse("-0", 2, NULL, NULL);
    check_ser(nz, "-0");
    json_free(nz);

    /* json_err_name não nulo para todos os códigos. */
    for (int c = JSON_OK; c <= JSON_ERR_NOMEM; c++) {
        const char *name = json_err_name((json_err_code)c);
        CHECK(name != NULL && strncmp(name, "JSON_", 5) == 0 && strcmp(name, "JSON_ERR_?") != 0);
    }
    CHECK_STR_EQ(json_err_name(JSON_ERR_DEPTH), "JSON_ERR_DEPTH");
    CHECK_STR_EQ(json_err_name((json_err_code)999), "JSON_ERR_?");
}
