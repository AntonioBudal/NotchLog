/*
 * test_habits_views.c — leituras agregadas: Hoje (habits_today), calendário (habits_calendar) e
 * série (habits_series). Semana de referência: 2026-12-14 (segunda) a 2026-12-20 (domingo).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "habits_fixture.h"
#include "harness.h"

#define FREQ ",\"frequencia\":{\"tipo\":\"diaria\"}"

static json_value *today(hf_env *e, const char *uid, const char *date) {
    json_value *out = NULL;
    habits_result r = habits_today(e->h, uid, hf_day(date), &out);
    if (r != HABITS_OK) {
        fprintf(stderr, "  today(%s): %s\n", date, habits_result_code(r));
        return NULL;
    }
    return out;
}

/* Grupo do hábito na resposta de Hoje ("esperados", "livres", "perder" ou "-") e o item. */
static const char *group_of(const json_value *t, const char *hid, const json_value **item) {
    static const char *const gs[] = {"esperados", "livres", "perder"};
    for (int g = 0; g < 3; g++) {
        const json_value *arr = json_object_get(t, gs[g]);
        for (size_t i = 0; i < json_array_len(arr); i++) {
            const json_value *it = json_array_get(arr, i);
            const char *id = json_string(json_object_get(json_object_get(it, "habito"), "id"), NULL);
            if (id != NULL && strcmp(id, hid) == 0) {
                if (item) *item = it;
                return gs[g];
            }
        }
    }
    if (item) *item = NULL;
    return "-";
}

/* Grupo de hid em date (como texto estático). */
static const char *where(hf_env *e, const char *uid, const char *hid, const char *date) {
    json_value *t = today(e, uid, date);
    const char *g = group_of(t, hid, NULL);
    json_free(t);
    return g;
}

/* Texto de um membro do item de Hoje (ex.: "periodo", "meta", "valor_do_dia"); "(ausente)". */
static char *today_member(hf_env *e, const char *uid, const char *hid, const char *date,
                          const char *key) {
    json_value *t = today(e, uid, date);
    const json_value *it;
    group_of(t, hid, &it);
    const json_value *m = it ? json_object_get(it, key) : NULL;
    char *s = m ? hf_text(m) : strdup("(ausente)");
    json_free(t);
    return s;
}

#define CHECK_MEMBER(uid, hid, date, key, want)                                            \
    do {                                                                                   \
        char *s_ = today_member(&e, uid, hid, date, key);                                  \
        CHECK_STR_EQ(s_, want);                                                            \
        free(s_);                                                                          \
    } while (0)

