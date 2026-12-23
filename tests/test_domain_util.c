/*
 * test_domain_util.c — auxiliares comuns aos domínios (domain_util): JSON, IDs, datas e texto com
 * quebras de linha.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "domain_util.h"
#include "habits_fixture.h"
#include "harness.h"

static bool id_ok(const char *json) {
    json_value *v = hf_parse(json);
    char id[STORAGE_ID_LEN + 1] = "";
    bool ok = du_get_id(v, id);
    json_free(v);
    return ok;
}

/* Aplica du_multiline(1..max) ao texto; resultado (free) ou NULL se recusado. */
static char *multi(const char *s, size_t len, size_t max) {
    json_value *in = json_new_string(s, len);
    bool nomem = true;
    json_value *out = du_multiline(in, 1, max, &nomem);
    CHECK(!nomem);
    char *r = NULL;
    size_t n;
    const char *p = json_string(out, &n);
    if (p != NULL) {
        r = malloc(n + 1);
        memcpy(r, p, n + 1);
    }
    json_free(in);
    json_free(out);
    return r;
}

#define EXPECT_MULTI(s, max, want)                                                        \
    do {                                                                                  \
        char *m_ = multi(s, sizeof(s) - 1, max);                                          \
        CHECK_STR_EQ(m_, want);                                                           \
        free(m_);                                                                         \
    } while (0)

SUITE(domain_util) {
    /* Chave ausente e null são iguais; as demais passam. */
    json_value *o = hf_parse("{\"a\":null,\"b\":0,\"c\":\"x\"}");
    CHECK(du_opt(o, "a") == NULL);
    CHECK(du_opt(o, "z") == NULL);
    CHECK(du_opt(o, "b") != NULL);
    CHECK(du_is_text(du_opt(o, "c"), "x"));
    CHECK(!du_is_text(du_opt(o, "c"), "xy"));
    CHECK(!du_is_text(du_opt(o, "b"), "0"));
    CHECK(!du_is_text(NULL, "x"));
    json_free(o);

    /* IDs. */
    CHECK(id_ok("\"a1b2c3d4e5f60718\""));
    CHECK(!id_ok("\"A1B2C3D4E5F60718\""));
    CHECK(!id_ok("\"a1b2c3d4e5f6071\""));
    CHECK(!id_ok("\"a1b2c3d4e5f607181\""));
    CHECK(!id_ok("\"a1b2c3d4e5f6071g\""));
    CHECK(!id_ok("1234567890123456"));
    CHECK(!id_ok("null"));
    char id[STORAGE_ID_LEN + 1];
    CHECK(!du_get_id(NULL, id));
    o = hf_parse("\"a1b2c3d4e5f60718\"");
    CHECK(du_get_id(o, id));
    CHECK_STR_EQ(id, "a1b2c3d4e5f60718");
    json_free(o);
    CHECK(du_id_key("a1b2c3d4e5f60718") == UINT64_C(0xa1b2c3d4e5f60718));
    CHECK(du_id_key("0000000000000001") == 1);
    CHECK(du_id_key("ffffffffffffffff") == UINT64_MAX);

    /* Data e envelope. */
    char *t = hf_text(o = du_date_json(hf_day("2028-02-29")));
    CHECK_STR_EQ(t, "\"2028-02-29\"");
    free(t);
    json_free(o);
    t = hf_text(o = du_wrap("x", du_str("é")));
    CHECK_STR_EQ(t, "{\"v\":1,\"x\":\"é\"}");
    free(t);
    json_free(o);
    CHECK(du_wrap("x", NULL) == NULL);
    CHECK(du_real_clock(NULL) > INT64_C(1600000000000));

    /* Texto com quebras de linha. */
    EXPECT_MULTI("a", 10, "a");
    EXPECT_MULTI("  a b \n", 10, "a b");
    EXPECT_MULTI("\t\r\n a\n\tb\r\nc \t", 10, "a\n\tb\r\nc");
    EXPECT_MULTI("", 10, NULL);
    EXPECT_MULTI("   ", 10, NULL);
    EXPECT_MULTI(" \n\t\r ", 10, NULL);
    EXPECT_MULTI("a\x01", 10, NULL);
    EXPECT_MULTI("a\x7f", 10, NULL);
    EXPECT_MULTI("a\0b", 10, NULL);
    EXPECT_MULTI("a\x0b" "b", 10, NULL);
    /* Limite em pontos de código, depois de aparar. */
    EXPECT_MULTI("çãé", 3, "çãé");
    EXPECT_MULTI(" çãé\n", 3, "çãé");
    EXPECT_MULTI("çãéx", 3, NULL);
    EXPECT_MULTI("😀😀", 2, "😀😀");
    EXPECT_MULTI("😀😀", 1, NULL);
    bool nomem = true;
    o = json_new_number(3);
    CHECK(du_multiline(o, 1, 10, &nomem) == NULL && !nomem);
    json_free(o);
    CHECK(du_multiline(NULL, 1, 10, &nomem) == NULL && !nomem);
}
