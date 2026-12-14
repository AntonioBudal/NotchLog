/*
 * test_json.c — leitura de documentos JSON válidos e acessores (json.h).
 */
#include <string.h>

#include "harness.h"
#include "json.h"
#include "json_corpus.h"

const char *const json_valid_corpus[] = {
    "null",
    "true",
    "false",
    "0",
    "-0",
    "1.5e3",
    "1E-5",
    "9007199254740992",
    "1e308",
    "-123.456",
    "0.1",
    "\"\"",
    "\"texto simples\"",
    "\"\\\" \\\\ \\/ \\b \\f \\n \\r \\t\"",
    "\"\\u00e9\"",
    "\"\\ud83d\\ude00\"",
    "\"a\\u0000b\"",
    "\"\xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80\"",
    "\"\\u001f\\u007f\"",
    "[]",
    "{}",
    "[1,2,3]",
    "{\"a\":1,\"b\":[true,false,null],\"c\":{\"d\":\"e\"}}",
    " \t\n\r[ \t\n\r1 \t\n\r, \t\n\r{ \t\n\r\"k\" \t\n\r: \t\n\r\"v\" \t\n\r} \t\n\r] \t\n\r",
    "[[[[[[[[[[]]]]]]]]]]",
    "{\"z\":1,\"a\":2,\"m\":3}",
    "[{\"\":\"chave vazia\"},{\"a\":{\"b\":{\"c\":[1,[2,[3]]]}}}]",
    "{\"a\":1,\"A\":2,\"a \":3}",
};
const size_t json_valid_corpus_len = sizeof json_valid_corpus / sizeof json_valid_corpus[0];

bool json_equal(const json_value *a, const json_value *b) {
    if (a == NULL || b == NULL) return a == b;
    if (json_type_of(a) != json_type_of(b)) return false;
    switch (json_type_of(a)) {
    case JSON_NULL:
        return true;
    case JSON_BOOL:
        return json_bool(a) == json_bool(b);
    case JSON_NUMBER:
        return json_number(a) == json_number(b);
    case JSON_STRING: {
        size_t la, lb;
        const char *sa = json_string(a, &la), *sb = json_string(b, &lb);
        return la == lb && memcmp(sa, sb, la) == 0;
    }
    case JSON_ARRAY:
        if (json_array_len(a) != json_array_len(b)) return false;
        for (size_t i = 0; i < json_array_len(a); i++)
            if (!json_equal(json_array_get(a, i), json_array_get(b, i))) return false;
        return true;
    case JSON_OBJECT:
        if (json_object_len(a) != json_object_len(b)) return false;
        for (size_t i = 0; i < json_object_len(a); i++) {
            size_t la, lb;
            const char *ka = json_object_key_at(a, i, &la), *kb = json_object_key_at(b, i, &lb);
            if (la != lb || memcmp(ka, kb, la) != 0) return false;
            if (!json_equal(json_object_value_at(a, i), json_object_value_at(b, i)))
                return false;
        }
        return true;
    }
    return false;
}

static json_value *P(const char *s) { return json_parse(s, strlen(s), NULL, NULL); }

static void check_string(const char *doc, const char *want, size_t want_len) {
    json_value *v = P(doc);
    CHECK(v != NULL);
    if (v == NULL) return;
    CHECK_INT_EQ(json_type_of(v), JSON_STRING);
    size_t n = 0;
    const char *s = json_string(v, &n);
    CHECK_INT_EQ(n, want_len);
    if (n == want_len) CHECK_MEM_EQ(s, want, n);
    CHECK(s != NULL && s[n] == '\0');
    json_free(v);
}

static void check_number(const char *doc, double want) {
    json_value *v = P(doc);
    CHECK(v != NULL);
    if (v == NULL) return;
    CHECK_INT_EQ(json_type_of(v), JSON_NUMBER);
    CHECK(json_number(v) == want);
    json_free(v);
}

