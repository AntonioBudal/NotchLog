/*
 * measure_duracao.c — tipo `duracao`: sem parâmetros; valor em minutos inteiros de 1 a 1440.
 * Dia e período valem a soma, em minutos.
 */
#include "measures.h"

#define MINUTES_MAX 1440

static measure_result validate_params(const json_value *in, json_value **out, measure_error *e) {
    *out = NULL;
    if (in == NULL || json_type_of(in) != JSON_OBJECT) return measure_fail(e, "%s", "");
    return measure_give(out, json_new_object());
}

static measure_result validate_value(const json_value *params, const json_value *in,
                                     json_value **out, measure_error *e) {
    (void)params;
    *out = NULL;
    long x;
    if (!measure_integer(in, 1, MINUTES_MAX, &x)) return measure_fail(e, "%s", "");
    return measure_give(out, json_new_number((double)x));
}

static bool params_locked_change(const json_value *atual, const json_value *novo,
                                 measure_error *e) {
    (void)atual;
    (void)novo;
    (void)e;
    return true; /* não há parâmetros */
}

static measure_result aggregate_day(const json_value *params, const measure_entry *es, size_t n,
                                    json_value **out) {
    (void)params;
    *out = NULL;
    double s;
    measure_result r = measure_sum_entries(es, n, &s);
    return r == MEASURE_OK ? measure_give(out, json_new_number(s)) : r;
}

static measure_result aggregate_bucket(const json_value *params, const measure_query *q,
                                       const measure_entry *es, size_t n, json_value **out,
                                       size_t *usados) {
    *out = NULL;
    *usados = 0;
    measure_result r = measure_no_query(q);
    if (r != MEASURE_OK) return r;
    *usados = n;
    return aggregate_day(params, es, n, out);
}

const measure_type measure_duracao = {
    "duracao", validate_params, validate_value, params_locked_change, aggregate_day,
    aggregate_bucket,
};
