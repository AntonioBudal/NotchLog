/*
 * content_fixture.c — pasta content/ mínima em tmp/. Contratos em content_fixture.h.
 */
#include "content_fixture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "fixtures.h"

#define TOKENS_CLARO                                                                       \
    "\"--bg\":\"#f7f7f5\",\"--surface\":\"#ffffff\",\"--text\":\"#1f2328\","              \
    "\"--muted\":\"#6b7078\",\"--border\":\"#d9dbde\",\"--accent\":\"#4a6a8a\","          \
    "\"--cal-0\":\"#ececea\",\"--cal-1\":\"#c9d3dc\",\"--cal-2\":\"#a2b4c4\","            \
    "\"--cal-3\":\"#768fa7\",\"--cal-4\":\"#4a6a8a\","                                    \
    "\"--font-body\":\"system-ui, \\\"Segoe UI\\\", sans-serif\","                       \
    "\"--font-mono\":\"ui-monospace, monospace\""
#define TOKENS_ESCURO                                                                      \
    "\"--bg\":\"#1b1d20\",\"--surface\":\"#24272b\",\"--text\":\"#e4e6e9\","              \
    "\"--muted\":\"#9aa0a8\",\"--border\":\"#3a3e44\",\"--accent\":\"#8aa4bd\","          \
    "\"--cal-0\":\"#2a2d31\",\"--cal-1\":\"#3c4a57\",\"--cal-2\":\"#50667a\","            \
    "\"--cal-3\":\"#6b859e\",\"--cal-4\":\"#8aa4bd\","                                    \
    "\"--font-body\":\"system-ui, sans-serif\",\"--font-mono\":\"monospace\""

const char CF_STRINGS[] =
    "{\"v\":1,\"textos\":{"
    "\"app.nome\":\"Notchlog\","
    "\"area.tarefas\":\"Tarefas\",\"area.projetos\":\"Projetos\","
    "\"area.habitos_criar\":\"Hábitos a criar\",\"area.habitos_perder\":\"Hábitos a perder\","
    "\"tema.claro\":\"Claro\",\"tema.escuro\":\"Escuro\","
    "\"fonte.sistema\":\"Sistema\",\"fonte.mono\":\"Mono\","
    "\"densidade.compacta\":\"Compacta\",\"densidade.espacada\":\"Espaçada\","
    "\"preset.personalizado\":\"Personalizado\","
    "\"quiz.areas\":\"O que acompanhar?\",\"quiz.paleta\":\"Paleta\","
    "\"quiz.densidade\":\"Densidade\"}}";

const char CF_THEMES[] =
    "{\"v\":1,"
    "\"temas\":["
    "{\"id\":\"claro\",\"texto\":\"tema.claro\",\"tokens\":{" TOKENS_CLARO "}},"
    "{\"id\":\"escuro\",\"texto\":\"tema.escuro\",\"tokens\":{" TOKENS_ESCURO "}}],"
    "\"fontes\":["
    "{\"id\":\"sistema\",\"texto\":\"fonte.sistema\",\"tokens\":{"
    "\"--font-body\":\"system-ui, sans-serif\",\"--font-mono\":\"monospace\"}},"
    "{\"id\":\"mono\",\"texto\":\"fonte.mono\",\"tokens\":{"
    "\"--font-body\":\"monospace\",\"--font-mono\":\"monospace\"}}],"
    "\"densidades\":{\"compacta\":\"densidade.compacta\",\"espacada\":\"densidade.espacada\"},"
    "\"padrao\":{\"paleta\":\"claro\",\"fonte\":\"sistema\",\"densidade\":\"compacta\"}}";

const char CF_PRESETS[] =
    "{\"v\":1,\"presets\":[{\"id\":\"personalizado\",\"texto\":\"preset.personalizado\"}]}";

const char CF_QUIZ[] =
    "{\"v\":1,\"perguntas\":["
    "{\"id\":\"areas\",\"tipo\":\"multipla\",\"obrigatoria\":true,\"min\":1,\"max\":4,"
    "\"texto\":\"quiz.areas\",\"opcoes\":["
    "{\"id\":\"tarefas\",\"texto\":\"area.tarefas\"},"
    "{\"id\":\"projetos\",\"texto\":\"area.projetos\"},"
    "{\"id\":\"habitos_criar\",\"texto\":\"area.habitos_criar\"},"
    "{\"id\":\"habitos_perder\",\"texto\":\"area.habitos_perder\"}]},"
    "{\"id\":\"paleta\",\"tipo\":\"unica\",\"obrigatoria\":true,\"texto\":\"quiz.paleta\","
    "\"opcoes\":[{\"id\":\"claro\",\"texto\":\"tema.claro\"},"
    "{\"id\":\"escuro\",\"texto\":\"tema.escuro\"}]},"
    "{\"id\":\"densidade\",\"tipo\":\"unica\",\"obrigatoria\":false,"
    "\"texto\":\"quiz.densidade\",\"opcoes\":["
    "{\"id\":\"compacta\",\"texto\":\"densidade.compacta\"},"
    "{\"id\":\"espacada\",\"texto\":\"densidade.espacada\"}]}]}";

