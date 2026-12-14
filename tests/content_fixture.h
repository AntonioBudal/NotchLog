/*
 * content_fixture.h — pasta content/ mínima e válida em tmp/ para os testes da 003.
 *
 * Conteúdo do fixture (contracts/files.md):
 * - strings.json com todos os textos referenciados;
 * - themes.json: temas "claro" e "escuro", fontes "sistema" e "mono", densidades, padrão
 *   claro/sistema/compacta;
 * - presets.json: só "personalizado";
 * - quiz.json: "areas" (multipla, min 1, max 4: tarefas, projetos, habitos_criar,
 *   habitos_perder), "paleta" (unica obrigatória: claro, escuro) e "densidade" (unica
 *   opcional: compacta, espacada);
 * - quiz_rules.json (índices 0-based):
 *     0  sem condição: as 4 áreas invisíveis
 *     1–4 areas=<área> → area_visivel.<área> = true
 *     5  paleta=escuro → tema.paleta = escuro, visualizacao.habitos_criar = calendario
 *     6  paleta=escuro E areas=projetos → tema.paleta = claro   (mesmo campo da regra 5)
 *     7  areas=habitos_criar → ordem_areas = habitos_criar, tarefas, projetos, habitos_perder
 *     8  densidade=espacada → tema.densidade = espacada
 *   Nenhuma regra toca tema.fonte (para testar preservação).
 *
 * Posse: cf_dir_new devolve um caminho alocado; cf_free apaga a árvore e libera o caminho.
 * Funções reentrantes; uso típico só na thread principal.
 */
#ifndef NOTCHLOG_TESTS_CONTENT_FIXTURE_H
#define NOTCHLOG_TESTS_CONTENT_FIXTURE_H

#include <stddef.h>

extern const char CF_STRINGS[];
extern const char CF_THEMES[];
extern const char CF_PRESETS[];
extern const char CF_QUIZ[];
extern const char CF_RULES[];

/* Cria tmp/content-XXXXXX com os 5 arquivos válidos. Caminho (posse do chamador → cf_free) ou
 * NULL em falha. */
char *cf_dir_new(void);

/* Substitui dir/arquivo por texto. 0 ou −1. */
int cf_write(const char *dir, const char *arquivo, const char *texto);

/* Grava dir/arquivo = base com a PRIMEIRA ocorrência de from trocada por to. −1 se from não
 * ocorre em base ou em falha de E/S. */
int cf_write_replaced(const char *dir, const char *arquivo, const char *base, const char *from,
                      const char *to);

/* Remove dir/arquivo. 0 ou −1. */
int cf_remove(const char *dir, const char *arquivo);

/* Regrava os 5 arquivos válidos (desfaz variantes). 0 ou −1. */
int cf_reset(const char *dir);

/* Apaga a árvore (recusa caminhos fora de tmp/) e libera dir. NULL é ignorado. */
void cf_free(char *dir);

#endif
