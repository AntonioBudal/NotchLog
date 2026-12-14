/*
 * test_content.c — carregamento e validação de content/ (US1): fixture válido e consultas
 * (content_load), tokens e valores de tema (content_themes), quiz e regras, referências de
 * texto, presets e o content/ real do repositório (content_quiz_rules).
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "content.h"
#include "content_fixture.h"
#include "harness.h"

static const char *const FILES[] = {"strings.json", "themes.json", "presets.json", "quiz.json",
                                    "quiz_rules.json"};
static const char *const BASES[] = {CF_STRINGS, CF_THEMES, CF_PRESETS, CF_QUIZ, CF_RULES};

/* Carrega dir esperando falha; confere que a mensagem cita o arquivo e cada trecho de
 * needles (NULL-terminado). Restaura o fixture depois. */
static void expect_fail_at(const char *dir, const char *file, int line, const char *arquivo,
                           const char *const *needles) {
    content *c = NULL;
    char err[512] = "";
    int rc = content_load(dir, &c, err, sizeof err);
    harness_checks++;
    if (rc != -1 || c != NULL) {
        harness_fail(file, line, "content_load deveria falhar");
        content_free(c);
    }
    char want[128];
    snprintf(want, sizeof want, "%s/%s: ", dir, arquivo);
    harness_checks++;
    if (strstr(err, want) == NULL) harness_fail_str(file, line, "mensagem cita o arquivo", err, want);
    for (size_t i = 0; needles && needles[i]; i++) {
        harness_checks++;
        if (strstr(err, needles[i]) == NULL)
            harness_fail_str(file, line, "mensagem cita o item", err, needles[i]);
    }
    cf_reset(dir);
}

#define NEEDLES(...) ((const char *const[]){__VA_ARGS__, NULL})
#define EXPECT_FAIL(dir, arquivo, ...) expect_fail_at(dir, __FILE__, __LINE__, arquivo, NEEDLES(__VA_ARGS__))

/* Variante: troca a primeira ocorrência de from por to no arquivo e espera falha. */
#define VARIANT(dir, arquivo, base, from, to, ...)                                        \
    do {                                                                                  \
        CHECK_INT_EQ(cf_write_replaced(dir, arquivo, base, from, to), 0);                 \
        EXPECT_FAIL(dir, arquivo, __VA_ARGS__);                                           \
    } while (0)

