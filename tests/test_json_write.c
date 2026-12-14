/*
 * test_json_write.c — construção, posse, serialização e ida e volta do JSON (json.h).
 */
#include <math.h>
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
    check_num(0.1, "0.10000000000000001");
    check_num(1.5, "1.5");
    check_num(1e300, "1.0000000000000001e+300");
    CHECK(json_new_number(NAN) == NULL);
    CHECK(json_new_number(INFINITY) == NULL);
    CHECK(json_new_number(-INFINITY) == NULL);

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
