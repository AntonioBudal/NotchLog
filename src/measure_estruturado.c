/*
 * measure_estruturado.c — tipo `estruturado`: o parâmetro `campos` descreve os campos de item e
 * cada registro é uma sessão {"itens":[{"nome","valores":{campo: valor}}]}. O dia vale a lista de
 * sessões; o período conta sessões ou, com `field`, soma ou toma o máximo de um campo numérico.
 */
#include "measures.h"

#include <stdlib.h>
#include <string.h>

#define FIELDS_MAX 16
#define FIELD_NAME_MAX 50
#define ITEMS_MAX 100
#define ITEM_NAME_MAX 100
#define TEXT_MAX 200

/* Valor da chave, tratando null como ausente. */
static const json_value *get_opt(const json_value *o, const char *key) {
    const json_value *v = json_object_get(o, key);
    return v != NULL && json_type_of(v) == JSON_NULL ? NULL : v;
}

static bool is_text(const json_value *v, const char *s) {
    size_t n;
    const char *p = json_string(v, &n);
    return p != NULL && n == strlen(s) && memcmp(p, s, n) == 0;
}

/* Campo com o nome dado nos parâmetros normalizados, ou NULL. */
static const json_value *find_field(const json_value *params, const json_value *nome) {
    const json_value *campos = json_object_get(params, "campos");
    for (size_t i = 0; i < json_array_len(campos); i++) {
        const json_value *c = json_array_get(campos, i);
        if (measure_same_text(json_object_get(c, "nome"), nome)) return c;
    }
    return NULL;
}

static const json_value *find_field_str(const json_value *params, const char *nome) {
    const json_value *campos = json_object_get(params, "campos");
    for (size_t i = 0; i < json_array_len(campos); i++) {
        const json_value *c = json_array_get(campos, i);
        if (is_text(json_object_get(c, "nome"), nome)) return c;
    }
    return NULL;
}

/* Valida o campo i e o acrescenta a campos (que também serve para achar nomes repetidos). */
static measure_result add_field(const json_value *in, size_t i, json_value *params,
                                json_value *campos, measure_error *e) {
    if (json_type_of(in) != JSON_OBJECT) return measure_fail(e, "campos[%zu]", i);
    bool nomem;
    json_value *nome = measure_text(json_object_get(in, "nome"), 1, FIELD_NAME_MAX, &nomem);
    if (nome == NULL) return nomem ? MEASURE_NOMEM : measure_fail(e, "campos[%zu].nome", i);
    if (find_field(params, nome) != NULL) {
        json_free(nome);
        return measure_fail(e, "campos[%zu].nome", i);
    }
    const json_value *tipo = json_object_get(in, "tipo");
    bool numero = is_text(tipo, "numero");
    if (!numero && !is_text(tipo, "texto")) {
        json_free(nome);
        return measure_fail(e, "campos[%zu].tipo", i);
    }
    const json_value *unidade = get_opt(in, "unidade");
    json_value *u = NULL;
    if (unidade != NULL) {
        nomem = false;
        if (numero) u = measure_text(unidade, 1, MEASURE_UNIT_MAX, &nomem);
        if (u == NULL) {
            json_free(nome);
            return nomem ? MEASURE_NOMEM : measure_fail(e, "campos[%zu].unidade", i);
        }
    }
    const json_value *oculto = json_object_get(in, "oculto");
    if (oculto != NULL && json_type_of(oculto) != JSON_BOOL) {
        json_free(nome);
        json_free(u);
        return measure_fail(e, "campos[%zu].oculto", i);
    }

    json_value *c = json_new_object();
    json_object_put(&c, "nome", nome);
    json_object_put(&c, "tipo", numero ? json_new_string("numero", 6) : json_new_string("texto", 5));
    if (u != NULL) json_object_put(&c, "unidade", u);
    json_object_put(&c, "oculto", json_new_bool(oculto != NULL && json_bool(oculto)));
    if (c == NULL) return MEASURE_NOMEM;
    if (json_array_append(campos, c) != 0) {
        json_free(c);
        return MEASURE_NOMEM;
    }
    return MEASURE_OK;
}

static measure_result validate_params(const json_value *in, json_value **out, measure_error *e) {
    *out = NULL;
    if (in == NULL || json_type_of(in) != JSON_OBJECT) return measure_fail(e, "%s", "");
    const json_value *campos = json_object_get(in, "campos");
    size_t n = json_array_len(campos); /* 0 também quando não é array */
    if (n < 1 || n > FIELDS_MAX) return measure_fail(e, "campos");

    json_value *o = json_new_object();
    json_object_put(&o, "campos", json_new_array());
    if (o == NULL) return MEASURE_NOMEM;
    json_value *dst = json_object_get(o, "campos");
    for (size_t i = 0; i < n; i++) {
        measure_result r = add_field(json_array_get(campos, i), i, o, dst, e);
        if (r != MEASURE_OK) {
            json_free(o);
            return r;
        }
    }
    return measure_give(out, o);
}