SUITE(content_load) {
    char *dir = cf_dir_new();
    CHECK(dir != NULL);
    if (dir == NULL) return;

    content *c = NULL;
    char err[512] = "";
    CHECK_INT_EQ(content_load(dir, &c, err, sizeof err), 0);
    if (c == NULL) {
        fprintf(stderr, "  erro: %s\n", err);
        cf_free(dir);
        return;
    }
    CHECK_INT_EQ(content_theme_count(c), 2);
    CHECK_STR_EQ(content_theme_id(c, 1), "escuro");
    CHECK(content_theme_id(c, 2) == NULL);
    CHECK_INT_EQ(content_theme_find(c, "escuro", 6), 1);
    CHECK_INT_EQ(content_theme_find(c, "verde", 5), -1);
    CHECK_INT_EQ(content_font_count(c), 2);
    CHECK_INT_EQ(content_font_find(c, "mono", 4), 1);
    int p = -1, f = -1;
    densidade_id d = DENS_ESPACADA;
    content_defaults(c, &p, &f, &d);
    CHECK_INT_EQ(p, 0);
    CHECK_INT_EQ(f, 0);
    CHECK_INT_EQ(d, DENS_COMPACTA);
    CHECK_INT_EQ(content_question_count(c), 3);
    CHECK_STR_EQ(content_question_id(c, 0), "areas");
    CHECK_INT_EQ(content_question_type(c, 0), QUIZ_MULTIPLA);
    CHECK_INT_EQ(content_question_type(c, 1), QUIZ_UNICA);
    CHECK(content_question_required(c, 1));
    CHECK(!content_question_required(c, 2));
    unsigned mn = 9, mx = 9;
    content_question_limits(c, 0, &mn, &mx);
    CHECK_INT_EQ(mn, 1);
    CHECK_INT_EQ(mx, 4);
    content_question_limits(c, 2, &mn, &mx);
    CHECK_INT_EQ(mn, 0);
    CHECK_INT_EQ(mx, 1);
    CHECK_INT_EQ(content_option_count(c, 0), 4);
    CHECK_STR_EQ(content_option_id(c, 0, 3), "habitos_perder");
    CHECK_INT_EQ(content_question_find(c, "paleta", 6), 1);
    CHECK_INT_EQ(content_option_find(c, 1, "escuro", 6), 1);
    CHECK_INT_EQ(content_option_find(c, 1, "talvez", 6), -1);
    CHECK_INT_EQ(content_rule_count(c), 9);
    const content_rule *r = content_rule_at(c, 6);
    CHECK(r != NULL);
    if (r != NULL) {
        CHECK_INT_EQ(r->n_se, 2);
        CHECK_INT_EQ(r->n_definir, 1);
        CHECK_INT_EQ(r->definir[0].campo, CF_PALETA);
        CHECK_INT_EQ(r->definir[0].valor, 0);
    }
    r = content_rule_at(c, 7);
    if (r != NULL) {
        CHECK_INT_EQ(r->definir[0].campo, CF_ORDEM_AREAS);
        CHECK_INT_EQ(r->definir[0].ordem[0], AREA_HABITOS_CRIAR);
        CHECK_INT_EQ(r->definir[0].ordem[3], AREA_HABITOS_PERDER);
    }
    CHECK(content_rule_at(c, 9) == NULL);
    CHECK_STR_EQ(content_text(c, "tema.escuro"), "Escuro");
    size_t len = 0;
    const char *qj = content_json(c, CONTENT_JSON_QUIZ, &len);
    CHECK(qj != NULL && len == strlen(qj));
    CHECK(qj != NULL && strstr(qj, "\"texto\":\"O que acompanhar?\"") != NULL);
    CHECK(qj != NULL && strstr(qj, "regras") == NULL);
    content_free(c);

    /* Cada arquivo: ausente, vazio, JSON inválido, > 256 KiB, sem "v", "v":2, chave extra. */
    char *big = malloc(CONTENT_FILE_MAX + 2);
    memset(big, ' ', CONTENT_FILE_MAX + 1);
    big[0] = '{';
    big[CONTENT_FILE_MAX] = '}';
    big[CONTENT_FILE_MAX + 1] = '\0';
    for (size_t i = 0; i < 5; i++) {
        const char *fn = FILES[i], *base = BASES[i];
        CHECK_INT_EQ(cf_remove(dir, fn), 0);
        errno = 0;
        EXPECT_FAIL(dir, fn, "ausente");
        CHECK_INT_EQ(cf_write(dir, fn, ""), 0);
        EXPECT_FAIL(dir, fn, "vazio");
        CHECK_INT_EQ(cf_write(dir, fn, "{\"v\":1,"), 0);
        EXPECT_FAIL(dir, fn, "JSON inválido");
        CHECK_INT_EQ(cf_write(dir, fn, big), 0);
        EXPECT_FAIL(dir, fn, "256 KiB");
        VARIANT(dir, fn, base, "{\"v\":1,", "{", "\"v\"");
        VARIANT(dir, fn, base, "{\"v\":1,", "{\"v\":2,", "versão");
        VARIANT(dir, fn, base, "{\"v\":1,", "{\"v\":1,\"extra\":0,", "chave desconhecida \"extra\"");
    }
    free(big);

    /* errno documentado. */
    cf_remove(dir, "quiz.json");
    content *c2 = NULL;
    errno = 0;
    CHECK_INT_EQ(content_load(dir, &c2, NULL, 0), -1);
    CHECK_INT_EQ(errno, ENOENT);
    cf_reset(dir);
    CHECK_INT_EQ(cf_write_replaced(dir, "themes.json", CF_THEMES, "--bg", "--sombra"), 0);
    errno = 0;
    CHECK_INT_EQ(content_load(dir, &c2, NULL, 0), -1);
    CHECK_INT_EQ(errno, EINVAL);
    cf_free(dir);
}

