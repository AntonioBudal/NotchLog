/*
 * quiz.h — motor do quiz inicial: validação/normalização de respostas, aplicação das regras
 * de quiz_rules.json sobre uma configuração e cálculo das sobrescritas (research R6/R7).
 *
 * Determinismo: o resultado depende só do conteúdo, das respostas (normalizadas para a ordem
 * de quiz.json, então a ordem de envio não importa) e da configuração de partida. Nenhuma
 * função daqui lê relógio, usa aleatoriedade, faz E/S ou pega lock: todas são puras e
 * reentrantes (o conteúdo é imutável depois do boot).
 *
 * Semântica: as regras são avaliadas na ordem do arquivo; cada regra aplicável escreve suas
 * atribuições numa CÓPIA da partida, então a última regra vence. Campos não tocados por
 * nenhuma regra mantêm o valor da partida (personalizações preservadas).
 *
 * Posse de memória: indicada em cada função.
 */
#ifndef NOTCHLOG_QUIZ_H
#define NOTCHLOG_QUIZ_H

#include <stdbool.h>
#include <stdint.h>

#include "config.h"
#include "content.h"
#include "json.h"

#define QUIZ_MAX_QUESTIONS CONTENT_QUESTIONS_MAX
#define QUIZ_MAX_OPTIONS CONTENT_OPTIONS_MAX

typedef struct {
    uint16_t sel[QUIZ_MAX_QUESTIONS]; /* bit o = opção o selecionada na pergunta q */
} quiz_answers;

typedef enum {
    QUIZ_OK = 0,
    QUIZ_ERR_INVALID_BODY,    /* corpo não é objeto, falta "respostas" ou não é objeto */
    QUIZ_ERR_INVALID_ANSWERS, /* pergunta/opção desconhecida, repetida, fora de min/max… */
    QUIZ_ERR_INVALID_RESULT,  /* resultado viola FR-012 (ex.: nenhuma área visível) */
    QUIZ_ERR_INTERNAL         /* falta de memória */
} quiz_result;

/*
 * Valida body ({"respostas":{"<pergunta>": "<opção>" | ["<opção>", ...]}}) contra c e
 * preenche *out. Em QUIZ_ERR_INVALID_ANSWERS, *pergunta (se não NULL) aponta para o id da
 * pergunta problemática (emprestado de c ou de body). Pergunta opcional ausente = nenhuma
 * seleção. unica aceita string ou array de 1; multipla exige array dentro de [min, max].
 */
quiz_result quiz_parse_answers(const content *c, const json_value *body, quiz_answers *out,
                               const char **pergunta);

/* Respostas normalizadas como objeto (perguntas e opções na ordem de quiz.json; perguntas
 * sem seleção omitidas). Posse do chamador (json_free); NULL sem memória. */
json_value *quiz_answers_to_json(const content *c, const quiz_answers *a);

/*
 * Aplica as regras sobre uma cópia de start. QUIZ_OK: *result (posse do chamador →
 * config_clear) e *touched (bit f = campo f escrito por alguma regra aplicada).
 * QUIZ_ERR_INVALID_RESULT / QUIZ_ERR_INTERNAL: *result zerado.
 * Não altera quiz_concluido nem quiz_respostas (quem chama decide).
 */
quiz_result quiz_apply(const content *c, const quiz_answers *a, const user_config *start,
                       user_config *result, uint32_t *touched);

/* Lista [{"campo","de","para"}] dos campos tocados cujo valor mudou, em ordem canônica.
 * had_config = false (usuário sem config.json) → array vazio. Posse do chamador; NULL sem
 * memória. */
json_value *quiz_overwrites(const content *c, const user_config *before,
                            const user_config *after, uint32_t touched, bool had_config);

#endif