SUITE(habits_today) {
    hf_env e;
    CHECK_INT_EQ(hf_open(&e), 0);
    char u[17], dia[17], fix[17], x3[17], liv[17], per[17], arq[17], mes[17];
    CHECK_INT_EQ(hf_new_user(&e, u), 0);
    CHECK_INT_EQ(hf_create(&e, u, "{\"nome\":\"Agua\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\"" FREQ "}", dia),
                 HABITS_OK);
    CHECK_INT_EQ(hf_create(&e, u, "{\"nome\":\"Fix\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\","
                                  "\"frequencia\":{\"tipo\":\"dias_fixos\",\"dias\":[1,3]}}",
                           fix),
                 HABITS_OK);
    CHECK_INT_EQ(hf_create(&e, u, "{\"nome\":\"Treino\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\","
                                  "\"frequencia\":{\"tipo\":\"x_por_semana\",\"vezes\":3},"
                                  "\"meta\":{\"valor\":1,\"periodo\":\"dia\"}}",
                           x3),
                 HABITS_OK);
    CHECK_INT_EQ(hf_create(&e, u, "{\"nome\":\"Livre\",\"direcao\":\"criar\",\"tipo_medida\":\"duracao\","
                                  "\"frequencia\":{\"tipo\":\"livre\"}}",
                           liv),
                 HABITS_OK);
    CHECK_INT_EQ(hf_create(&e, u, "{\"nome\":\"Cigarro\",\"direcao\":\"perder\",\"tipo_medida\":\"quantidade\","
                                  "\"parametros\":{\"unidade\":\"cigarros\"},\"meta\":{\"valor\":5}}",
                           per),
                 HABITS_OK);
    CHECK_INT_EQ(hf_create(&e, u, "{\"nome\":\"Arq\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\"" FREQ "}", arq),
                 HABITS_OK);
    CHECK_INT_EQ(hf_create(&e, u, "{\"nome\":\"Mes\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\","
                                  "\"frequencia\":{\"tipo\":\"x_por_mes\",\"vezes\":2}}",
                           mes),
                 HABITS_OK);
    json_value *out = NULL;
    CHECK_INT_EQ(habits_archive(e.h, u, arq, &out), HABITS_OK);
    json_free(out);

    /* 1. diaria: sempre em esperados, com os registros do dia, mesmo já registrado. */
    CHECK_STR_EQ(where(&e, u, dia, "2026-12-15"), "esperados");
    CHECK_INT_EQ(hf_add(&e, u, dia, "{\"data\":\"2026-12-15\",\"valor\":true}", NULL), HABITS_OK);
    CHECK_STR_EQ(where(&e, u, dia, "2026-12-15"), "esperados");
    CHECK_MEMBER(u, dia, "2026-12-15", "valor_do_dia", "true");
    CHECK_MEMBER(u, dia, "2026-12-16", "valor_do_dia", "null");
    CHECK_MEMBER(u, dia, "2026-12-16", "registros", "[]");
    CHECK_MEMBER(u, dia, "2026-12-15", "periodo", "(ausente)");
    CHECK_MEMBER(u, dia, "2026-12-15", "meta", "(ausente)");
    CHECK_MEMBER(u, dia, "2026-12-15", "dias_desde_ultima_ocorrencia", "(ausente)");

    /* 2. dias_fixos segunda e quarta. */
    CHECK_STR_EQ(where(&e, u, fix, "2026-12-14"), "esperados");
    CHECK_STR_EQ(where(&e, u, fix, "2026-12-15"), "-");
    CHECK_STR_EQ(where(&e, u, fix, "2026-12-16"), "esperados");
    CHECK_STR_EQ(where(&e, u, fix, "2026-12-20"), "-");

    /* 3 e 4. 3 por semana; registros: segunda ×2, quarta, quinta (tabela do data-model). */
    CHECK_INT_EQ(hf_add(&e, u, x3, "{\"data\":\"2026-12-14\",\"valor\":true}", NULL), HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, x3, "{\"data\":\"2026-12-14\",\"valor\":true}", NULL), HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, x3, "{\"data\":\"2026-12-16\",\"valor\":true}", NULL), HABITS_OK);
    CHECK_STR_EQ(where(&e, u, x3, "2026-12-17"), "esperados");
    CHECK_MEMBER(u, x3, "2026-12-17", "periodo", "{\"contagem\":2,\"alvo\":3}");
    CHECK_INT_EQ(hf_add(&e, u, x3, "{\"data\":\"2026-12-17\",\"valor\":true}", NULL), HABITS_OK);
    static const struct {
        const char *date, *grupo, *periodo;
    } tabela[] = {
        {"2026-12-14", "esperados", "{\"contagem\":1,\"alvo\":3}"},
        {"2026-12-15", "esperados", "{\"contagem\":1,\"alvo\":3}"},
        {"2026-12-16", "esperados", "{\"contagem\":2,\"alvo\":3}"},
        {"2026-12-17", "esperados", "{\"contagem\":3,\"alvo\":3}"},
        {"2026-12-18", "-", "(ausente)"},
        {"2026-12-20", "-", "(ausente)"},
        {"2026-12-21", "esperados", "{\"contagem\":0,\"alvo\":3}"},
    };
    for (size_t i = 0; i < sizeof tabela / sizeof tabela[0]; i++) {
        CHECK_STR_EQ(where(&e, u, x3, tabela[i].date), tabela[i].grupo);
        CHECK_MEMBER(u, x3, tabela[i].date, "periodo", tabela[i].periodo);
    }
    {
        json_value *t = today(&e, u, "2026-12-17");
        const json_value *it;
        group_of(t, x3, &it);
        CHECK_INT_EQ(json_array_len(json_object_get(it, "registros")), 1);
        json_free(t);
    }
    /* Meta nunca altera a presença; acumulado do dia em feito = registros. */
    CHECK_MEMBER(u, x3, "2026-12-14", "meta", "{\"valor\":1,\"periodo\":\"dia\",\"acumulado\":2}");
    CHECK_MEMBER(u, x3, "2026-12-15", "meta", "{\"valor\":1,\"periodo\":\"dia\",\"acumulado\":0}");
    /* Registro depois de date não conta. */
    CHECK_MEMBER(u, x3, "2026-12-13", "periodo", "{\"contagem\":0,\"alvo\":3}");

    /* 5. livre. */
    CHECK_STR_EQ(where(&e, u, liv, "2026-12-15"), "livres");
    CHECK_STR_EQ(where(&e, u, liv, "1970-01-01"), "livres");

    /* 6. perder: ocorrências do dia e dias desde a última (0, 5 e nulo). */
    CHECK_STR_EQ(where(&e, u, per, "2026-12-15"), "perder");
    CHECK_MEMBER(u, per, "2026-12-15", "dias_desde_ultima_ocorrencia", "null");
    char c1[17];
    CHECK_INT_EQ(hf_add(&e, u, per, "{\"data\":\"2026-12-15\",\"valor\":2}", c1), HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, per, "{\"data\":\"2026-12-15\",\"valor\":1.5}", NULL), HABITS_OK);
    CHECK_MEMBER(u, per, "2026-12-15", "dias_desde_ultima_ocorrencia", "0");
    CHECK_MEMBER(u, per, "2026-12-20", "dias_desde_ultima_ocorrencia", "5");
    CHECK_MEMBER(u, per, "2026-12-14", "dias_desde_ultima_ocorrencia", "null");
    CHECK_MEMBER(u, per, "2026-12-15", "valor_do_dia", "3.5");
    CHECK_MEMBER(u, per, "2026-12-15", "meta", "{\"valor\":5,\"periodo\":\"dia\",\"acumulado\":3.5}");
    CHECK_MEMBER(u, per, "2026-12-16", "meta", "{\"valor\":5,\"periodo\":\"dia\",\"acumulado\":0}");
    {
        json_value *t = today(&e, u, "2026-12-15");
        const json_value *it;
        group_of(t, per, &it);
        const json_value *regs = json_object_get(it, "registros");
        CHECK_INT_EQ(json_array_len(regs), 2);
        /* Ordem de criação dentro do dia. */
        CHECK_STR_EQ(json_string(json_object_get(json_array_get(regs, 0), "id"), NULL), c1);
        json_free(t);
    }

    /* 7. arquivado não aparece em nenhum grupo; grupos em ordem de criação. */
    CHECK_STR_EQ(where(&e, u, arq, "2026-12-15"), "-");
    {
        json_value *t = today(&e, u, "2026-12-14");
        const json_value *esp = json_object_get(t, "esperados");
        CHECK_INT_EQ(json_array_len(esp), 4); /* dia, fix, x3, mes */
        CHECK_STR_EQ(json_string(json_object_get(json_object_get(json_array_get(esp, 0), "habito"), "id"), NULL),
                     dia);
        CHECK_STR_EQ(json_string(json_object_get(json_object_get(json_array_get(esp, 3), "habito"), "id"), NULL),
                     mes);
        CHECK_STR_EQ(json_string(json_object_get(t, "data"), NULL), "2026-12-14");
        char *s = hf_text(t);
        CHECK(s != NULL && strstr(s, "recorde") == NULL && strstr(s, "sequencia") == NULL &&
              strstr(s, "streak") == NULL && strstr(s, "melhor") == NULL);
        free(s);
        json_free(t);
    }

    /* Contagem mensal e virada de mês e ano. */
    CHECK_INT_EQ(hf_add(&e, u, mes, "{\"data\":\"2026-12-01\",\"valor\":true}", NULL), HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, mes, "{\"data\":\"2026-12-02\",\"valor\":true}", NULL), HABITS_OK);
    CHECK_STR_EQ(where(&e, u, mes, "2026-12-02"), "esperados");
    CHECK_MEMBER(u, mes, "2026-12-02", "periodo", "{\"contagem\":2,\"alvo\":2}");
    CHECK_STR_EQ(where(&e, u, mes, "2026-12-03"), "-");
    CHECK_STR_EQ(where(&e, u, mes, "2026-12-31"), "-");
    CHECK_STR_EQ(where(&e, u, mes, "2027-01-01"), "esperados");
    CHECK_MEMBER(u, mes, "2027-01-01", "periodo", "{\"contagem\":0,\"alvo\":2}");
    CHECK_MEMBER(u, mes, "2026-11-30", "periodo", "{\"contagem\":0,\"alvo\":2}");
    /* Semana que atravessa o ano: 2026-12-31 e 2027-01-01 na mesma semana ISO. */
    char sem[17];
    CHECK_INT_EQ(hf_create(&e, u, "{\"nome\":\"Sem\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\","
                                  "\"frequencia\":{\"tipo\":\"x_por_semana\",\"vezes\":2}}",
                           sem),
                 HABITS_OK);
    hf_set_day(&e, "2027-01-02");
    CHECK_INT_EQ(hf_add(&e, u, sem, "{\"data\":\"2026-12-31\",\"valor\":true}", NULL), HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, sem, "{\"data\":\"2027-01-01\",\"valor\":true}", NULL), HABITS_OK);
    CHECK_MEMBER(u, sem, "2027-01-01", "periodo", "{\"contagem\":2,\"alvo\":2}");
    CHECK_STR_EQ(where(&e, u, sem, "2027-01-03"), "-");
    CHECK_STR_EQ(where(&e, u, sem, "2027-01-04"), "esperados");

    /* Acumulado da meta por dia, semana e mês nos 5 tipos (null em escala vazia). */
    static const struct {
        const char *def, *v1, *v2, *acc_semana, *acc_vazio;
    } metas[] = {
        {"\"tipo_medida\":\"feito\"", "true", "true", "2", "0"},
        {"\"tipo_medida\":\"quantidade\",\"parametros\":{\"unidade\":\"l\"}", "0.1", "0.2", "0.3", "0"},
        {"\"tipo_medida\":\"duracao\"", "20", "25", "45", "0"},
        {"\"tipo_medida\":\"escala\"", "2", "5", "3.5", "null"},
        {"\"tipo_medida\":\"estruturado\",\"parametros\":{\"campos\":[{\"nome\":\"c\",\"tipo\":\"numero\"}]}",
         "{\"itens\":[{\"nome\":\"a\",\"valores\":{\"c\":1}}]}", "{\"itens\":[{\"nome\":\"b\",\"valores\":{}}]}",
         "2", "0"},
    };
    static const char *const periodos[] = {"dia", "semana", "mes"};
    for (size_t i = 0; i < sizeof metas / sizeof metas[0]; i++) {
        for (int p = 0; p < 3; p++) {
            char body[512], hid[17], want[160];
            snprintf(body, sizeof body,
                     "{\"nome\":\"M\",\"direcao\":\"criar\",%s" FREQ
                     ",\"meta\":{\"valor\":3,\"periodo\":\"%s\"}}",
                     metas[i].def, periodos[p]);
            CHECK_INT_EQ(hf_create(&e, u, body, hid), HABITS_OK);
            snprintf(body, sizeof body, "{\"data\":\"2026-12-01\",\"valor\":%s}", metas[i].v1);
            CHECK_INT_EQ(hf_add(&e, u, hid, body, NULL), HABITS_OK); /* outra semana, mesmo mês */
            snprintf(body, sizeof body, "{\"data\":\"2026-12-15\",\"valor\":%s}", metas[i].v1);
            CHECK_INT_EQ(hf_add(&e, u, hid, body, NULL), HABITS_OK);
            snprintf(body, sizeof body, "{\"data\":\"2026-12-16\",\"valor\":%s}", metas[i].v2);
            CHECK_INT_EQ(hf_add(&e, u, hid, body, NULL), HABITS_OK);
            snprintf(body, sizeof body, "{\"data\":\"2026-12-18\",\"valor\":%s}", metas[i].v2);
            CHECK_INT_EQ(hf_add(&e, u, hid, body, NULL), HABITS_OK); /* depois de date */
            const char *acc = p == 0 ? metas[i].v2 : metas[i].acc_semana;
            char acc_mes[32];
            if (p == 2) { /* mês: 12-01 + 12-15 + 12-16 */
                static const char *const mes3[] = {"3", "0.4", "65", "3", "3"};
                snprintf(acc_mes, sizeof acc_mes, "%s", mes3[i]);
                acc = acc_mes;
            }
            if (p == 0 && i == 0) acc = "1";
            if (p == 0 && i == 4) acc = "1";
            snprintf(want, sizeof want, "{\"valor\":3,\"periodo\":\"%s\",\"acumulado\":%s}", periodos[p], acc);
            CHECK_MEMBER(u, hid, "2026-12-16", "meta", want);
            snprintf(want, sizeof want, "{\"valor\":3,\"periodo\":\"%s\",\"acumulado\":%s}", periodos[p],
                     metas[i].acc_vazio);
            CHECK_MEMBER(u, hid, "2026-11-30", "meta", want);
            CHECK_STR_EQ(where(&e, u, hid, "2026-12-16"), "esperados"); /* meta não tira da lista */
        }
    }

    /* Formato completo de um item perder. */
    {
        char u2[17], h[17], r1[17];
        CHECK_INT_EQ(hf_new_user(&e, u2), 0);
        CHECK_INT_EQ(hf_create(&e, u2, "{\"nome\":\"Cigarro\",\"direcao\":\"perder\",\"tipo_medida\":\"quantidade\","
                                       "\"parametros\":{\"unidade\":\"cigarros\"},\"meta\":{\"valor\":5}}",
                               h),
                     HABITS_OK);
        hf_set_day(&e, "2026-12-17");
        CHECK_INT_EQ(hf_add(&e, u2, h, "{\"data\":\"2026-12-15\",\"valor\":4}", r1), HABITS_OK);
        json_value *t = today(&e, u2, "2026-12-17");
        char *s = hf_text(t);
        char want[1024];
        snprintf(want, sizeof want,
                 "{\"v\":1,\"data\":\"2026-12-17\",\"esperados\":[],\"livres\":[],\"perder\":[{\"habito\":"
                 "{\"id\":\"%s\",\"nome\":\"Cigarro\",\"direcao\":\"perder\",\"tipo_medida\":\"quantidade\","
                 "\"parametros\":{\"unidade\":\"cigarros\"},\"meta\":{\"valor\":5,\"periodo\":\"dia\"},"
                 "\"preset\":\"personalizado\",\"arquivado\":false},\"registros\":[],\"valor_do_dia\":null,"
                 "\"meta\":{\"valor\":5,\"periodo\":\"dia\",\"acumulado\":0},"
                 "\"dias_desde_ultima_ocorrencia\":2}]}",
                 h);
        CHECK_STR_EQ(s, want);
        free(s);
        json_free(t);
        /* Usuário sem hábitos: grupos vazios, sem arquivos. */
        char u3[17];
        CHECK_INT_EQ(hf_new_user(&e, u3), 0);
        t = today(&e, u3, "2026-12-17");
        s = hf_text(t);
        CHECK_STR_EQ(s, "{\"v\":1,\"data\":\"2026-12-17\",\"esperados\":[],\"livres\":[],\"perder\":[]}");
        free(s);
        json_free(t);
        CHECK(hf_read(&e, u3, "habitos.json", NULL) == NULL);
        CHECK(hf_read(&e, u3, "registros.log", NULL) == NULL);
    }
    CHECK(hf_same_after_forget(&e, u));
    hf_close(&e);
}

