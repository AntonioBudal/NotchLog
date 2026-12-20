/*
 * measure_feito.c — tipo `feito`: sem parâmetros; o valor é sempre true. O dia vale true e o
 * período conta registros ou, com contar_dias, dias distintos.
 */
#include "measures.h"

static measure_result validate_params(const json_value *in, json_value **out, measure_error *e) {
    *out = NULL;
    if (in == NULL || json_type_of(in) != JSON_OBJECT) return measure_fail(e, "%s", "");
    return measure_give(out, json_new_object());
}

static measure_result validate_value(const json_value *params, const json_value *in,
                                     json_value **out, measure_error *e) {
    (void)params;
    *out = NULL;
    if (in == NULL || json_type_of(in) != JSON_BOOL || !json_bool(in))
        return measure_fail(e, "%s", "");
    return measure_give(out, json_new_bool(true));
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
    (void)es;
    return measure_give(out, json_new_bool(n > 0));
}

static measure_result aggregate_bucket(const json_value *params, const measure_query *q,
                                       const measure_entry *es, size_t n, json_value **out,
                                       size_t *usados) {
    (void)params;
    *out = NULL;
    *usados = 0;
    measure_result r = measure_no_query(q);
    if (r != MEASURE_OK) return r;
    size_t total = n;
    if (q != NULL && q->contar_dias) {
        total = 0;
        for (size_t i = 0; i < n; i++)
            if (i == 0 || es[i].data != es[i - 1].data) total++;
    }
    *usados = n;
    return measure_give(out, json_new_number((double)total));
}

const measure_type measure_feito = {
    "feito", validate_params, validate_value, params_locked_change, aggregate_day,
    aggregate_bucket,
};