/* Valida um item e devolve a cópia normalizada em *out. */
static measure_result make_item(const json_value *params, const json_value *in, size_t i,
                                json_value **out, measure_error *e) {
    *out = NULL;
    if (json_type_of(in) != JSON_OBJECT) return measure_fail(e, "itens[%zu]", i);
    bool nomem;
    json_value *nome = measure_text(json_object_get(in, "nome"), 1, ITEM_NAME_MAX, &nomem);
    if (nome == NULL) return nomem ? MEASURE_NOMEM : measure_fail(e, "itens[%zu].nome", i);
    json_value *o = json_new_object();
    json_object_put(&o, "nome", nome);
    json_value *vals = json_new_object();

    const json_value *src = get_opt(in, "valores");
    if (src != NULL && json_type_of(src) != JSON_OBJECT) goto bad;
    for (size_t k = 0; k < json_object_len(src); k++) {
        size_t klen;
        const char *key = json_object_key_at(src, k, &klen);
        const json_value *v = json_object_value_at(src, k);
        /* Nomes de campo não têm NUL: uma chave com NUL interno não casa com nenhum. */
        const json_value *campo = strlen(key) == klen ? find_field_str(params, key) : NULL;
        if (campo == NULL) goto bad;
        json_value *nv;
        if (is_text(json_object_get(campo, "tipo"), "numero")) {
            double x;
            if (!measure_decimal(v, 0, MEASURE_NUMBER_MAX, &x)) goto bad;
            nv = json_new_number(x);
        } else {
            nv = measure_text(v, 0, TEXT_MAX, &nomem);
            if (nv == NULL && !nomem) goto bad;
        }
        json_object_put(&vals, key, nv);
    }
    json_object_put(&o, "valores", vals);
    return measure_give(out, o);

bad:
    json_free(o);
    json_free(vals);
    return measure_fail(e, "itens[%zu].valores", i);
}

static measure_result validate_value(const json_value *params, const json_value *in,
                                     json_value **out, measure_error *e) {
    *out = NULL;
    if (in == NULL || json_type_of(in) != JSON_OBJECT) return measure_fail(e, "%s", "");
    const json_value *itens = json_object_get(in, "itens");
    size_t n = json_array_len(itens);
    if (n < 1 || n > ITEMS_MAX) return measure_fail(e, "itens");
    json_value *arr = json_new_array();
    for (size_t i = 0; i < n; i++) {
        json_value *item;
        measure_result r = make_item(params, json_array_get(itens, i), i, &item, e);
        if (r != MEASURE_OK) {
            json_free(arr);
            return r;
        }
        json_array_put(&arr, item);
    }
    json_value *o = json_new_object();
    json_object_put(&o, "itens", arr);
    return measure_give(out, o);
}

/* Todo campo atual precisa continuar existindo, com o mesmo tipo e a mesma unidade. */
static bool params_locked_change(const json_value *atual, const json_value *novo,
                                 measure_error *e) {
    const json_value *campos = json_object_get(atual, "campos");
    for (size_t i = 0; i < json_array_len(campos); i++) {
        const json_value *a = json_array_get(campos, i);
        const json_value *b = find_field(novo, json_object_get(a, "nome"));
        if (b == NULL || !measure_same_text(json_object_get(a, "tipo"), json_object_get(b, "tipo")) ||
            !measure_same_text(json_object_get(a, "unidade"), json_object_get(b, "unidade"))) {
            measure_fail(e, "campos");
            return false;
        }
    }
    return true;
}

static measure_result aggregate_day(const json_value *params, const measure_entry *es, size_t n,
                                    json_value **out) {
    (void)params;
    json_value *arr = json_new_array();
    for (size_t i = 0; i < n; i++) json_array_put(&arr, json_clone(es[i].valor));
    return measure_give(out, arr);
}

/* Reduz xs[0..n) (n ≥ 1) por soma ou máximo. Modifica xs. */
static double reduce(double *xs, size_t n, bool max) {
    double r = xs[0];
    if (max) {
        for (size_t i = 1; i < n; i++)
            if (xs[i] > r) r = xs[i];
    } else {
        measure_sum(xs, n, &r);
    }
    return r;
}

static measure_result aggregate_bucket(const json_value *params, const measure_query *q,
                                       const measure_entry *es, size_t n, json_value **out,
                                       size_t *usados) {
    *out = NULL;
    *usados = 0;
    if (q == NULL || q->field == NULL) {
        measure_result r = measure_no_query(q); /* op e item exigem field */
        if (r != MEASURE_OK) return r;
        *usados = n;
        return measure_give(out, json_new_number((double)n));
    }
    const json_value *campo = find_field_str(params, q->field);
    if (campo == NULL || !is_text(json_object_get(campo, "tipo"), "numero"))
        return MEASURE_INVALID_FIELD;

    bool max = q->op == MEASURE_OP_MAX;
    double *sess = malloc((n + 1) * sizeof *sess);
    if (sess == NULL) return MEASURE_NOMEM;
    size_t ns = 0;
    for (size_t i = 0; i < n; i++) {
        double xs[ITEMS_MAX];
        size_t nx = 0;
        const json_value *itens = json_object_get(es[i].valor, "itens");
        for (size_t k = 0; k < json_array_len(itens) && nx < ITEMS_MAX; k++) {
            const json_value *it = json_array_get(itens, k);
            if (q->item != NULL && !is_text(json_object_get(it, "nome"), q->item)) continue;
            const json_value *v = json_object_get(json_object_get(it, "valores"), q->field);
            if (v != NULL) xs[nx++] = json_number(v);
        }
        if (nx > 0) sess[ns++] = reduce(xs, nx, max);
    }
    json_value *res = ns > 0 ? json_new_number(reduce(sess, ns, max))
                             : (max ? json_new_null() : json_new_number(0));
    free(sess);
    *usados = ns;
    return measure_give(out, res);
}

const measure_type measure_estruturado = {
    "estruturado", validate_params, validate_value, params_locked_change, aggregate_day,
    aggregate_bucket,
};