SUITE(json_valid) {
    /* Todo o corpus é aceito. */
    for (size_t i = 0; i < json_valid_corpus_len; i++) {
        json_error e;
        json_value *v = json_parse(json_valid_corpus[i], strlen(json_valid_corpus[i]), NULL, &e);
        CHECK(v != NULL);
        if (v == NULL) CHECK_STR_EQ(json_valid_corpus[i], e.message);
        else CHECK_INT_EQ(e.code, JSON_OK);
        json_free(v);
    }

    /* Tipos simples. */
    json_value *v = P("null");
    CHECK(v && json_type_of(v) == JSON_NULL);
    json_free(v);
    v = P("true");
    CHECK(v && json_type_of(v) == JSON_BOOL && json_bool(v));
    json_free(v);
    v = P(" false ");
    CHECK(v && json_type_of(v) == JSON_BOOL && !json_bool(v));
    json_free(v);

    /* Escapes, UTF-8, substitutos, \u0000. */
    check_string("\"\\\" \\\\ \\/ \\b \\f \\n \\r \\t\"", "\" \\ / \b \f \n \r \t", 15);
    check_string("\"\\u00e9\"", "\xc3\xa9", 2);
    check_string("\"\\u00E9\"", "\xc3\xa9", 2);
    check_string("\"\\ud83d\\ude00\"", "\xf0\x9f\x98\x80", 4);
    check_string("\"a\\u0000b\"", "a\0b", 3);
    check_string("\"\xc3\xa9\"", "\xc3\xa9", 2);
    check_string("\"\"", "", 0);
    check_string("\"\\u20ac\"", "\xe2\x82\xac", 3);

    /* Números. */
    check_number("0", 0.0);
    check_number("-0", -0.0);
    check_number("1.5e3", 1500.0);
    check_number("1E-5", 1e-5);
    check_number("9007199254740992", 9007199254740992.0);
    check_number("1e308", 1e308);
    check_number("1e-400", 0.0);
    check_number("-12.5E+1", -125.0);
    check_number("123456789", 123456789.0);

    /* Aninhamento misto e ordem de inserção. */
    v = P("{\"z\":1,\"a\":[true,{\"x\":null}],\"m\":\"s\"}");
    CHECK(v != NULL);
    if (v) {
        CHECK_INT_EQ(json_type_of(v), JSON_OBJECT);
        CHECK_INT_EQ(json_object_len(v), 3);
        CHECK_STR_EQ(json_object_key_at(v, 0, NULL), "z");
        CHECK_STR_EQ(json_object_key_at(v, 1, NULL), "a");
        CHECK_STR_EQ(json_object_key_at(v, 2, NULL), "m");
        CHECK(json_object_key_at(v, 3, NULL) == NULL);
        CHECK(json_object_value_at(v, 3) == NULL);
        json_value *a = json_object_get(v, "a");
        CHECK(a != NULL && json_type_of(a) == JSON_ARRAY);
        CHECK_INT_EQ(json_array_len(a), 2);
        CHECK(json_array_get(a, 2) == NULL);
        CHECK(json_array_get(a, 1000) == NULL);
        json_value *inner = json_array_get(a, 1);
        CHECK(inner != NULL && json_type_of(json_object_get(inner, "x")) == JSON_NULL);
        CHECK(json_object_get(v, "ausente") == NULL);
        CHECK(json_object_get(v, "Z") == NULL);
        CHECK_STR_EQ(json_string(json_object_get(v, "m"), NULL), "s");
        CHECK(json_number(json_object_get(v, "z")) == 1.0);
        CHECK_INT_EQ(json_array_len(v), 0);  /* tipo errado */
        CHECK(json_array_get(v, 0) == NULL); /* tipo errado */
        json_free(v);
    }

    /* Profundidade exatamente no limite (32). */
    char deep[80];
    memset(deep, '[', 32);
    memset(deep + 32, ']', 32);
    v = json_parse(deep, 64, NULL, NULL);
    CHECK(v != NULL);
    json_free(v);

    json_free(NULL); /* ignorado */
}
