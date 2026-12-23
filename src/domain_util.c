/*
 * domain_util.c — auxiliares comuns aos domínios. Contratos em domain_util.h.
 */
#include "domain_util.h"

#include <string.h>
#include <time.h>

json_value *du_str(const char *s) { return json_new_string(s, strlen(s)); }

const json_value *du_opt(const json_value *o, const char *key) {
    const json_value *v = json_object_get(o, key);
    return v != NULL && json_type_of(v) == JSON_NULL ? NULL : v;
}

bool du_is_text(const json_value *v, const char *s) {
    size_t n;
    const char *p = json_string(v, &n);
    return p != NULL && n == strlen(s) && memcmp(p, s, n) == 0;
}

bool du_get_id(const json_value *v, char out[STORAGE_ID_LEN + 1]) {
    size_t n;
    const char *s = json_string(v, &n);
    if (s == NULL || n != STORAGE_ID_LEN || !storage_valid_id(s)) return false;
    memcpy(out, s, STORAGE_ID_LEN + 1);
    return true;
}

uint64_t du_id_key(const char *id) {
    uint64_t k = 0;
    for (int i = 0; i < STORAGE_ID_LEN; i++) {
        char c = id[i];
        k = k << 4 | (uint64_t)(c <= '9' ? c - '0' : c - 'a' + 10);
    }
    return k;
}

json_value *du_date_json(cal_day d) {
    char buf[CAL_DATE_LEN + 1];
    cal_format(d, buf);
    return json_new_string(buf, CAL_DATE_LEN);
}

json_value *du_wrap(const char *key, json_value *val) {
    json_value *o = json_new_object();
    json_object_put(&o, "v", json_new_number(1));
    json_object_put(&o, key, val);
    return o;
}

static bool is_blank(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

json_value *du_multiline(const json_value *in, size_t min, size_t max, bool *nomem) {
    *nomem = false;
    size_t len;
    const char *s = json_string(in, &len);
    if (s == NULL) return NULL;
    while (len > 0 && is_blank(s[0])) {
        s++;
        len--;
    }
    while (len > 0 && is_blank(s[len - 1])) len--;
    size_t chars = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if ((c < 0x20 && !is_blank(s[i])) || c == 0x7f) return NULL;
        if ((c & 0xc0) != 0x80) chars++; /* conta só o primeiro byte de cada caractere */
    }
    if (chars < min || chars > max) return NULL;
    json_value *v = json_new_string(s, len);
    if (v == NULL) *nomem = true;
    return v;
}

int64_t du_real_clock(void *ctx) {
    (void)ctx;
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