/* ------------------------------------------------------------------------------------ */
/* habits_calendar                                                                       */

static char *calendar(hf_env *e, const char *uid, const char *hid, const char *from,
                      const char *to, const char *ref) {
    json_value *out = NULL;
    habits_result r = habits_calendar(e->h, uid, hid, hf_day(from), hf_day(to),
                                      hf_day(ref ? ref : to), &out);
    if (r != HABITS_OK) return strdup(habits_result_code(r));
    /* Sem o prefixo fixo (v, habito_id, from, to). */
    json_value *rest = json_new_object();
    json_object_put(&rest, "dias", json_clone(json_object_get(out, "dias")));
    const json_value *d = json_object_get(out, "dias_desde_ultima_ocorrencia");
    if (d) json_object_put(&rest, "dias_desde_ultima_ocorrencia", json_clone(d));
    char *s = hf_text(rest);
    json_free(rest);
    json_free(out);
    return s;
}

#define CHECK_CAL(uid, hid, from, to, ref, want)                                           \
    do {                                                                                   \
        char *s_ = calendar(&e, uid, hid, from, to, ref);                                  \
        CHECK_STR_EQ(s_, want);                                                            \
        free(s_);                                                                          \
    } while (0)

SUITE(habits_calendar) {
    hf_env e;
    CHECK_INT_EQ(hf_open(&e), 0);
    char u[17];
    CHECK_INT_EQ(hf_new_user(&e, u), 0);

    /* 1. Dois registros no mesmo dia, por tipo. */
    static const struct {
        const char *def, *v1, *v2, *dia;
    } tipos[] = {
        {"\"tipo_medida\":\"feito\"", "true", "true", "true"},
        {"\"tipo_medida\":\"quantidade\",\"parametros\":{\"unidade\":\"l\"}", "2", "3.5", "5.5"},
        {"\"tipo_medida\":\"duracao\"", "20", "25", "45"},
        {"\"tipo_medida\":\"escala\"", "2", "5", "3.5"},
        {"\"tipo_medida\":\"estruturado\",\"parametros\":{\"campos\":[{\"nome\":\"c\",\"tipo\":\"numero\"}]}",
         "{\"itens\":[{\"nome\":\"a\",\"valores\":{\"c\":1}}]}", "{\"itens\":[{\"nome\":\"b\",\"valores\":{}}]}",
         "[{\"itens\":[{\"nome\":\"a\",\"valores\":{\"c\":1}}]},{\"itens\":[{\"nome\":\"b\",\"valores\":{}}]}]"},
    };
    for (size_t i = 0; i < sizeof tipos / sizeof tipos[0]; i++) {
        char body[512], hid[17], want[512];
        snprintf(body, sizeof body, "{\"nome\":\"C\",\"direcao\":\"criar\",%s" FREQ "}", tipos[i].def);
        CHECK_INT_EQ(hf_create(&e, u, body, hid), HABITS_OK);
        snprintf(body, sizeof body, "{\"data\":\"2026-12-15\",\"valor\":%s}", tipos[i].v1);
        CHECK_INT_EQ(hf_add(&e, u, hid, body, NULL), HABITS_OK);
        snprintf(body, sizeof body, "{\"data\":\"2026-12-15\",\"valor\":%s}", tipos[i].v2);
        CHECK_INT_EQ(hf_add(&e, u, hid, body, NULL), HABITS_OK);
        /* 5. criar: sem dias_desde_ultima_ocorrencia. */
        snprintf(want, sizeof want, "{\"dias\":[{\"data\":\"2026-12-15\",\"valor\":%s,\"registros\":2}]}",
                 tipos[i].dia);
        CHECK_CAL(u, hid, "2026-12-01", "2026-12-31", NULL, want);
    }

    /* 2. Só dias com registro, em ordem, com as pontas incluídas. */
    char p[17], a[17], b[17];
    CHECK_INT_EQ(hf_create(&e, u, "{\"nome\":\"P\",\"direcao\":\"perder\",\"tipo_medida\":\"duracao\"}", p),
                 HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, p, "{\"data\":\"2026-12-20\",\"valor\":3}", NULL), HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, p, "{\"data\":\"2026-12-10\",\"valor\":1}", a), HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, p, "{\"data\":\"2026-12-15\",\"valor\":2}", b), HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, p, "{\"data\":\"2026-12-09\",\"valor\":9}", NULL), HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, p, "{\"data\":\"2026-12-21\",\"valor\":9}", NULL), HABITS_OK);
    CHECK_CAL(u, p, "2026-12-10", "2026-12-20", NULL,
              "{\"dias\":[{\"data\":\"2026-12-10\",\"valor\":1,\"registros\":1},"
              "{\"data\":\"2026-12-15\",\"valor\":2,\"registros\":1},"
              "{\"data\":\"2026-12-20\",\"valor\":3,\"registros\":1}],\"dias_desde_ultima_ocorrencia\":0}");
    /* 3. Última ocorrência fora do intervalo: 2026-12-15 → ref 2026-12-20 = 5... aqui com ref
     * anterior ao registro de 12-20. */
    CHECK_CAL(u, p, "2026-12-16", "2026-12-19", "2026-12-19",
              "{\"dias\":[],\"dias_desde_ultima_ocorrencia\":4}");
    CHECK_CAL(u, p, "2026-12-16", "2026-12-17", "2026-12-20",
              "{\"dias\":[],\"dias_desde_ultima_ocorrencia\":0}");
    /* 4. Sem ocorrência até ref → null; na própria data → 0. */
    CHECK_CAL(u, p, "2026-12-01", "2026-12-08", NULL, "{\"dias\":[],\"dias_desde_ultima_ocorrencia\":null}");
    CHECK_CAL(u, p, "2026-12-01", "2026-12-09", NULL,
              "{\"dias\":[{\"data\":\"2026-12-09\",\"valor\":9,\"registros\":1}],"
              "\"dias_desde_ultima_ocorrencia\":0}");
    /* Efeito de edit de data e de del. */
    CHECK_INT_EQ(hf_entry_put(&e, u, a, "{\"data\":\"2026-12-15\",\"valor\":1}"), HABITS_OK);
    CHECK_INT_EQ(habits_entry_delete(e.h, u, b), HABITS_OK);
    CHECK_CAL(u, p, "2026-12-10", "2026-12-19", NULL,
              "{\"dias\":[{\"data\":\"2026-12-15\",\"valor\":1,\"registros\":1}],"
              "\"dias_desde_ultima_ocorrencia\":4}");

    /* Cenário 3 exato: última ocorrência 2026-12-15, referência 2026-12-20. */
    char p2[17];
    CHECK_INT_EQ(hf_create(&e, u, "{\"nome\":\"P2\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\"}", p2),
                 HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, p2, "{\"data\":\"2026-12-15\",\"valor\":true}", NULL), HABITS_OK);
    CHECK_CAL(u, p2, "2026-12-16", "2026-12-31", "2026-12-20",
              "{\"dias\":[],\"dias_desde_ultima_ocorrencia\":5}");

    /* 29 de fevereiro. */
    char f[17];
    CHECK_INT_EQ(hf_create(&e, u, "{\"nome\":\"F\",\"direcao\":\"criar\",\"tipo_medida\":\"duracao\"" FREQ "}", f),
                 HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, f, "{\"data\":\"2024-02-29\",\"valor\":7}", NULL), HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, f, "{\"data\":\"2024-03-01\",\"valor\":8}", NULL), HABITS_OK);
    CHECK_CAL(u, f, "2024-02-01", "2024-02-29", NULL,
              "{\"dias\":[{\"data\":\"2024-02-29\",\"valor\":7,\"registros\":1}]}");

    /* Intervalo: 366 dias aceitos, 367 e invertido recusados; hábito inexistente. */
    CHECK_CAL(u, f, "2024-01-01", "2024-12-31", NULL,
              "{\"dias\":[{\"data\":\"2024-02-29\",\"valor\":7,\"registros\":1},"
              "{\"data\":\"2024-03-01\",\"valor\":8,\"registros\":1}]}");
    CHECK_CAL(u, f, "2024-01-01", "2025-01-01", NULL, "invalid_range");
    CHECK_CAL(u, f, "2024-01-02", "2024-01-01", NULL, "invalid_range");
    CHECK_CAL(u, "0123456789abcdef", "2024-01-01", "2024-01-02", NULL, "habit_not_found");
    /* Hábito arquivado continua consultável. */
    json_value *out = NULL;
    CHECK_INT_EQ(habits_archive(e.h, u, f, &out), HABITS_OK);
    json_free(out);
    CHECK_CAL(u, f, "2024-03-01", "2024-03-01", NULL,
              "{\"dias\":[{\"data\":\"2024-03-01\",\"valor\":8,\"registros\":1}]}");
    /* Prefixo da resposta. */
    CHECK_INT_EQ(habits_calendar(e.h, u, f, hf_day("2024-03-01"), hf_day("2024-03-02"), hf_day("2024-03-02"), &out),
                 HABITS_OK);
    char *s = hf_text(out);
    char want[256];
    snprintf(want, sizeof want,
             "{\"v\":1,\"habito_id\":\"%s\",\"from\":\"2024-03-01\",\"to\":\"2024-03-02\",\"dias\":"
             "[{\"data\":\"2024-03-01\",\"valor\":8,\"registros\":1}]}",
             f);
    CHECK_STR_EQ(s, want);
    free(s);
    json_free(out);
    CHECK(hf_same_after_forget(&e, u));
    hf_close(&e);
}

