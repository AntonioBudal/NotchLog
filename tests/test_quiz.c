/*
 * test_quiz.c — motor do quiz sem disco nem rede: validação e normalização das respostas
 * (quiz_answers), aplicação das regras com precedência e determinismo (quiz_apply) e lista de
 * sobrescritas (quiz_overwrites). Conteúdo: content_fixture (regras descritas no .h).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "content.h"
#include "content_fixture.h"
#include "harness.h"
#include "quiz.h"

/* Carrega dir; NULL em falha (com mensagem). */
static content *load(const char *dir) {
    content *c = NULL;
    char err[512] = "";
    if (content_load(dir, &c, err, sizeof err) != 0) fprintf(stderr, "  load: %s\n", err);
    return c;
}

/* Lê e valida text; copia o id da pergunta problemática para perg (se houver). */
static quiz_result parse(const content *c, const char *text, quiz_answers *a, char *perg,
                         size_t pcap) {
    json_value *body = json_parse(text, strlen(text), NULL, NULL);
    if (body == NULL) {
        snprintf(perg, pcap, "(json)");
        return QUIZ_ERR_INTERNAL;
    }
    const char *p = NULL;
    quiz_result r = quiz_parse_answers(c, body, a, &p);
    snprintf(perg, pcap, "%s", p ? p : "");
    json_free(body);
    return r;
}

static char *ser(const json_value *v) { return v ? json_serialize(v, NULL) : NULL; }

#define EXPECT_ANS(c, text, code, perg_want)                                              \
    do {                                                                                  \
        quiz_answers a_;                                                                  \
        char p_[64];                                                                      \
        CHECK_INT_EQ(parse(c, text, &a_, p_, sizeof p_), code);                           \
        CHECK_STR_EQ(p_, perg_want);                                                      \
    } while (0)