SUITE(content_themes) {
    char *dir = cf_dir_new();
    CHECK(dir != NULL);
    if (dir == NULL) return;
    const char *T = "themes.json";

    /* Tokens proibidos, faltantes e extras (SC-002: ≥ 3 variantes de token proibido). */
    VARIANT(dir, T, CF_THEMES, "\"--bg\":\"#f7f7f5\"", "\"--sombra\":\"#000\"", "tema \"claro\"",
            "token não permitido \"--sombra\"");
    VARIANT(dir, T, CF_THEMES, "\"--accent\":\"#4a6a8a\",", "\"--glow\":\"#fff\",", "tema \"claro\"",
            "token não permitido \"--glow\"");
    VARIANT(dir, T, CF_THEMES, "\"--bg\":\"#1b1d20\",", "\"--bg\":\"#1b1d20\",\"--shadow\":\"none\",",
            "tema \"escuro\"", "token não permitido \"--shadow\"");
    VARIANT(dir, T, CF_THEMES, "\"--accent\":\"#4a6a8a\",", "", "tema \"claro\"",
            "token faltante \"--accent\"");
    VARIANT(dir, T, CF_THEMES, "\"--font-body\":\"monospace\",",
            "\"--font-body\":\"monospace\",\"--bg\":\"#000\",", "fonte \"mono\"",
            "token não permitido \"--bg\"");
    VARIANT(dir, T, CF_THEMES, "\"--font-body\":\"monospace\",\"--font-mono\":\"monospace\"}",
            "\"--font-body\":\"monospace\"}", "fonte \"mono\"", "token faltante \"--font-mono\"");

    /* Valores perigosos, um por caso. */
    static const char *const bad[] = {
        "#fff;color:red", "#fff}", "{x", "<b>", "a>b", "a\\\\b", "red:1", "a /* b",
        "url(x)", "URL(x)", "@import x", "\\\"abc", "'abc", "", "expression(1)",
        "\\u00e9", "image(x)"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        char to[64];
        snprintf(to, sizeof to, "\"--accent\":\"%s\"", bad[i]);
        VARIANT(dir, T, CF_THEMES, "\"--accent\":\"#4a6a8a\"", to, "tema \"claro\"",
                "valor inválido em \"--accent\"");
    }
    char long_val[160] = "\"--accent\":\"";
    size_t o = strlen(long_val);
    for (int i = 0; i < 129; i++) long_val[o++] = 'a';
    long_val[o++] = '"';
    long_val[o] = '\0';
    VARIANT(dir, T, CF_THEMES, "\"--accent\":\"#4a6a8a\"", long_val, "valor inválido em \"--accent\"");
    VARIANT(dir, T, CF_THEMES, "\"--accent\":\"#4a6a8a\"", "\"--accent\":1",
            "valor inválido em \"--accent\"");

    /* Valores aceitos. */
    static const char *const good[] = {"#1f2328", "rgb(10, 20, 30)",
                                       "system-ui, \\\"Segoe UI\\\", sans-serif",
                                       "rgb(10 20 30 / 50%)", "'Iosevka Term', monospace"};
    for (size_t i = 0; i < sizeof good / sizeof good[0]; i++) {
        char to[96];
        snprintf(to, sizeof to, "\"--accent\":\"%s\"", good[i]);
        CHECK_INT_EQ(cf_write_replaced(dir, T, CF_THEMES, "\"--accent\":\"#4a6a8a\"", to), 0);
        content *c = NULL;
        char err[512] = "";
        CHECK_INT_EQ(content_load(dir, &c, err, sizeof err), 0);
        if (c == NULL) fprintf(stderr, "  valor %s recusado: %s\n", good[i], err);
        content_free(c);
        cf_reset(dir);
    }

    /* Ids. */
    VARIANT(dir, T, CF_THEMES, "\"id\":\"escuro\"", "\"id\":\"claro\"", "tema \"claro\"",
            "id duplicado");
    VARIANT(dir, T, CF_THEMES, "\"id\":\"mono\"", "\"id\":\"sistema\"", "fonte \"sistema\"",
            "id duplicado");
    VARIANT(dir, T, CF_THEMES, "\"id\":\"escuro\"", "\"id\":\"Escuro\"", "tema 1", "id inválido");
    VARIANT(dir, T, CF_THEMES, "\"id\":\"escuro\"",
            "\"id\":\"a123456789012345678901234567890123\"", "id inválido");
    VARIANT(dir, T, CF_THEMES, "\"id\":\"mono\"", "\"id\":\"mo no\"", "fonte 1", "id inválido");

    /* Densidades e padrão. */
    VARIANT(dir, T, CF_THEMES, ",\"espacada\":\"densidade.espacada\"", "", "densidades",
            "falta \"espacada\"");
    VARIANT(dir, T, CF_THEMES, "\"espacada\":\"densidade.espacada\"",
            "\"espacada\":\"densidade.espacada\",\"media\":\"densidade.compacta\"", "densidades",
            "chave desconhecida \"media\"");
    VARIANT(dir, T, CF_THEMES, "\"paleta\":\"claro\"", "\"paleta\":\"sepia\"", "padrao",
            "paleta desconhecida \"sepia\"");
    VARIANT(dir, T, CF_THEMES, "\"fonte\":\"sistema\",", "\"fonte\":\"comic\",", "padrao",
            "fonte desconhecida \"comic\"");
    VARIANT(dir, T, CF_THEMES, "\"densidade\":\"compacta\"}", "\"densidade\":\"media\"}",
            "padrao", "densidade desconhecida \"media\"");
    cf_free(dir);
}

