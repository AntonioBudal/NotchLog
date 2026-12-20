/*
 * measure_escala.c — tipo `escala`: parâmetros `min` e `max` (inteiros de 0 a 100, padrão 1 e
 * 5); valor inteiro entre eles. Dia e período valem a média de todos os registros, nunca a média
 * das médias.
 */
#include "measures.h"

#define SCALE_LIMIT 100

/* Lê params[key]; ausente → def. false se presente e inválido. */
static bool bound(const json_value *params, const char *key, long def, long *out) {
    const json_value *v = json_object_get(params, key);
    *out = def;
    return v == NULL || measure_integer(v, 0, SCALE_LIMIT, out);
}

static measure_result validate_params(const json_value *in, json_value **out, measure_error *e) {
    *out = NULL;
    if (in == NULL || json_type_of(in) != JSON_OBJECT) return measure_fail(e, "%s", "");
    long min, max;
    if (!bound(in, "min", 1, &min)) return measure_fail(e, "min");
    if (!bound(in, "max", 5, &max) || min >= max) return measure_fail(e, "max");
    json_value *o = json_new_object();
    json_object_put(&o, "min", json_new_number((double)min));
    json_object_put(&o, "max", json_new_number((double)max));
    return measure_give(out, o);
}

static measure_result validate_value(const json_value *params, const json_value *in,
                                     json_value **out, measure_error *e) {
    *out = NULL;
    long min, max, x;
    if (!bound(params, "min", 1, &min) || !bound(params, "max", 5, &max) ||
        !measure_integer(in, min, max, &x))
        return measure_fail(e, "%s", "");
    return measure_give(out, json_new_number((double)x));
}

static bool params_locked_change(const json_value *atual, const json_value *novo,
                                 measure_error *e) {
    static const char *const keys[] = {"min", "max"};
    for (int i = 0; i < 2; i++) {
        long a, b;
        if (!bound(atual, keys[i], 0, &a) || !bound(novo, keys[i], 0, &b) || a != b) {
            measure_fail(e, "%s", keys[i]);
            return false;
        }
    }
    return true;
}

static measure_result aggregate_day(const json_value *params, const measure_entry *es, size_t n,
                                    json_value **out) {
    (void)params;
    *out = NULL;
    if (n == 0) return measure_give(out, json_new_null());
    double s;
    measure_result r = measure_sum_entries(es, n, &s);
    return r == MEASURE_OK ? measure_give(out, json_new_number(measure_round(s / (double)n))) : r;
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

const measure_type measure_escala = {
    "escala", validate_params, validate_value, params_locked_change, aggregate_day,
    aggregate_bucket,
};
