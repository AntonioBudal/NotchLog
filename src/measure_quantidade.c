/*
 * measure_quantidade.c — tipo `quantidade`: parâmetro `unidade`; valor maior que zero com até 6
 * casas decimais. Dia e período valem a soma.
 */
#include "measures.h"

static measure_result validate_params(const json_value *in, json_value **out, measure_error *e) {
    *out = NULL;
    if (in == NULL || json_type_of(in) != JSON_OBJECT) return measure_fail(e, "%s", "");
    bool nomem;
    json_value *u = measure_text(json_object_get(in, "unidade"), 1, MEASURE_UNIT_MAX, &nomem);
    if (u == NULL) return nomem ? MEASURE_NOMEM : measure_fail(e, "unidade");
    json_value *o = json_new_object();
    json_object_put(&o, "unidade", u);
    return measure_give(out, o);
}

static measure_result validate_value(const json_value *params, const json_value *in,
                                     json_value **out, measure_error *e) {
    (void)params;
    *out = NULL;
    double x;
    if (!measure_decimal(in, 0, MEASURE_NUMBER_MAX, &x) || x <= 0) return measure_fail(e, "%s", "");
    return measure_give(out, json_new_number(x));
}

static bool params_locked_change(const json_value *atual, const json_value *novo,
                                 measure_error *e) {
    if (measure_same_text(json_object_get(atual, "unidade"), json_object_get(novo, "unidade")))
        return true;
    measure_fail(e, "unidade");
    return false;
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

const measure_type measure_quantidade = {
    "quantidade", validate_params, validate_value, params_locked_change, aggregate_day,
    aggregate_bucket,
};