SUITE(quiz_answers) {
    char *dir = cf_dir_new();
    content *c = dir ? load(dir) : NULL;
    CHECK(c != NULL);
    if (c == NULL) {
        cf_free(dir);
        return;
    }
    quiz_answers a;
    char p[64];

    CHECK_INT_EQ(parse(c, "{\"respostas\":{\"areas\":[\"tarefas\",\"habitos_perder\"],"
                          "\"paleta\":\"escuro\"}}", &a, p, sizeof p), QUIZ_OK);
    CHECK_INT_EQ(a.sel[0], 0x9);
    CHECK_INT_EQ(a.sel[1], 0x2);
    CHECK_INT_EQ(a.sel[2], 0); /* opcional ausente = nenhuma seleção */
    CHECK_INT_EQ(parse(c, "{\"respostas\":{\"areas\":[\"projetos\"],\"paleta\":[\"claro\"],"
                          "\"densidade\":\"espacada\"}}", &a, p, sizeof p), QUIZ_OK);
    CHECK_INT_EQ(a.sel[1], 0x1);
    CHECK_INT_EQ(a.sel[2], 0x2);
    CHECK_INT_EQ(parse(c, "{\"respostas\":{\"areas\":[\"projetos\"],\"paleta\":\"claro\"},"
                          "\"extra\":1}", &a, p, sizeof p), QUIZ_OK);

    EXPECT_ANS(c, "{\"respostas\":{\"cor\":\"azul\",\"areas\":[\"tarefas\"],\"paleta\":\"claro\"}}",
               QUIZ_ERR_INVALID_ANSWERS, "cor");
    EXPECT_ANS(c, "{\"respostas\":{\"areas\":[\"talvez\"],\"paleta\":\"claro\"}}",
               QUIZ_ERR_INVALID_ANSWERS, "areas");
    EXPECT_ANS(c, "{\"respostas\":{\"areas\":[\"tarefas\",\"tarefas\"],\"paleta\":\"claro\"}}",
               QUIZ_ERR_INVALID_ANSWERS, "areas");
    EXPECT_ANS(c, "{\"respostas\":{\"areas\":[\"tarefas\"],\"paleta\":[\"claro\",\"escuro\"]}}",
               QUIZ_ERR_INVALID_ANSWERS, "paleta");
    EXPECT_ANS(c, "{\"respostas\":{\"areas\":\"tarefas\",\"paleta\":\"claro\"}}",
               QUIZ_ERR_INVALID_ANSWERS, "areas");
    EXPECT_ANS(c, "{\"respostas\":{\"areas\":[],\"paleta\":\"claro\"}}", QUIZ_ERR_INVALID_ANSWERS,
               "areas");
    EXPECT_ANS(c, "{\"respostas\":{\"areas\":[\"tarefas\"]}}", QUIZ_ERR_INVALID_ANSWERS, "paleta");
    EXPECT_ANS(c, "{\"respostas\":{\"areas\":[1],\"paleta\":\"claro\"}}", QUIZ_ERR_INVALID_ANSWERS,
               "areas");
    EXPECT_ANS(c, "{\"respostas\":{\"areas\":[\"tarefas\"],\"paleta\":3}}",
               QUIZ_ERR_INVALID_ANSWERS, "paleta");
    EXPECT_ANS(c, "{\"respostas\":{\"areas\":[\"tarefas\"],\"paleta\":\"verde\"}}",
               QUIZ_ERR_INVALID_ANSWERS, "paleta");
    EXPECT_ANS(c, "{\"respostas\":{\"areas\":[\"tarefas\"],\"paleta\":\"claro\","
                  "\"densidade\":[]}}", QUIZ_ERR_INVALID_ANSWERS, "densidade");
    EXPECT_ANS(c, "{}", QUIZ_ERR_INVALID_BODY, "");
    EXPECT_ANS(c, "{\"respostas\":[]}", QUIZ_ERR_INVALID_BODY, "");
    EXPECT_ANS(c, "{\"respostas\":\"x\"}", QUIZ_ERR_INVALID_BODY, "");
    EXPECT_ANS(c, "[1]", QUIZ_ERR_INVALID_BODY, "");

    /* Acima de max: variante com max 2. */
    char *dir2 = cf_dir_new();
    if (dir2 != NULL && cf_write_replaced(dir2, "quiz.json", CF_QUIZ, "\"max\":4", "\"max\":2") == 0) {
        content *c2 = load(dir2);
        CHECK(c2 != NULL);
        if (c2 != NULL) {
            EXPECT_ANS(c2, "{\"respostas\":{\"areas\":[\"tarefas\",\"projetos\",\"habitos_criar\"],"
                           "\"paleta\":\"claro\"}}", QUIZ_ERR_INVALID_ANSWERS, "areas");
            EXPECT_ANS(c2, "{\"respostas\":{\"areas\":[\"tarefas\",\"projetos\"],"
                           "\"paleta\":\"claro\"}}", QUIZ_OK, "");
        }
        content_free(c2);
    }
    cf_free(dir2);

    /* Normalização: perguntas e opções na ordem de quiz.json. */
    CHECK_INT_EQ(parse(c, "{\"respostas\":{\"densidade\":\"espacada\","
                          "\"areas\":[\"habitos_perder\",\"tarefas\"],\"paleta\":[\"escuro\"]}}",
                       &a, p, sizeof p), QUIZ_OK);
    json_value *n = quiz_answers_to_json(c, &a);
    char *s = ser(n);
    CHECK_STR_EQ(s, "{\"areas\":[\"tarefas\",\"habitos_perder\"],\"paleta\":\"escuro\","
                    "\"densidade\":\"espacada\"}");
    free(s);
    json_free(n);

    content_free(c);
    cf_free(dir);
}

/* Aplica text sobre start; devolve QUIZ_* e preenche res/touched. */
static quiz_result apply(const content *c, const char *text, const user_config *start,
                         user_config *res, uint32_t *touched) {
    quiz_answers a;
    char p[64];
    quiz_result r = parse(c, text, &a, p, sizeof p);
    if (r != QUIZ_OK) {
        memset(res, 0, sizeof *res);
        return r;
    }
    return quiz_apply(c, &a, start, res, touched);
}

/* Embaralha (Fisher–Yates) com LCG de semente fixa. */
static unsigned lcg(unsigned *s) {
    *s = *s * 1103515245u + 12345u;
    return (*s >> 16) & 0x7fff;
}