SUITE(content_quiz_rules) {
    char *dir = cf_dir_new();
    CHECK(dir != NULL);
    if (dir == NULL) return;
    const char *Q = "quiz.json", *R = "quiz_rules.json", *S = "strings.json", *T = "themes.json",
               *P = "presets.json";

    /* Perguntas. */
    VARIANT(dir, Q, CF_QUIZ, "\"tipo\":\"unica\"", "\"tipo\":\"talvez\"", "pergunta \"paleta\"",
            "tipo inválido");
    VARIANT(dir, Q, CF_QUIZ, "\"tipo\":\"unica\",\"obrigatoria\":true,",
            "\"tipo\":\"unica\",\"obrigatoria\":true,\"min\":1,\"max\":1,", "pergunta \"paleta\"",
            "\"min\"/\"max\"");
    VARIANT(dir, Q, CF_QUIZ, ",\"max\":4", "", "pergunta \"areas\"", "falta \"max\"");
    VARIANT(dir, Q, CF_QUIZ, "\"min\":1,\"max\":4", "\"min\":3,\"max\":2", "pergunta \"areas\"",
            "\"min\" maior que \"max\"");
    VARIANT(dir, Q, CF_QUIZ, "\"max\":4", "\"max\":5", "pergunta \"areas\"",
            "maior que o número de opções");
    VARIANT(dir, Q, CF_QUIZ, "\"min\":1", "\"min\":0", "pergunta \"areas\"",
            "obrigatória exige \"min\"");
    VARIANT(dir, Q, CF_QUIZ, "\"opcoes\":[{\"id\":\"claro\",\"texto\":\"tema.claro\"},",
            "\"opcoes\":[", "pergunta \"paleta\"", "quantidade de opções");
    VARIANT(dir, Q, CF_QUIZ, "{\"id\":\"escuro\",\"texto\":\"tema.escuro\"}",
            "{\"id\":\"claro\",\"texto\":\"tema.escuro\"}", "opção \"claro\"", "opção duplicada");
    VARIANT(dir, Q, CF_QUIZ, "\"id\":\"densidade\"", "\"id\":\"paleta\"", "pergunta \"paleta\"",
            "id duplicado");
    VARIANT(dir, Q, CF_QUIZ, "\"obrigatoria\":true,\"texto\":\"quiz.paleta\"",
            "\"obrigatoria\":true,\"texto\":\"quiz.paleta\",\"ajuda\":\"x\"", "pergunta \"paleta\"",
            "chave desconhecida \"ajuda\"");

    /* Regras (a mensagem cita quiz_rules.json e o índice). */
    VARIANT(dir, R, CF_RULES, "{\"pergunta\":\"paleta\",\"opcao\":\"escuro\"}],\"definir\":{\"tema.paleta\":\"escuro\"",
            "{\"pergunta\":\"cor\",\"opcao\":\"escuro\"}],\"definir\":{\"tema.paleta\":\"escuro\"",
            "regra 5", "pergunta desconhecida \"cor\"");
    VARIANT(dir, R, CF_RULES, "\"opcao\":\"espacada\"", "\"opcao\":\"talvez\"", "regra 8",
            "opção desconhecida \"talvez\" na pergunta \"densidade\"");
    VARIANT(dir, R, CF_RULES, "\"tema.densidade\":\"espacada\"", "\"tema.cor\":\"espacada\"",
            "regra 8", "campo desconhecido \"tema.cor\"");
    VARIANT(dir, R, CF_RULES, "\"area_visivel.tarefas\":true", "\"area_visivel.tarefas\":\"sim\"",
            "regra 1", "booleano");
    VARIANT(dir, R, CF_RULES, "\"tema.densidade\":\"espacada\"", "\"visualizacao.tarefas\":\"calendario\"",
            "regra 8", "fora do catálogo");
    VARIANT(dir, R, CF_RULES, "\"habitos_criar\",\"tarefas\",\"projetos\",\"habitos_perder\"",
            "\"habitos_criar\",\"tarefas\",\"tarefas\",\"habitos_perder\"", "regra 7", "sem repetir");
    VARIANT(dir, R, CF_RULES, "\"habitos_criar\",\"tarefas\",\"projetos\",\"habitos_perder\"",
            "\"habitos_criar\",\"tarefas\",\"projetos\"", "regra 7", "4 áreas");
    VARIANT(dir, R, CF_RULES, "{\"tema.paleta\":\"claro\"}", "{\"tema.paleta\":\"sepia\"}",
            "regra 6", "paleta desconhecida \"sepia\"");
    VARIANT(dir, R, CF_RULES, "\"definir\":{\"tema.densidade\":\"espacada\"}", "\"definir\":{}",
            "regra 8", "\"definir\" vazio");
    {
        char se[1024] = "\"se\":[";
        for (int i = 0; i < 9; i++)
            strcat(se, i ? ",{\"pergunta\":\"paleta\",\"opcao\":\"escuro\"}"
                         : "{\"pergunta\":\"paleta\",\"opcao\":\"escuro\"}");
        strcat(se, "]");
        VARIANT(dir, R, CF_RULES, "\"se\":[]", se, "regra 0", "mais de 8 condições");
    }

    /* Referências de texto inexistentes. */
    VARIANT(dir, Q, CF_QUIZ, "\"texto\":\"quiz.paleta\"", "\"texto\":\"quiz.nada\"",
            "pergunta \"paleta\"", "texto desconhecido \"quiz.nada\"");
    VARIANT(dir, Q, CF_QUIZ, "{\"id\":\"escuro\",\"texto\":\"tema.escuro\"}",
            "{\"id\":\"escuro\",\"texto\":\"tema.preto\"}", "opção \"escuro\"",
            "texto desconhecido \"tema.preto\"");
    VARIANT(dir, T, CF_THEMES, "\"texto\":\"tema.escuro\"", "\"texto\":\"tema.preto\"",
            "tema \"escuro\"", "texto desconhecido");
    VARIANT(dir, T, CF_THEMES, "\"texto\":\"fonte.mono\"", "\"texto\":\"fonte.x\"",
            "fonte \"mono\"", "texto desconhecido");
    VARIANT(dir, T, CF_THEMES, "\"compacta\":\"densidade.compacta\"", "\"compacta\":\"densidade.x\"",
            "densidades", "texto desconhecido");
    VARIANT(dir, P, CF_PRESETS, "\"texto\":\"preset.personalizado\"", "\"texto\":\"preset.x\"",
            "preset \"personalizado\"", "texto desconhecido");
    VARIANT(dir, S, CF_STRINGS, "\"app.nome\"", "\"App.Nome\"", "chave inválida");

    /* Presets da v1. */
    VARIANT(dir, P, CF_PRESETS, "\"id\":\"personalizado\"", "\"id\":\"minimo\"", "preset \"minimo\"",
            "personalizado");
    CHECK_INT_EQ(cf_write(dir, P, "{\"v\":1,\"presets\":[]}"), 0);
    EXPECT_FAIL(dir, P, "presets", "personalizado");

    cf_free(dir);

    /* O content/ real do repositório carrega e respostas representativas produzem
     * configurações válidas (o motor é exercitado em test_quiz.c). */
    content *c = NULL;
    char err[512] = "";
    CHECK_INT_EQ(content_load("content", &c, err, sizeof err), 0);
    if (c == NULL) {
        fprintf(stderr, "  content/ real inválido: %s\n", err);
        return;
    }
    CHECK_INT_EQ(content_question_count(c), 5);
    CHECK(content_theme_find(c, "escuro", 6) >= 0);
    CHECK(content_font_find(c, "mono", 4) >= 0);
    CHECK(content_rule_count(c) >= 10);
    size_t len;
    const char *all = content_json(c, CONTENT_JSON_ALL, &len);
    CHECK(all != NULL && strstr(all, "perguntas") == NULL && strstr(all, "regras") == NULL);
    CHECK(all != NULL && strstr(all, "http") == NULL);
    content_free(c);
}
