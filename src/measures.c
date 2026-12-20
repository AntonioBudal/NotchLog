/*
 * measures.c — tabela central dos tipos de medida e utilitários comuns. Contratos em
 * measures.h; aritmética em specs/004-habits-measures/research.md (R4).
 */
#include "measures.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const measure_type *const types[] = {
    &measure_feito, &measure_quantidade, &measure_duracao, &measure_escala, &measure_estruturado,
};

size_t measure_count(void) { return sizeof types / sizeof types[0]; }

const measure_type *measure_at(size_t i) { return i < measure_count() ? types[i] : NULL; }

const measure_type *measure_find(const char *nome, size_t len) {
    if (nome == NULL) return NULL;
    for (size_t i = 0; i < measure_count(); i++)
        if (strlen(types[i]->nome) == len && memcmp(types[i]->nome, nome, len) == 0)
            return types[i];
    return NULL;
}

measure_result measure_fail(measure_error *e, const char *fmt, ...) {
    if (e != NULL) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(e->campo, sizeof e->campo, fmt, ap);
        va_end(ap);
    }
    return MEASURE_INVALID;
}

measure_result measure_no_query(const measure_query *q) {
    if (q == NULL) return MEASURE_OK;
    return q->field != NULL || q->item != NULL || q->op != MEASURE_OP_DEFAULT
               ? MEASURE_INVALID_QUERY
               : MEASURE_OK;
}

/* Inteiro mais próximo de x·10⁶, sem libm (x ≥ 0 e x·10⁶ cabe em long long). */
static long long micro(double x) { return (long long)(x * 1e6 + 0.5); }

double measure_round(double x) { return x < 9e12 ? (double)micro(x) / 1e6 : x; }

static int cmp_double(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

bool measure_sum(double *xs, size_t n, double *out) {
    if (n > 1) qsort(xs, n, sizeof *xs, cmp_double);
    double s = 0;
    for (size_t i = 0; i < n; i++) s += xs[i];
    *out = measure_round(s);
    return s - s == 0; /* falso para infinito e NaN */
}

bool measure_decimal(const json_value *v, double min, double max, double *out) {
    if (v == NULL || json_type_of(v) != JSON_NUMBER) return false;
    double x = json_number(v);
    if (!(x >= min && x <= max)) return false;
    /* Até 6 casas = igual a k/10⁶ para algum inteiro k. */
    double r = (double)micro(x) / 1e6;
    if (r != x) return false;
    *out = r; /* −0 vira 0 */
    return true;
}

bool measure_integer(const json_value *v, long min, long max, long *out) {
    if (v == NULL || json_type_of(v) != JSON_NUMBER) return false;
    double x = json_number(v);
    if (!(x >= (double)min && x <= (double)max) || x != (double)(long)x) return false;
    *out = (long)x;
    return true;
}

json_value *measure_text(const json_value *in, size_t min, size_t max, bool *nomem) {
    *nomem = false;
    size_t len;
    const char *s = json_string(in, &len);
    if (s == NULL) return NULL;
    while (len > 0 && s[0] == ' ') {
        s++;
        len--;
    }
    while (len > 0 && s[len - 1] == ' ') len--;
    size_t chars = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c == 0x7f) return NULL;
        if ((c & 0xc0) != 0x80) chars++; /* conta só o primeiro byte de cada caractere */
    }
    if (chars < min || chars > max) return NULL;
    json_value *v = json_new_string(s, len);
    if (v == NULL) *nomem = true;
    return v;
}

bool measure_same_text(const json_value *a, const json_value *b) {
    if (a == NULL || b == NULL) return a == b;
    size_t la, lb;
    const char *sa = json_string(a, &la), *sb = json_string(b, &lb);
    return sa != NULL && sb != NULL && la == lb && memcmp(sa, sb, la) == 0;
}

measure_result measure_sum_entries(const measure_entry *es, size_t n, double *out) {
    *out = 0;
    if (n == 0) return MEASURE_OK;
    double *xs = malloc(n * sizeof *xs);
    if (xs == NULL) return MEASURE_NOMEM;
    for (size_t i = 0; i < n; i++) xs[i] = json_number(es[i].valor);
    measure_sum(xs, n, out);
    free(xs);
    return MEASURE_OK;
}

measure_result measure_give(json_value **out, json_value *v) {
    *out = v;
    return v != NULL ? MEASURE_OK : MEASURE_NOMEM;
}