const char CF_RULES[] =
    "{\"v\":1,\"regras\":["
    "{\"se\":[],\"definir\":{\"area_visivel.tarefas\":false,\"area_visivel.projetos\":false,"
    "\"area_visivel.habitos_criar\":false,\"area_visivel.habitos_perder\":false}},"
    "{\"se\":[{\"pergunta\":\"areas\",\"opcao\":\"tarefas\"}],"
    "\"definir\":{\"area_visivel.tarefas\":true}},"
    "{\"se\":[{\"pergunta\":\"areas\",\"opcao\":\"projetos\"}],"
    "\"definir\":{\"area_visivel.projetos\":true}},"
    "{\"se\":[{\"pergunta\":\"areas\",\"opcao\":\"habitos_criar\"}],"
    "\"definir\":{\"area_visivel.habitos_criar\":true}},"
    "{\"se\":[{\"pergunta\":\"areas\",\"opcao\":\"habitos_perder\"}],"
    "\"definir\":{\"area_visivel.habitos_perder\":true}},"
    "{\"se\":[{\"pergunta\":\"paleta\",\"opcao\":\"escuro\"}],"
    "\"definir\":{\"tema.paleta\":\"escuro\",\"visualizacao.habitos_criar\":\"calendario\"}},"
    "{\"se\":[{\"pergunta\":\"paleta\",\"opcao\":\"escuro\"},"
    "{\"pergunta\":\"areas\",\"opcao\":\"projetos\"}],"
    "\"definir\":{\"tema.paleta\":\"claro\"}},"
    "{\"se\":[{\"pergunta\":\"areas\",\"opcao\":\"habitos_criar\"}],"
    "\"definir\":{\"ordem_areas\":[\"habitos_criar\",\"tarefas\",\"projetos\","
    "\"habitos_perder\"]}},"
    "{\"se\":[{\"pergunta\":\"densidade\",\"opcao\":\"espacada\"}],"
    "\"definir\":{\"tema.densidade\":\"espacada\"}}]}";

int cf_write(const char *dir, const char *arquivo, const char *texto) {
    char path[256];
    snprintf(path, sizeof path, "%s/%s", dir, arquivo);
    return fx_write_file(path, texto, strlen(texto));
}

int cf_write_replaced(const char *dir, const char *arquivo, const char *base, const char *from,
                      const char *to) {
    const char *at = strstr(base, from);
    if (at == NULL) {
        fprintf(stderr, "cf_write_replaced: \"%s\" não encontrado em %s\n", from, arquivo);
        return -1;
    }
    size_t pre = (size_t)(at - base), fl = strlen(from), tl = strlen(to);
    size_t total = strlen(base) - fl + tl;
    char *buf = malloc(total + 1);
    if (buf == NULL) return -1;
    memcpy(buf, base, pre);
    memcpy(buf + pre, to, tl);
    strcpy(buf + pre + tl, at + fl);
    int rc = cf_write(dir, arquivo, buf);
    free(buf);
    return rc;
}

int cf_remove(const char *dir, const char *arquivo) {
    char path[256];
    snprintf(path, sizeof path, "%s/%s", dir, arquivo);
    return unlink(path);
}

int cf_reset(const char *dir) {
    if (cf_write(dir, "strings.json", CF_STRINGS) != 0 ||
        cf_write(dir, "themes.json", CF_THEMES) != 0 ||
        cf_write(dir, "presets.json", CF_PRESETS) != 0 || cf_write(dir, "quiz.json", CF_QUIZ) != 0 ||
        cf_write(dir, "quiz_rules.json", CF_RULES) != 0)
        return -1;
    return 0;
}

char *cf_dir_new(void) {
    char *dir = strdup("tmp/content-XXXXXX");
    if (dir == NULL) return NULL;
    if (mkdtemp(dir) == NULL) {
        free(dir);
        return NULL;
    }
    if (cf_reset(dir) != 0) {
        cf_free(dir);
        return NULL;
    }
    return dir;
}

void cf_free(char *dir) {
    if (dir == NULL) return;
    fx_rm_tree(dir);
    free(dir);
}
