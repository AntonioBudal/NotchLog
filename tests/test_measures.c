/*
 * test_measures.c — os 5 tipos de medida (measures.h): parâmetros, valores e travamento
 * (measures_validate); agregação por dia e por período com casos calculados à mão
 * (measures_aggregate, SC-005).
 *
 * Os casos são escritos como texto JSON e o resultado é comparado já serializado.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "harness.h"
#include "measures.h"

static json_value *J(const char *s) {
    json_value *v = json_parse(s, strlen(s), NULL, NULL);
    if (v == NULL) fprintf(stderr, "JSON de teste inválido: %.120s\n", s);
    CHECK(v != NULL);
    return v;
}

static const measure_type *T(const char *nome) {
    const measure_type *t = measure_find(nome, strlen(nome));
    CHECK(t != NULL);
    return t;
}

/* Compara e libera: r OK → json serializado; senão "erro:<campo>" ou o nome do resultado. */
static void check_result(const char *ctx, measure_result r, json_value *out,
                         const measure_error *e, const char *want) {
    char buf[160];
    char *text = NULL;
    const char *got;
    if (r == MEASURE_OK) {
        text = json_serialize(out, NULL);
        got = text;
    } else {
        CHECK(out == NULL);
        snprintf(buf, sizeof buf, "%s%s",
                 r == MEASURE_INVALID         ? "erro:"
                 : r == MEASURE_INVALID_FIELD ? "invalid_field"
                 : r == MEASURE_INVALID_QUERY ? "invalid_query"
                                              : "nomem",
                 r == MEASURE_INVALID && e ? e->campo : "");
        got = buf;
    }
    if (got == NULL || strcmp(got, want) != 0) fprintf(stderr, "caso: %s\n", ctx);
    CHECK_STR_EQ(got, want);
    free(text);
    json_free(out);
}

static void params(const char *tipo, const char *in, const char *want) {
    json_value *v = J(in), *out = NULL;
    measure_error e = {""};
    measure_result r = T(tipo)->validate_params(v, &out, &e);
    json_free(v); /* o resultado não pode depender da entrada */
    check_result(in, r, out, &e, want);
}

static void value(const char *tipo, const char *par, const char *in, const char *want) {
    json_value *p = J(par), *np = NULL, *v = J(in), *out = NULL;
    measure_error e = {""};
    CHECK_INT_EQ(T(tipo)->validate_params(p, &np, &e), MEASURE_OK);
    measure_result r = T(tipo)->validate_value(np, v, &out, &e);
    json_free(v);
    json_free(p);
    json_free(np);
    check_result(in, r, out, &e, want);
}

static void locked(const char *tipo, const char *a, const char *b, const char *campo) {
    json_value *ia = J(a), *ib = J(b), *pa = NULL, *pb = NULL;
    measure_error e = {""};
    CHECK_INT_EQ(T(tipo)->validate_params(ia, &pa, &e), MEASURE_OK);
    CHECK_INT_EQ(T(tipo)->validate_params(ib, &pb, &e), MEASURE_OK);
    e.campo[0] = '\0';
    bool ok = T(tipo)->params_locked_change(pa, pb, &e);
    CHECK_INT_EQ(ok, campo == NULL);
    CHECK_STR_EQ(e.campo, campo ? campo : "");
    json_free(ia);
    json_free(ib);
    json_free(pa);
    json_free(pb);
}

/* n repetições de unit. Estático: válido até a próxima chamada. */
static const char *rep(const char *unit, size_t n) {
    static char buf[4096];
    size_t ul = strlen(unit);
    buf[0] = '\0';
    for (size_t i = 0; i < n && (i + 1) * ul < sizeof buf; i++) memcpy(buf + i * ul, unit, ul + 1);
    return buf;
}

#define TREINO                                                                              \
    "{\"campos\":[{\"nome\":\"carga\",\"tipo\":\"numero\",\"unidade\":\"kg\"},"             \
    "{\"nome\":\"reps\",\"tipo\":\"numero\"},{\"nome\":\"obs\",\"tipo\":\"texto\","         \
    "\"oculto\":true}]}"

