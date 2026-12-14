/*
 * content.h — conteúdo editável do Notchlog (pasta content/), lido e validado no boot.
 *
 * Arquivos (formatos em specs/003-content-quiz-config/contracts/files.md), lidos nesta ordem
 * para que cada um possa referenciar os anteriores:
 *   strings.json → themes.json → presets.json → quiz.json → quiz_rules.json
 * Todos precisam ser objetos com "v": 1; chaves não previstas são recusadas (um erro de
 * digitação vira erro de inicialização). Temas preenchem exatamente os 13 tokens CSS fixos e
 * os valores passam por uma lista de caracteres permitidos (research R5). As regras do quiz são
 * compiladas para content_rule, com todos os valores já convertidos em índices.
 *
 * Imutabilidade e threads (research R3): content_load roda na thread principal antes de
 * server_start; depois ninguém escreve na estrutura. pthread_create estabelece a relação
 * happens-before com as workers, então todas as consultas abaixo são seguras em qualquer
 * thread, sem lock, até content_free.
 *
 * Posse de memória: content_load entrega um content de posse do chamador (content_free).
 * Todas as consultas devolvem ponteiros EMPRESTADOS, válidos até content_free.
 *
 * Retornos: int 0 em sucesso, −1 com errno em falha, salvo indicação.
 */
#ifndef NOTCHLOG_CONTENT_H
#define NOTCHLOG_CONTENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct content content; /* opaco, imutável depois de content_load */

#define CONTENT_FILE_MAX (256u * 1024u)
#define CONTENT_JSON_DEPTH 16
#define CONTENT_ID_MAX 32         /* [a-z0-9_]{1,32}: perguntas, opções, temas, fontes, presets */
#define CONTENT_KEY_MAX 64        /* [a-z0-9_.]{1,64}: chaves de strings.json */
#define CONTENT_TEXT_MAX 1024     /* bytes de um texto */
#define CONTENT_STRINGS_MAX 2048
#define CONTENT_THEMES_MAX 32
#define CONTENT_FONTS_MAX 16
#define CONTENT_PRESETS_MAX 32
#define CONTENT_QUESTIONS_MAX 32
#define CONTENT_OPTIONS_MAX 16
#define CONTENT_RULES_MAX 256
#define CONTENT_RULE_CONDS_MAX 8
#define CONTENT_RULE_SETS_MAX 12
#define CONTENT_TOKEN_VALUE_MAX 128
#define CONTENT_TOKEN_COUNT 13

/* As 4 áreas fixas do produto (Princípio I), na ordem canônica. */
typedef enum { AREA_TAREFAS, AREA_PROJETOS, AREA_HABITOS_CRIAR, AREA_HABITOS_PERDER,
               AREA_COUNT } area_id;
typedef enum { DENS_COMPACTA, DENS_ESPACADA, DENS_COUNT } densidade_id;
typedef enum { QUIZ_UNICA, QUIZ_MULTIPLA } quiz_tipo;

/* Nomes fixos ("tarefas"…, "compacta"…, "--bg"…). Índice fora da faixa → NULL. */
const char *area_name(area_id a);
const char *densidade_name(densidade_id d);
const char *content_token_name(size_t i);
/* Nome → índice; −1 se desconhecido. len = bytes de s (s não precisa de NUL). */
int area_from_name(const char *s, size_t len);
int densidade_from_name(const char *s, size_t len);

/*
 * Regra compilada de quiz_rules.json (consumida por quiz.c).
 * Condições em E: a regra se aplica quando, para toda condição, a opção `o` está entre as
 * selecionadas da pergunta `q`. Sem condições = sempre se aplica.
 * Atribuições: `campo` é um config_field (config.h); `valor` depende do campo:
 *   area_visivel.*  → 0/1;  visualizacao.* → view_id;  tema.paleta → índice de tema;
 *   tema.fonte → índice de fonte;  tema.densidade → densidade_id;
 *   ordem_areas → valor ignorado, permutação em `ordem`.
 */
typedef struct {
    uint8_t q, o;
} content_rule_cond;

typedef struct {
    int campo;
    int valor;
    area_id ordem[AREA_COUNT];
} content_rule_set;

struct content_rule {
    size_t n_se, n_definir;
    content_rule_cond se[CONTENT_RULE_CONDS_MAX];
    content_rule_set definir[CONTENT_RULE_SETS_MAX];
};
typedef struct content_rule content_rule;

/*
 * Lê e valida os 5 arquivos de dir.
 * Sucesso: 0 e *out (posse do chamador → content_free).
 * Falha: −1 com errno (ENOENT arquivo ausente, EFBIG arquivo grande demais, ENOMEM, EINVAL
 * conteúdo inválido ou E/S) e, se err != NULL, mensagem "<dir>/<arquivo>: <item>: <motivo>"
 * (ou "<dir>/<arquivo>: <motivo>") em err[errcap]. Nada vaza.
 * Não usa locks: chamar antes de criar as threads do servidor.
 */
int content_load(const char *dir, content **out, char *err, size_t errcap);

/* Libera tudo. NULL é ignorado. Nenhuma outra thread pode estar usando c. */
void content_free(content *c);

/* Texto resolvido de uma chave de strings.json; NULL se ausente. */
const char *content_text(const content *c, const char *key);

/* Temas e fontes: contagem, id do item i (NULL fora da faixa) e busca por id (índice ou −1). */
size_t content_theme_count(const content *c);
const char *content_theme_id(const content *c, size_t i);
int content_theme_find(const content *c, const char *id, size_t len);
size_t content_font_count(const content *c);
const char *content_font_id(const content *c, size_t i);
int content_font_find(const content *c, const char *id, size_t len);
/* Padrão de tema de themes.json ("padrao"). Ponteiros NULL são ignorados. */
void content_defaults(const content *c, int *paleta, int *fonte, densidade_id *dens);

/* Perguntas e opções do quiz, na ordem de quiz.json. Índices fora da faixa → NULL/0. */
size_t content_question_count(const content *c);
const char *content_question_id(const content *c, size_t q);
quiz_tipo content_question_type(const content *c, size_t q);
bool content_question_required(const content *c, size_t q);
/* multipla: min/max do arquivo; unica: min = obrigatoria ? 1 : 0, max = 1. */
void content_question_limits(const content *c, size_t q, unsigned *min, unsigned *max);
size_t content_option_count(const content *c, size_t q);
const char *content_option_id(const content *c, size_t q, size_t o);
int content_question_find(const content *c, const char *id, size_t len);
int content_option_find(const content *c, size_t q, const char *id, size_t len);

/* Regras compiladas, na ordem do arquivo. Fora da faixa → NULL. */
size_t content_rule_count(const content *c);
const content_rule *content_rule_at(const content *c, size_t i);

/*
 * Respostas HTTP pré-serializadas no boot (contracts/http-content-quiz-config.md):
 *   ALL     → GET /api/content           THEMES  → GET /api/content/themes
 *   STRINGS → GET /api/content/strings   PRESETS → GET /api/content/presets
 *   QUIZ    → GET /api/quiz (perguntas com textos resolvidos; nunca as regras)
 * Devolve bytes emprestados (terminados em NUL) e o tamanho em *len (se len != NULL).
 */
typedef enum { CONTENT_JSON_ALL, CONTENT_JSON_THEMES, CONTENT_JSON_STRINGS,
               CONTENT_JSON_PRESETS, CONTENT_JSON_QUIZ, CONTENT_JSON_COUNT } content_json_kind;
const char *content_json(const content *c, content_json_kind k, size_t *len);

#endif
