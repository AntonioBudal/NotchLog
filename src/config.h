/*
 * config.h — configuração de cada usuário (users/<id>/config.json).
 *
 * Responsabilidades: o tipo em memória user_config, o catálogo fixo de visualizações por área
 * (estrutura de produto, Princípio I — não é conteúdo editável), o padrão derivado do conteúdo
 * (FR-013), a conversão JSON ↔ struct com validação ESTRITA para o corpo do PUT e TOLERANTE
 * para a leitura do disco (referência removida do conteúdo → padrão + aviso), e a leitura e
 * gravação atômica via storage.
 *
 * Formato do documento: specs/003-content-quiz-config/contracts/files.md (config.json).
 *
 * Threads: as tabelas fixas e as funções puras são reentrantes. config_load e config_save
 * acessam users/<id>/ e EXIGEM que o chamador segure storage_user_lock(st, id).
 *
 * Posse de memória: user_config possui `habitos` e `quiz_respostas`; libere com config_clear.
 * Funções que devolvem json_value * entregam a posse ao chamador (json_free).
 */
#ifndef NOTCHLOG_CONFIG_H
#define NOTCHLOG_CONFIG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "content.h"
#include "json.h"
#include "storage.h"

#define CONFIG_HABITS_MAX 1024
#define CONFIG_VIEW_MAX 3

typedef enum { VIEW_LISTA, VIEW_CALENDARIO, VIEW_LINHA_TEMPO, VIEW_COUNT } view_id;

/* Os 12 campos endereçáveis pelo quiz, na ordem canônica (data-model.md). */
typedef enum {
    CF_ORDEM_AREAS,
    CF_VISIVEL_TAREFAS, CF_VISIVEL_PROJETOS, CF_VISIVEL_HAB_CRIAR, CF_VISIVEL_HAB_PERDER,
    CF_VIS_TAREFAS, CF_VIS_PROJETOS, CF_VIS_HAB_CRIAR, CF_VIS_HAB_PERDER,
    CF_PALETA, CF_FONTE, CF_DENSIDADE,
    CF_COUNT
} config_field;

/* Nome do campo ("ordem_areas", "area_visivel.tarefas", "tema.paleta"…); NULL fora. */
const char *config_field_name(config_field f);
/* Nome → config_field; −1 se desconhecido. */
int config_field_from_name(const char *s, size_t len);

/* Catálogo fixo (research R4): tarefas/projetos → lista; hábitos → lista, calendario,
 * linha_tempo. A primeira visualização de cada área é o padrão. */
bool config_view_allowed(area_id a, view_id v);
bool config_habit_view_allowed(view_id v);
/* Primeira visualização do catálogo da área. */
view_id config_view_default(area_id a);
const char *view_name(view_id v);              /* NULL fora da faixa */
int view_from_name(const char *s, size_t len); /* −1 se desconhecido */

typedef struct {
    char id[STORAGE_ID_LEN + 1];
    view_id vis;
} config_habit_view;

typedef struct {
    area_id ordem[AREA_COUNT];  /* permutação das 4 áreas */
    bool visivel[AREA_COUNT];   /* indexado por area_id */
    view_id vis[AREA_COUNT];    /* indexado por area_id */
    int paleta, fonte;          /* índices no conteúdo */
    densidade_id densidade;
    config_habit_view *habitos; /* ordenado por id; posse da struct */
    size_t n_habitos;
    bool quiz_concluido;
    json_value *quiz_respostas; /* objeto normalizado; posse da struct; nunca NULL após init */
} user_config;

typedef enum {
    CONFIG_OK = 0,
    CONFIG_ERR_INVALID_BODY,
    CONFIG_ERR_INVALID_AREAS,
    CONFIG_ERR_INVALID_VIEW,
    CONFIG_ERR_INVALID_PALETTE,
    CONFIG_ERR_INVALID_FONT,
    CONFIG_ERR_INVALID_DENSITY,
    CONFIG_ERR_UNREADABLE, /* config.json ilegível ou estruturalmente inválido */
    CONFIG_ERR_INTERNAL    /* memória/E/S; errno preservado */
} config_result;