static void shuffle(const char **v, size_t n, unsigned *seed) {
    for (size_t i = n; i > 1; i--) {
        size_t j = lcg(seed) % i;
        const char *t = v[i - 1];
        v[i - 1] = v[j];
        v[j] = t;
    }
}

SUITE(quiz_apply) {
    char *dir = cf_dir_new();
    content *c = dir ? load(dir) : NULL;
    CHECK(c != NULL);
    if (c == NULL) {
        cf_free(dir);
        return;
    }
    user_config def, res;
    uint32_t t = 0;
    CHECK_INT_EQ(config_default(c, &def), 0);

    /* Última regra vence: regras 5 (escuro) e 6 (escuro + projetos → claro). */
    CHECK_INT_EQ(apply(c, "{\"respostas\":{\"areas\":[\"projetos\"],\"paleta\":\"escuro\"}}", &def,
                       &res, &t), QUIZ_OK);
    CHECK_INT_EQ(res.paleta, 0);
    CHECK(t & (1u << CF_PALETA));
    CHECK_INT_EQ(res.vis[AREA_HABITOS_CRIAR], VIEW_CALENDARIO);
    CHECK(res.visivel[AREA_PROJETOS] && !res.visivel[AREA_TAREFAS]);
    config_clear(&res);
    CHECK_INT_EQ(apply(c, "{\"respostas\":{\"areas\":[\"tarefas\"],\"paleta\":\"escuro\"}}", &def,
                       &res, &t), QUIZ_OK);
    CHECK_INT_EQ(res.paleta, 1);
    config_clear(&res);

    /* Regra sem condição sempre aplica (as 4 visibilidades marcadas). */
    CHECK_INT_EQ(apply(c, "{\"respostas\":{\"areas\":[\"tarefas\"],\"paleta\":\"claro\"}}", &def,
                       &res, &t), QUIZ_OK);
    uint32_t vis_bits = (1u << CF_VISIVEL_TAREFAS) | (1u << CF_VISIVEL_PROJETOS) |
                        (1u << CF_VISIVEL_HAB_CRIAR) | (1u << CF_VISIVEL_HAB_PERDER);
    CHECK_INT_EQ(t, vis_bits);
    CHECK(res.visivel[AREA_TAREFAS] && !res.visivel[AREA_PROJETOS]);
    config_clear(&res);

    /* Campos não tocados mantêm a partida (fonte, hábitos, quiz_*). */
    user_config start;
    CHECK_INT_EQ(config_copy(&def, &start), 0);
    start.fonte = 1;
    start.habitos = malloc(sizeof *start.habitos);
    memcpy(start.habitos[0].id, "0123456789abcdef", 17);
    start.habitos[0].vis = VIEW_LINHA_TEMPO;
    start.n_habitos = 1;
    start.quiz_concluido = true;
    json_free(start.quiz_respostas);
    start.quiz_respostas = json_parse("{\"areas\":[\"projetos\"]}", 22, NULL, NULL);
    CHECK_INT_EQ(apply(c, "{\"respostas\":{\"areas\":[\"habitos_criar\"],\"paleta\":\"escuro\","
                          "\"densidade\":\"espacada\"}}", &start, &res, &t), QUIZ_OK);
    CHECK_INT_EQ(res.fonte, 1);
    CHECK_INT_EQ(res.n_habitos, 1);
    CHECK(res.n_habitos == 1 && res.habitos[0].vis == VIEW_LINHA_TEMPO);
    CHECK(res.quiz_concluido);
    char *qr = ser(res.quiz_respostas);
    CHECK_STR_EQ(qr, "{\"areas\":[\"projetos\"]}");
    free(qr);
    CHECK_INT_EQ(res.ordem[0], AREA_HABITOS_CRIAR);
    CHECK_INT_EQ(res.densidade, DENS_ESPACADA);
    CHECK(!(t & (1u << CF_FONTE)));
    config_clear(&res);

    /* Determinismo (SC-004): 100 aplicações com ordens de envio embaralhadas. */
    unsigned seed = 42;
    char *first = NULL;
    for (int i = 0; i < 100; i++) {
        const char *keys[3] = {"areas", "paleta", "densidade"};
        const char *opts[3] = {"\"habitos_perder\"", "\"projetos\"", "\"habitos_criar\""};
        shuffle(keys, 3, &seed);
        shuffle(opts, 3, &seed);
        char body[512] = "{\"respostas\":{";
        for (int k = 0; k < 3; k++) {
            if (k) strcat(body, ",");
            if (strcmp(keys[k], "areas") == 0) {
                char tmp[160];
                snprintf(tmp, sizeof tmp, "\"areas\":[%s,%s,%s]", opts[0], opts[1], opts[2]);
                strcat(body, tmp);
            } else if (strcmp(keys[k], "paleta") == 0) {
                strcat(body, (lcg(&seed) & 1) ? "\"paleta\":\"escuro\"" : "\"paleta\":[\"escuro\"]");
            } else {
                strcat(body, "\"densidade\":\"espacada\"");
            }
        }
        strcat(body, "}}");
        quiz_answers a;
        char p[64];
        CHECK_INT_EQ(parse(c, body, &a, p, sizeof p), QUIZ_OK);
        CHECK_INT_EQ(quiz_apply(c, &a, &start, &res, &t), QUIZ_OK);
        json_free(res.quiz_respostas);
        res.quiz_respostas = quiz_answers_to_json(c, &a);
        json_value *doc = config_to_json(c, &res);
        char *s = ser(doc);
        json_free(doc);
        config_clear(&res);
        if (first == NULL) {
            first = s;
        } else {
            CHECK_STR_EQ(s, first);
            free(s);
        }
    }
    free(first);
    config_clear(&start);
    config_clear(&def);

    /* Nenhuma regra aplicável → igual à partida, touched == 0. */
    CHECK_INT_EQ(cf_write(dir, "quiz_rules.json",
                          "{\"v\":1,\"regras\":[{\"se\":[{\"pergunta\":\"densidade\","
                          "\"opcao\":\"espacada\"}],\"definir\":{\"tema.densidade\":\"espacada\"}}]}"),
                 0);
    content *c2 = load(dir);
    CHECK(c2 != NULL);
    if (c2 != NULL) {
        CHECK_INT_EQ(config_default(c2, &def), 0);
        CHECK_INT_EQ(apply(c2, "{\"respostas\":{\"areas\":[\"tarefas\"],\"paleta\":\"claro\"}}",
                           &def, &res, &t), QUIZ_OK);
        CHECK_INT_EQ(t, 0);
        json_value *d1 = config_to_json(c2, &def), *d2 = config_to_json(c2, &res);
        char *s1 = ser(d1), *s2 = ser(d2);
        CHECK_STR_EQ(s2, s1);
        free(s1);
        free(s2);
        json_free(d1);
        json_free(d2);
        config_clear(&res);
        config_clear(&def);
    }
    content_free(c2);

    /* Resultado sem área visível → QUIZ_ERR_INVALID_RESULT. */
    CHECK_INT_EQ(cf_write(dir, "quiz_rules.json",
                          "{\"v\":1,\"regras\":[{\"se\":[],\"definir\":{"
                          "\"area_visivel.tarefas\":false,\"area_visivel.projetos\":false,"
                          "\"area_visivel.habitos_criar\":false,"
                          "\"area_visivel.habitos_perder\":false}}]}"), 0);
    c2 = load(dir);
    CHECK(c2 != NULL);
    if (c2 != NULL) {
        CHECK_INT_EQ(config_default(c2, &def), 0);
        CHECK_INT_EQ(apply(c2, "{\"respostas\":{\"areas\":[\"tarefas\"],\"paleta\":\"claro\"}}",
                           &def, &res, &t), QUIZ_ERR_INVALID_RESULT);
        CHECK(res.quiz_respostas == NULL && res.habitos == NULL);
        config_clear(&def);
    }
    content_free(c2);
    content_free(c);
    cf_free(dir);
}