/* ------------------------------------------------------------------------------------ */
/* habits_series                                                                         */

static char *series(hf_env *e, const char *uid, const char *hid, cal_period b, const char *from,
                    const char *to, const char *field, const char *op, const char *item) {
    measure_query q = {0};
    q.field = field;
    q.item = item;
    q.op = op == NULL ? MEASURE_OP_DEFAULT : strcmp(op, "max") == 0 ? MEASURE_OP_MAX : MEASURE_OP_SUM;
    json_value *out = NULL;
    habits_result r = habits_series(e->h, uid, hid, b, hf_day(from), hf_day(to), &q, &out);
    if (r != HABITS_OK) return strdup(habits_result_code(r));
    char *s = hf_text(json_object_get(out, "pontos"));
    json_free(out);
    return s;
}

#define CHECK_SERIES(hid, b, from, to, field, op, item, want)                              \
    do {                                                                                   \
        char *s_ = series(&e, u, hid, b, from, to, field, op, item);                       \
        CHECK_STR_EQ(s_, want);                                                            \
        free(s_);                                                                          \
    } while (0)

#define PT(per, ini, val, n) "{\"periodo\":\"" per "\",\"inicio\":\"" ini "\",\"valor\":" val ",\"registros\":" n "}"

SUITE(habits_series) {
    hf_env e;
    CHECK_INT_EQ(hf_open(&e), 0);
    hf_set_day(&e, "2027-01-02");
    char u[17], d[17], st[17], fc[17], fp[17], esc[17];
    CHECK_INT_EQ(hf_new_user(&e, u), 0);

    /* 1. Virada de ano: mesma semana ISO, meses diferentes. */
    CHECK_INT_EQ(hf_create(&e, u, "{\"nome\":\"D\",\"direcao\":\"criar\",\"tipo_medida\":\"duracao\"" FREQ "}", d),
                 HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, d, "{\"data\":\"2026-12-31\",\"valor\":10}", NULL), HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, d, "{\"data\":\"2027-01-01\",\"valor\":20}", NULL), HABITS_OK);
    CHECK_SERIES(d, CAL_WEEK, "2026-12-28", "2027-01-03", NULL, NULL, NULL,
                 "[" PT("2026-W53", "2026-12-28", "30", "2") "]");
    CHECK_SERIES(d, CAL_MONTH, "2026-12-28", "2027-01-03", NULL, NULL, NULL,
                 "[" PT("2026-12", "2026-12-01", "10", "1") "," PT("2027-01", "2027-01-01", "20", "1") "]");
    /* 2. Semanas vazias presentes com 0; inicio anterior a from; registros fora do intervalo
     * excluídos de períodos parciais. */
    CHECK_INT_EQ(hf_add(&e, u, d, "{\"data\":\"2026-12-14\",\"valor\":5}", NULL), HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, d, "{\"data\":\"2026-12-15\",\"valor\":6}", NULL), HABITS_OK);
    CHECK_SERIES(d, CAL_WEEK, "2026-12-15", "2026-12-31", NULL, NULL, NULL,
                 "[" PT("2026-W51", "2026-12-14", "6", "1") "," PT("2026-W52", "2026-12-21", "0", "0") ","
                 PT("2026-W53", "2026-12-28", "10", "1") "]");
    CHECK_SERIES(d, CAL_MONTH, "2026-12-15", "2026-12-15", NULL, NULL, NULL,
                 "[" PT("2026-12", "2026-12-01", "6", "1") "]");
    /* Consulta em tipo que não a aceita → invalid_query. */
    CHECK_SERIES(d, CAL_WEEK, "2026-12-15", "2026-12-31", "carga", NULL, NULL, "invalid_query");
    CHECK_SERIES(d, CAL_WEEK, "2026-12-15", "2026-12-31", NULL, "max", NULL, "invalid_query");
    /* Limites do intervalo. */
    CHECK_SERIES(d, CAL_WEEK, "2017-01-01", "2027-01-09", NULL, NULL, NULL, "invalid_range"); /* 3661 dias */
    CHECK_SERIES(d, CAL_WEEK, "2026-12-16", "2026-12-15", NULL, NULL, NULL, "invalid_range");
    {
        json_value *out = NULL;
        cal_day from = hf_day("2017-01-01");
        CHECK_INT_EQ(habits_series(e.h, u, d, CAL_MONTH, from, from + 3659, NULL, &out), HABITS_OK);
        CHECK_INT_EQ(json_array_len(json_object_get(out, "pontos")), 121);
        json_free(out);
        CHECK_INT_EQ(habits_series(e.h, u, d, CAL_MONTH, from, from + 3660, NULL, &out), HABITS_ERR_INVALID_RANGE);
        CHECK_INT_EQ(habits_series(e.h, u, d, CAL_DAY_P, from, from + 3, NULL, &out), HABITS_ERR_INVALID_QUERY);
    }

    /* 3 a 5. Estruturado: field, op, item. */
    CHECK_INT_EQ(hf_create(&e, u, "{\"nome\":\"Treino\",\"direcao\":\"criar\",\"tipo_medida\":\"estruturado\""
                                  ",\"parametros\":{\"campos\":[{\"nome\":\"carga\",\"tipo\":\"numero\"},"
                                  "{\"nome\":\"reps\",\"tipo\":\"numero\",\"oculto\":true},"
                                  "{\"nome\":\"obs\",\"tipo\":\"texto\"}]}" FREQ "}",
                           st),
                 HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, st, "{\"data\":\"2026-12-28\",\"valor\":{\"itens\":["
                                   "{\"nome\":\"Supino\",\"valores\":{\"carga\":40,\"reps\":10}},"
                                   "{\"nome\":\"Supino\",\"valores\":{\"carga\":50,\"reps\":8}},"
                                   "{\"nome\":\"Remada\",\"valores\":{\"carga\":70,\"reps\":12}}]}}",
                        NULL),
                 HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, st, "{\"data\":\"2026-12-30\",\"valor\":{\"itens\":["
                                   "{\"nome\":\"Supino\",\"valores\":{\"carga\":45}},"
                                   "{\"nome\":\"Corrida\",\"valores\":{\"obs\":\"leve\"}}]}}",
                        NULL),
                 HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, st, "{\"data\":\"2026-12-21\",\"valor\":{\"itens\":["
                                   "{\"nome\":\"Corrida\",\"valores\":{\"obs\":\"x\"}}]}}",
                        NULL),
                 HABITS_OK);
    const char *F = "2026-12-21", *T = "2027-01-03";
    CHECK_SERIES(st, CAL_WEEK, F, T, "carga", "max", "Supino",
                 "[" PT("2026-W52", "2026-12-21", "null", "0") "," PT("2026-W53", "2026-12-28", "50", "2") "]");
    CHECK_SERIES(st, CAL_WEEK, F, T, "carga", "sum", "Supino",
                 "[" PT("2026-W52", "2026-12-21", "0", "0") "," PT("2026-W53", "2026-12-28", "135", "2") "]");
    CHECK_SERIES(st, CAL_WEEK, F, T, "carga", NULL, "Supino",
                 "[" PT("2026-W52", "2026-12-21", "0", "0") "," PT("2026-W53", "2026-12-28", "135", "2") "]");
    CHECK_SERIES(st, CAL_WEEK, F, T, "carga", "max", NULL,
                 "[" PT("2026-W52", "2026-12-21", "null", "0") "," PT("2026-W53", "2026-12-28", "70", "2") "]");
    CHECK_SERIES(st, CAL_WEEK, F, T, "carga", "sum", "supino",
                 "[" PT("2026-W52", "2026-12-21", "0", "0") "," PT("2026-W53", "2026-12-28", "0", "0") "]");
    CHECK_SERIES(st, CAL_WEEK, F, T, "reps", "sum", NULL, /* campo oculto utilizável */
                 "[" PT("2026-W52", "2026-12-21", "0", "0") "," PT("2026-W53", "2026-12-28", "30", "1") "]");
    CHECK_SERIES(st, CAL_WEEK, F, T, NULL, NULL, NULL, /* sem field: número de sessões */
                 "[" PT("2026-W52", "2026-12-21", "1", "1") "," PT("2026-W53", "2026-12-28", "2", "2") "]");
    CHECK_SERIES(st, CAL_WEEK, F, T, "peso", "max", NULL, "invalid_field");
    CHECK_SERIES(st, CAL_WEEK, F, T, "obs", NULL, NULL, "invalid_field");
    CHECK_SERIES(st, CAL_WEEK, F, T, NULL, "max", NULL, "invalid_query");
    CHECK_SERIES(st, CAL_WEEK, F, T, NULL, NULL, "Supino", "invalid_query");

    /* feito: criar conta dias distintos; perder conta registros. */
    CHECK_INT_EQ(hf_create(&e, u, "{\"nome\":\"FC\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\"" FREQ "}", fc),
                 HABITS_OK);
    CHECK_INT_EQ(hf_create(&e, u, "{\"nome\":\"FP\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\"}", fp),
                 HABITS_OK);
    for (int i = 0; i < 2; i++) {
        const char *h = i ? fp : fc;
        CHECK_INT_EQ(hf_add(&e, u, h, "{\"data\":\"2026-12-28\",\"valor\":true}", NULL), HABITS_OK);
        CHECK_INT_EQ(hf_add(&e, u, h, "{\"data\":\"2026-12-28\",\"valor\":true}", NULL), HABITS_OK);
        CHECK_INT_EQ(hf_add(&e, u, h, "{\"data\":\"2026-12-29\",\"valor\":true}", NULL), HABITS_OK);
    }
    CHECK_SERIES(fc, CAL_WEEK, "2026-12-28", "2026-12-31", NULL, NULL, NULL,
                 "[" PT("2026-W53", "2026-12-28", "2", "3") "]");
    CHECK_SERIES(fp, CAL_WEEK, "2026-12-28", "2026-12-31", NULL, NULL, NULL,
                 "[" PT("2026-W53", "2026-12-28", "3", "3") "]");

    /* escala: média dos registros; vazio → null. */
    CHECK_INT_EQ(hf_create(&e, u, "{\"nome\":\"E\",\"direcao\":\"criar\",\"tipo_medida\":\"escala\"" FREQ "}", esc),
                 HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, esc, "{\"data\":\"2026-12-28\",\"valor\":2}", NULL), HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, esc, "{\"data\":\"2026-12-28\",\"valor\":2}", NULL), HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, esc, "{\"data\":\"2026-12-29\",\"valor\":5}", NULL), HABITS_OK);
    CHECK_SERIES(esc, CAL_WEEK, F, T, NULL, NULL, NULL,
                 "[" PT("2026-W52", "2026-12-21", "null", "0") "," PT("2026-W53", "2026-12-28", "3", "3") "]");

    /* Prefixo da resposta. */
    {
        json_value *out = NULL;
        CHECK_INT_EQ(habits_series(e.h, u, d, CAL_MONTH, hf_day("2026-12-31"), hf_day("2026-12-31"), NULL, &out),
                     HABITS_OK);
        char *s = hf_text(out);
        char want[256];
        snprintf(want, sizeof want,
                 "{\"v\":1,\"habito_id\":\"%s\",\"bucket\":\"month\",\"from\":\"2026-12-31\",\"to\":\"2026-12-31\","
                 "\"pontos\":[" PT("2026-12", "2026-12-01", "10", "1") "]}",
                 d);
        CHECK_STR_EQ(s, want);
        free(s);
        json_free(out);
    }
    CHECK(hf_same_after_forget(&e, u));
    hf_close(&e);
}