/* Código HTTP de erro ("invalid_view", "config_unreadable", "internal"…); CONFIG_OK → "ok". */
const char *config_result_code(config_result r);

/* Preenche *out com o padrão do conteúdo (FR-013). 0 ou −1 (ENOMEM, *out zerado). */
int config_default(const content *c, user_config *out);

/* Libera habitos e quiz_respostas e zera a struct. Idempotente; NULL é ignorado. */
void config_clear(user_config *cfg);

/* Cópia profunda de src em *dst (que não deve ter posse de nada). 0 ou −1 (ENOMEM). */
int config_copy(const user_config *src, user_config *dst);

/* Igualdade de um dos 12 campos (para a lista de sobrescritas). */
bool config_field_equal(const user_config *a, const user_config *b, config_field f);

/* Valor de um campo como JSON novo (posse do chamador): ordem_areas → array de nomes,
 * area_visivel.* → bool, os demais → string (ids do conteúdo/catálogo). NULL sem memória. */
json_value *config_field_value(const content *c, const user_config *cfg, config_field f);

/* Regras estruturais de FR-012 que não dependem do conteúdo: ordem é permutação, ≥ 1 área
 * visível (senão CONFIG_ERR_INVALID_AREAS) e visualizações no catálogo (senão
 * CONFIG_ERR_INVALID_VIEW). CONFIG_OK se válida. */
config_result config_validate(const user_config *cfg);

/*
 * Corpo do PUT → struct (validação estrita; research R8). Exige "areas", "visualizacoes_habitos"
 * e "tema"; ignora "v", "quiz_concluido", "quiz_respostas" e chaves extras. Ordem dos erros
 * (o primeiro vence): invalid_body → invalid_areas → invalid_view → invalid_palette →
 * invalid_font → invalid_density.
 * CONFIG_OK: *out preenchido (posse do chamador → config_clear), com quiz_concluido = false e
 * quiz_respostas = {} — o chamador copia os gravados.
 * Erro: *out zerado; *campo recebe o caminho do erro (texto estático ou field_buf[fcap], ex.:
 * "areas[2].visualizacao") ou NULL quando o próprio corpo não é objeto.
 * CONFIG_ERR_INTERNAL em falta de memória.
 */
config_result config_from_put(const content *c, const json_value *body, user_config *out,
                              char *field_buf, size_t fcap, const char **campo);

/* struct → documento com chaves na ordem de files.md (posse do chamador → json_free).
 * NULL em falta de memória. */
json_value *config_to_json(const content *c, const user_config *cfg);

/*
 * Lê users/<user_id>/config.json. EXIGE storage_user_lock(st, user_id) seguro pelo chamador.
 * - sem arquivo: padrão em *out, *exists = false, nada é criado; CONFIG_OK;
 * - arquivo válido: *out preenchido, *exists = true; referência bem formada mas desconhecida
 *   no conteúdo atual (paleta, fonte, densidade, visualização) → padrão no lugar e aviso em
 *   log; CONFIG_OK;
 * - JSON inválido, "v" ≠ 1 ou estrutura inválida: CONFIG_ERR_UNREADABLE, aviso
 *   "aviso: users/<id>/config.json ilegível: <motivo>" em log (se não NULL); *out zerado;
 * - falha de memória/E/S: CONFIG_ERR_INTERNAL.
 * O arquivo NUNCA é alterado pela leitura. *out é de posse do chamador em CONFIG_OK.
 */
config_result config_load(const content *c, storage *st, const char *user_id, FILE *log,
                          user_config *out, bool *exists);

/* Grava atomicamente users/<user_id>/config.json (storage_doc_write). EXIGE o lock do usuário.
 * CONFIG_OK ou CONFIG_ERR_INTERNAL (documento anterior intacto, errno preservado). */
config_result config_save(const content *c, storage *st, const char *user_id,
                          const user_config *cfg);

#endif