SUITE(measures_validate) {
    char buf[8192], want[8192];

    /* Tabela: exatamente 5 tipos, nomes exatos. */
    static const char *const nomes[] = {"feito", "quantidade", "duracao", "escala", "estruturado"};
    CHECK_INT_EQ(measure_count(), 5);
    for (size_t i = 0; i < 5; i++) {
        CHECK_STR_EQ(measure_at(i)->nome, nomes[i]);
        CHECK(measure_find(nomes[i], strlen(nomes[i])) == measure_at(i));
    }
    CHECK(measure_at(5) == NULL);
    CHECK(measure_find("feit", 4) == NULL);
    CHECK(measure_find("feitos", 6) == NULL);
    CHECK(measure_find("Feito", 5) == NULL);
    CHECK(measure_find("", 0) == NULL);
    CHECK(measure_find(NULL, 0) == NULL);

    /* feito */
    params("feito", "{}", "{}");
    params("feito", "{\"x\":1}", "{}");
    params("feito", "[]", "erro:");
    params("feito", "null", "erro:");
    value("feito", "{}", "true", "true");
    value("feito", "{}", "false", "erro:");
    value("feito", "{}", "1", "erro:");
    value("feito", "{}", "null", "erro:");
    value("feito", "{}", "\"true\"", "erro:");
    locked("feito", "{}", "{\"y\":2}", NULL);

    /* quantidade */
    params("quantidade", "{\"unidade\":\"  páginas \",\"extra\":1}", "{\"unidade\":\"páginas\"}");
    params("quantidade", "{}", "erro:unidade");
    params("quantidade", "{\"unidade\":\"\"}", "erro:unidade");
    params("quantidade", "{\"unidade\":\"   \"}", "erro:unidade");
    params("quantidade", "{\"unidade\":5}", "erro:unidade");
    params("quantidade", "{\"unidade\":null}", "erro:unidade");
    params("quantidade", "{\"unidade\":\"a\\nb\"}", "erro:unidade");
    params("quantidade", "{\"unidade\":\"a\\u0000b\"}", "erro:unidade");
    params("quantidade", "{\"unidade\":\"a\\u007fb\"}", "erro:unidade");
    snprintf(buf, sizeof buf, "{\"unidade\":\"%s\"}", rep("ç", 32));
    params("quantidade", buf, buf);
    snprintf(buf, sizeof buf, "{\"unidade\":\"%s\"}", rep("ç", 33));
    params("quantidade", buf, "erro:unidade");
    params("quantidade", "7", "erro:");
#define UN "{\"unidade\":\"un\"}"
    value("quantidade", UN, "3.5", "3.5");
    value("quantidade", UN, "0.000001", "1e-06");
    value("quantidade", UN, "0.0000001", "erro:");
    value("quantidade", UN, "1.0000001", "erro:");
    value("quantidade", UN, "123456789.123456", "123456789.123456");
    value("quantidade", UN, "1000000000", "1000000000");
    value("quantidade", UN, "1000000000.000001", "erro:");
    value("quantidade", UN, "1000000001", "erro:");
    value("quantidade", UN, "1e9", "1000000000");
    value("quantidade", UN, "0", "erro:");
    value("quantidade", UN, "-0", "erro:");
    value("quantidade", UN, "-1", "erro:");
    value("quantidade", UN, "1e300", "erro:");
    value("quantidade", UN, "\"3\"", "erro:");
    value("quantidade", UN, "true", "erro:");
    locked("quantidade", UN, "{\"unidade\":\" un \"}", NULL);
    locked("quantidade", UN, "{\"unidade\":\"Un\"}", "unidade");

    /* duracao */
    params("duracao", "{\"unidade\":\"h\"}", "{}");
    params("duracao", "\"x\"", "erro:");
    value("duracao", "{}", "1", "1");
    value("duracao", "{}", "1440", "1440");
    value("duracao", "{}", "0", "erro:");
    value("duracao", "{}", "1441", "erro:");
    value("duracao", "{}", "1.5", "erro:");
    value("duracao", "{}", "-5", "erro:");
    value("duracao", "{}", "1e300", "erro:");
    value("duracao", "{}", "\"20\"", "erro:");
    locked("duracao", "{}", "{}", NULL);

    /* escala */
    params("escala", "{}", "{\"min\":1,\"max\":5}");
    params("escala", "{\"min\":0,\"max\":100}", "{\"min\":0,\"max\":100}");
    params("escala", "{\"min\":-0,\"max\":1}", "{\"min\":0,\"max\":1}");
    params("escala", "{\"max\":10}", "{\"min\":1,\"max\":10}");
    params("escala", "{\"min\":-1,\"max\":5}", "erro:min");
    params("escala", "{\"min\":1.5,\"max\":5}", "erro:min");
    params("escala", "{\"min\":\"1\"}", "erro:min");
    params("escala", "{\"min\":1,\"max\":101}", "erro:max");
    params("escala", "{\"min\":5,\"max\":5}", "erro:max");
    params("escala", "{\"min\":6,\"max\":5}", "erro:max");
    params("escala", "{\"min\":7}", "erro:max");
    value("escala", "{}", "1", "1");
    value("escala", "{}", "5", "5");
    value("escala", "{}", "0", "erro:");
    value("escala", "{}", "6", "erro:");
    value("escala", "{}", "2.5", "erro:");
    value("escala", "{}", "null", "erro:");
    value("escala", "{\"min\":0,\"max\":100}", "0", "0");
    value("escala", "{\"min\":0,\"max\":100}", "100", "100");
    locked("escala", "{}", "{\"min\":1,\"max\":5}", NULL);
    locked("escala", "{}", "{\"min\":0,\"max\":5}", "min");
    locked("escala", "{}", "{\"min\":1,\"max\":10}", "max");

    /* estruturado: parâmetros */
    params("estruturado", TREINO,
           "{\"campos\":[{\"nome\":\"carga\",\"tipo\":\"numero\",\"unidade\":\"kg\","
           "\"oculto\":false},{\"nome\":\"reps\",\"tipo\":\"numero\",\"oculto\":false},"
           "{\"nome\":\"obs\",\"tipo\":\"texto\",\"oculto\":true}]}");
    params("estruturado",
           "{\"campos\":[{\"nome\":\" a \",\"tipo\":\"numero\",\"unidade\":null,\"z\":1}]}",
           "{\"campos\":[{\"nome\":\"a\",\"tipo\":\"numero\",\"oculto\":false}]}");
    params("estruturado", "{}", "erro:campos");
    params("estruturado", "{\"campos\":{}}", "erro:campos");
    params("estruturado", "{\"campos\":[]}", "erro:campos");
    params("estruturado", "{\"campos\":[1]}", "erro:campos[0]");
    params("estruturado", "{\"campos\":[{\"tipo\":\"numero\"}]}", "erro:campos[0].nome");
    params("estruturado", "{\"campos\":[{\"nome\":\"a\",\"tipo\":\"data\"}]}", "erro:campos[0].tipo");
    params("estruturado", "{\"campos\":[{\"nome\":\"a\"}]}", "erro:campos[0].tipo");
    params("estruturado",
           "{\"campos\":[{\"nome\":\"a\",\"tipo\":\"numero\"},{\"nome\":\"a \",\"tipo\":\"texto\"}]}",
           "erro:campos[1].nome");
    params("estruturado", "{\"campos\":[{\"nome\":\"a\",\"tipo\":\"texto\",\"unidade\":\"kg\"}]}",
           "erro:campos[0].unidade");
    params("estruturado", "{\"campos\":[{\"nome\":\"a\",\"tipo\":\"numero\",\"unidade\":\"\"}]}",
           "erro:campos[0].unidade");
    params("estruturado", "{\"campos\":[{\"nome\":\"a\",\"tipo\":\"numero\",\"oculto\":1}]}",
           "erro:campos[0].oculto");
    for (int n = 16; n <= 17; n++) { /* 16 campos sim, 17 não */
        size_t o = (size_t)snprintf(buf, sizeof buf, "{\"campos\":[");
        size_t w = (size_t)snprintf(want, sizeof want, "{\"campos\":[");
        for (int i = 0; i < n; i++) {
            o += (size_t)snprintf(buf + o, sizeof buf - o, "%s{\"nome\":\"c%d\",\"tipo\":\"texto\"}",
                                  i ? "," : "", i);
            w += (size_t)snprintf(want + w, sizeof want - w,
                                  "%s{\"nome\":\"c%d\",\"tipo\":\"texto\",\"oculto\":false}",
                                  i ? "," : "", i);
        }
        snprintf(buf + o, sizeof buf - o, "]}");
        snprintf(want + w, sizeof want - w, "]}");
        params("estruturado", buf, n == 16 ? want : "erro:campos");
    }
    snprintf(buf, sizeof buf, "{\"campos\":[{\"nome\":\"%s\",\"tipo\":\"texto\",\"oculto\":false}]}",
             rep("é", 50));
    params("estruturado", buf, buf);
    snprintf(buf, sizeof buf, "{\"campos\":[{\"nome\":\"%s\",\"tipo\":\"texto\",\"oculto\":false}]}",
             rep("é", 51));
    params("estruturado", buf, "erro:campos[0].nome");

    /* estruturado: valores */
    value("estruturado", TREINO,
          "{\"itens\":[{\"nome\":\" Supino \",\"valores\":{\"carga\":40.5,\"reps\":10,"
          "\"obs\":\" ok \"},\"x\":1},{\"nome\":\"Supino\",\"valores\":{\"carga\":0}}],\"y\":2}",
          "{\"itens\":[{\"nome\":\"Supino\",\"valores\":{\"carga\":40.5,\"reps\":10,\"obs\":\"ok\"}},"
          "{\"nome\":\"Supino\",\"valores\":{\"carga\":0}}]}");
    value("estruturado", TREINO, "{\"itens\":[{\"nome\":\"A\",\"valores\":{}}]}",
          "{\"itens\":[{\"nome\":\"A\",\"valores\":{}}]}");
    value("estruturado", TREINO, "{\"itens\":[{\"nome\":\"A\"}]}",
          "{\"itens\":[{\"nome\":\"A\",\"valores\":{}}]}");
    value("estruturado", TREINO, "{\"itens\":[{\"nome\":\"A\",\"valores\":{\"obs\":\"\"}}]}",
          "{\"itens\":[{\"nome\":\"A\",\"valores\":{\"obs\":\"\"}}]}");
    value("estruturado", TREINO, "{\"itens\":[{\"nome\":\"A\",\"valores\":{\"carga\":0.000001}}]}",
          "{\"itens\":[{\"nome\":\"A\",\"valores\":{\"carga\":1e-06}}]}");
    static const struct {
        const char *in, *want;
    } bad[] = {
        {"true", "erro:"},
        {"{}", "erro:itens"},
        {"{\"itens\":[]}", "erro:itens"},
        {"{\"itens\":{}}", "erro:itens"},
        {"{\"itens\":[5]}", "erro:itens[0]"},
        {"{\"itens\":[{\"valores\":{}}]}", "erro:itens[0].nome"},
        {"{\"itens\":[{\"nome\":\" \",\"valores\":{}}]}", "erro:itens[0].nome"},
        {"{\"itens\":[{\"nome\":\"A\",\"valores\":[]}]}", "erro:itens[0].valores"},
        {"{\"itens\":[{\"nome\":\"A\"},{\"nome\":\"B\",\"valores\":{\"peso\":1}}]}",
         "erro:itens[1].valores"},
        {"{\"itens\":[{\"nome\":\"A\",\"valores\":{\"carga\\u0000\":1}}]}", "erro:itens[0].valores"},
        {"{\"itens\":[{\"nome\":\"A\",\"valores\":{\"carga\":\"40\"}}]}", "erro:itens[0].valores"},
        {"{\"itens\":[{\"nome\":\"A\",\"valores\":{\"carga\":null}}]}", "erro:itens[0].valores"},
        {"{\"itens\":[{\"nome\":\"A\",\"valores\":{\"carga\":-1}}]}", "erro:itens[0].valores"},
        {"{\"itens\":[{\"nome\":\"A\",\"valores\":{\"carga\":0.0000001}}]}", "erro:itens[0].valores"},
        {"{\"itens\":[{\"nome\":\"A\",\"valores\":{\"carga\":1000000001}}]}", "erro:itens[0].valores"},
        {"{\"itens\":[{\"nome\":\"A\",\"valores\":{\"obs\":3}}]}", "erro:itens[0].valores"},
        {"{\"itens\":[{\"nome\":\"A\",\"valores\":{\"obs\":\"a\\tb\"}}]}", "erro:itens[0].valores"},
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        value("estruturado", TREINO, bad[i].in, bad[i].want);
    for (int n = 100; n <= 101; n++) { /* itens por sessão */
        size_t o = (size_t)snprintf(buf, sizeof buf, "{\"itens\":[");
        for (int i = 0; i < n; i++)
            o += (size_t)snprintf(buf + o, sizeof buf - o, "%s{\"nome\":\"i\",\"valores\":{}}",
                                  i ? "," : "");
        snprintf(buf + o, sizeof buf - o, "]}");
        value("estruturado", TREINO, buf, n == 100 ? buf : "erro:itens");
    }
    for (size_t n = 100; n <= 101; n++) { /* nome do item */
        snprintf(buf, sizeof buf, "{\"itens\":[{\"nome\":\"%s\",\"valores\":{}}]}", rep("ã", n));
        value("estruturado", TREINO, buf, n == 100 ? buf : "erro:itens[0].nome");
    }
    for (size_t n = 200; n <= 201; n++) { /* campo de texto */
        snprintf(buf, sizeof buf, "{\"itens\":[{\"nome\":\"A\",\"valores\":{\"obs\":\"%s\"}}]}",
                 rep("ã", n));
        value("estruturado", TREINO, buf, n == 200 ? buf : "erro:itens[0].valores");
    }

    /* estruturado: travamento. */
#define CF(nome, resto) "{\"nome\":\"" nome "\"," resto "}"
#define A_KG CF("a", "\"tipo\":\"numero\",\"unidade\":\"kg\"")
#define B_TX CF("b", "\"tipo\":\"texto\"")
#define AB "{\"campos\":[" A_KG "," B_TX "]}"
    locked("estruturado", AB, AB, NULL);
    locked("estruturado", AB, "{\"campos\":[" B_TX "," A_KG "]}", NULL); /* reordenar */
    locked("estruturado", AB, "{\"campos\":[" A_KG "," B_TX "," CF("c", "\"tipo\":\"numero\"") "]}",
           NULL); /* acrescentar */
    locked("estruturado", AB,
           "{\"campos\":[" CF("a", "\"tipo\":\"numero\",\"unidade\":\"kg\",\"oculto\":true") "," B_TX
           "]}",
           NULL); /* ocultar */
    locked("estruturado", AB, "{\"campos\":[" A_KG "]}", "campos"); /* remover */
    locked("estruturado", AB, "{\"campos\":[" A_KG "," CF("bb", "\"tipo\":\"texto\"") "]}", "campos");
    locked("estruturado", AB, "{\"campos\":[" A_KG "," CF("b", "\"tipo\":\"numero\"") "]}", "campos");
    locked("estruturado", AB,
           "{\"campos\":[" CF("a", "\"tipo\":\"numero\",\"unidade\":\"lb\"") "," B_TX "]}", "campos");
    locked("estruturado", AB, "{\"campos\":[" CF("a", "\"tipo\":\"numero\"") "," B_TX "]}", "campos");
}

/* Converte [[dia, valor], …] em registros validados, agrega e compara. q NULL = agregação do
 * dia. want inclui o número de registros usados: "<json> /<usados>". */
#define MAX_ES 32
static void agg(const char *tipo, const char *par, const char *entries, const measure_query *q,
                const char *want) {
    const measure_type *t = T(tipo);
    json_value *p = J(par), *np = NULL, *in = J(entries);
    measure_entry es[MAX_ES];
    json_value *own[MAX_ES];
    size_t n = json_array_len(in);
    CHECK(n <= MAX_ES);
    CHECK_INT_EQ(t->validate_params(p, &np, NULL), MEASURE_OK);
    for (size_t i = 0; i < n; i++) {
        const json_value *par_i = json_array_get(in, i);
        own[i] = NULL;
        CHECK_INT_EQ(t->validate_value(np, json_array_get(par_i, 1), &own[i], NULL), MEASURE_OK);
        es[i].data = (cal_day)json_number(json_array_get(par_i, 0));
        es[i].valor = own[i];
    }
    json_value *out = NULL;
    size_t used = 999;
    char buf[1024];
    measure_result r = q == NULL ? t->aggregate_day(np, es, n, &out)
                                 : t->aggregate_bucket(np, q, es, n, &out, &used);
    if (r == MEASURE_OK && q != NULL) {
        char *s = json_serialize(out, NULL);
        snprintf(buf, sizeof buf, "%s /%zu", s ? s : "?", used);
        free(s);
        if (strcmp(buf, want) != 0) fprintf(stderr, "caso: %s %s\n", tipo, entries);
        CHECK_STR_EQ(buf, want);
        json_free(out);
    } else {
        check_result(entries, r, out, NULL, want);
    }
    for (size_t i = 0; i < n; i++) json_free(own[i]);
    json_free(in);
    json_free(p);
    json_free(np);
}

static measure_query Q(const char *field, measure_op op, const char *item, bool dias) {
    measure_query q = {field, item, op, dias};
    return q;
}

#define ITEM(nome, vals) "{\"nome\":\"" nome "\",\"valores\":{" vals "}}"
#define SESS(itens) "{\"itens\":[" itens "]}"

SUITE(measures_aggregate) {
    const measure_query none = {0}, dias = Q(NULL, MEASURE_OP_DEFAULT, NULL, true);

    /* Valor do dia (cenário 1 da US5). */
    agg("feito", "{}", "[[1,true],[1,true]]", NULL, "true");
    agg("quantidade", UN, "[[1,2],[1,3.5]]", NULL, "5.5");
    agg("quantidade", UN, "[[1,0.1],[1,0.2]]", NULL, "0.3");
    agg("quantidade", UN, "[[1,0.000001]]", NULL, "1e-06");
    agg("quantidade", UN, "[[1,1000000000],[1,0.000001]]", NULL, "1000000000.000001");
    agg("duracao", "{}", "[[1,20],[1,25]]", NULL, "45");
    agg("duracao", "{}", "[[1,1440],[1,1440]]", NULL, "2880");
    agg("escala", "{}", "[[1,2],[1,5]]", NULL, "3.5");
    agg("escala", "{}", "[[1,4]]", NULL, "4");
    agg("escala", "{}", "[[1,1],[1,2],[1,2]]", NULL, "1.666667");
    agg("escala", "{\"min\":0,\"max\":5}", "[[1,0],[1,0],[1,1]]", NULL, "0.333333");
    agg("estruturado", TREINO,
        "[[1," SESS(ITEM("A", "\"carga\":1")) "],[1," SESS(ITEM("B", "")) "]]", NULL,
        "[" SESS(ITEM("A", "\"carga\":1")) "," SESS(ITEM("B", "")) "]");

    /* Período sem registros. */
    agg("feito", "{}", "[]", &none, "0 /0");
    agg("feito", "{}", "[]", &dias, "0 /0");
    agg("quantidade", UN, "[]", &none, "0 /0");
    agg("duracao", "{}", "[]", &none, "0 /0");
    agg("escala", "{}", "[]", &none, "null /0");
    agg("estruturado", TREINO, "[]", &none, "0 /0");

    /* Período com registros. */
    agg("feito", "{}", "[[1,true],[1,true],[3,true]]", &none, "3 /3");
    agg("feito", "{}", "[[1,true],[1,true],[3,true]]", &dias, "2 /3");
    agg("feito", "{}", "[[5,true]]", &dias, "1 /1");
    agg("quantidade", UN, "[[1,2],[2,3.5],[2,1.25]]", &none, "6.75 /3");
    agg("quantidade", UN, "[[1,2],[2,3]]", &dias, "5 /2"); /* contar_dias só afeta feito */
    agg("duracao", "{}", "[[1,10],[4,20],[9,30]]", &none, "60 /3");
    /* Média de todos os registros (2,5,5 → 4), não das médias diárias (3,5 e 5 → 4,25). */
    agg("escala", "{}", "[[1,2],[1,5],[2,5]]", &none, "4 /3");
    agg("estruturado", TREINO, "[[1," SESS(ITEM("A", "")) "],[2," SESS(ITEM("A", "")) "]]", &none,
        "2 /2");

    /* Série do estruturado (cenário 3 da US6): Supino 40 e 50 numa sessão, 45 em outra. */
#define SEMANA                                                                              \
    "[[1," SESS(ITEM("Supino", "\"carga\":40,\"reps\":10") "," ITEM("Supino", "\"carga\":50")  \
                "," ITEM("Remada", "\"carga\":90")) "],"                                    \
    "[2," SESS(ITEM("Corrida", "\"obs\":\"leve\"")) "],"                                    \
    "[3," SESS(ITEM("Supino", "\"carga\":45")) "]]"
    measure_query q = Q("carga", MEASURE_OP_MAX, "Supino", false);
    agg("estruturado", TREINO, SEMANA, &q, "50 /2");
    q = Q("carga", MEASURE_OP_SUM, "Supino", false);
    agg("estruturado", TREINO, SEMANA, &q, "135 /2");
    q = Q("carga", MEASURE_OP_DEFAULT, "Supino", false);
    agg("estruturado", TREINO, SEMANA, &q, "135 /2");
    q = Q("carga", MEASURE_OP_DEFAULT, NULL, false);
    agg("estruturado", TREINO, SEMANA, &q, "225 /2");
    q = Q("carga", MEASURE_OP_MAX, NULL, false);
    agg("estruturado", TREINO, SEMANA, &q, "90 /2");
    q = Q("reps", MEASURE_OP_DEFAULT, NULL, false);
    agg("estruturado", TREINO, SEMANA, &q, "10 /1");
    q = Q("carga", MEASURE_OP_SUM, "supino", false); /* maiúsculas importam */
    agg("estruturado", TREINO, SEMANA, &q, "0 /0");
    q = Q("carga", MEASURE_OP_MAX, "Corrida", false);
    agg("estruturado", TREINO, SEMANA, &q, "null /0");
    q = Q("carga", MEASURE_OP_MAX, NULL, false);
    agg("estruturado", TREINO, "[]", &q, "null /0");
    agg("estruturado", TREINO, "[[1," SESS(ITEM("A", "\"carga\":0")) "]]", &q, "0 /1");

    /* Consultas recusadas, também sem registros. */
    q = Q("obs", MEASURE_OP_DEFAULT, NULL, false);
    agg("estruturado", TREINO, SEMANA, &q, "invalid_field");
    q = Q("peso", MEASURE_OP_DEFAULT, NULL, false);
    agg("estruturado", TREINO, "[]", &q, "invalid_field");
    q = Q("", MEASURE_OP_DEFAULT, NULL, false);
    agg("estruturado", TREINO, "[]", &q, "invalid_field");
    q = Q(NULL, MEASURE_OP_MAX, NULL, false);
    agg("estruturado", TREINO, "[]", &q, "invalid_query");
    q = Q(NULL, MEASURE_OP_DEFAULT, "Supino", false);
    agg("estruturado", TREINO, "[]", &q, "invalid_query");
    static const char *const outros[][2] = {
        {"feito", "{}"}, {"quantidade", UN}, {"duracao", "{}"}, {"escala", "{}"}};
    for (size_t i = 0; i < 4; i++) {
        q = Q("carga", MEASURE_OP_DEFAULT, NULL, false);
        agg(outros[i][0], outros[i][1], "[]", &q, "invalid_query");
        q = Q(NULL, MEASURE_OP_SUM, NULL, false);
        agg(outros[i][0], outros[i][1], "[]", &q, "invalid_query");
        q = Q(NULL, MEASURE_OP_DEFAULT, "x", false);
        agg(outros[i][0], outros[i][1], "[]", &q, "invalid_query");
    }

    /* FR-018: mesma soma, bit a bit, nas 120 permutações de 5 valores. */
    static const double xs[5] = {0.1, 0.7, 123456789.123456, 1e9, 0.000001};
    double ref = 0;
    int perms = 0, iguais = 0;
    for (int c = 0; c < 3125; c++) {
        int ix[5], k = c, seen = 0;
        for (int i = 0; i < 5; i++, k /= 5) {
            ix[i] = k % 5;
            seen |= 1 << ix[i];
        }
        if (seen != 31) continue;
        double v[5], s;
        for (int i = 0; i < 5; i++) v[i] = xs[ix[i]];
        CHECK(measure_sum(v, 5, &s));
        if (perms++ == 0) ref = s;
        if (memcmp(&s, &ref, sizeof s) == 0) iguais++;
    }
    CHECK_INT_EQ(perms, 120);
    CHECK_INT_EQ(iguais, 120);
    CHECK(ref == 1123456789.923457);
}