static char *overwrites(const content *c, const char *text, const user_config *start, bool had) {
    user_config res;
    uint32_t t;
    if (apply(c, text, start, &res, &t) != QUIZ_OK) return NULL;
    json_value *o = quiz_overwrites(c, start, &res, t, had);
    char *s = ser(o);
    json_free(o);
    config_clear(&res);
    return s;
}

SUITE(quiz_overwrites) {
    char *dir = cf_dir_new();
    content *c = dir ? load(dir) : NULL;
    CHECK(c != NULL);
    if (c == NULL) {
        cf_free(dir);
        return;
    }
    user_config def;
    CHECK_INT_EQ(config_default(c, &def), 0);
    const char *ALL4 = "{\"respostas\":{\"areas\":[\"tarefas\",\"projetos\",\"habitos_criar\","
                       "\"habitos_perder\"],\"paleta\":\"claro\"}}";
    const char *MIX = "{\"respostas\":{\"areas\":[\"projetos\",\"habitos_criar\"],"
                      "\"paleta\":\"escuro\",\"densidade\":\"espacada\"}}";

    /* Sem config gravada → []. */
    char *s = overwrites(c, MIX, &def, false);
    CHECK_STR_EQ(s, "[]");
    free(s);

    /* Campos tocados com o mesmo valor não aparecem: as 4 visibilidades são escritas (regra
     * sem condição + uma por área) mas terminam iguais; só ordem_areas (regra 7) muda. */
    s = overwrites(c, ALL4, &def, true);
    CHECK_STR_EQ(s, "[{\"campo\":\"ordem_areas\",\"de\":[\"tarefas\",\"projetos\","
                    "\"habitos_criar\",\"habitos_perder\"],\"para\":[\"habitos_criar\","
                    "\"tarefas\",\"projetos\",\"habitos_perder\"]}]");
    free(s);

    /* Valores diferentes, em ordem canônica (ordem_areas é tocada pela última regra, mas vem
     * primeiro); tema.paleta tocada duas vezes volta a "claro" e não aparece. */
    s = overwrites(c, MIX, &def, true);
    CHECK_STR_EQ(s,
                 "[{\"campo\":\"ordem_areas\",\"de\":[\"tarefas\",\"projetos\",\"habitos_criar\","
                 "\"habitos_perder\"],\"para\":[\"habitos_criar\",\"tarefas\",\"projetos\","
                 "\"habitos_perder\"]},"
                 "{\"campo\":\"area_visivel.tarefas\",\"de\":true,\"para\":false},"
                 "{\"campo\":\"area_visivel.habitos_perder\",\"de\":true,\"para\":false},"
                 "{\"campo\":\"visualizacao.habitos_criar\",\"de\":\"lista\",\"para\":\"calendario\"},"
                 "{\"campo\":\"tema.densidade\",\"de\":\"compacta\",\"para\":\"espacada\"}]");
    free(s);

    /* Personalização não tocada (fonte) nunca aparece; paleta trocada aparece. */
    user_config start;
    CHECK_INT_EQ(config_copy(&def, &start), 0);
    start.fonte = 1;
    s = overwrites(c, "{\"respostas\":{\"areas\":[\"tarefas\",\"projetos\",\"habitos_criar\","
                      "\"habitos_perder\"],\"paleta\":\"escuro\"}}", &start, true);
    CHECK(s != NULL && strstr(s, "tema.fonte") == NULL);
    CHECK(s != NULL && strstr(s, "{\"campo\":\"tema.paleta\",\"de\":\"claro\",\"para\":\"claro\"}") == NULL);
    free(s);
    s = overwrites(c, "{\"respostas\":{\"areas\":[\"tarefas\"],\"paleta\":\"escuro\"}}", &start,
                   true);
    CHECK(s != NULL && strstr(s, "{\"campo\":\"tema.paleta\",\"de\":\"claro\",\"para\":\"escuro\"}"));
    CHECK(s != NULL && strstr(s, "tema.fonte") == NULL);
    free(s);
    config_clear(&start);
    config_clear(&def);
    content_free(c);
    cf_free(dir);
}
