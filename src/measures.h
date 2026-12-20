/*
 * measures.h — tipos de medida dos hábitos: validação de parâmetros e valores e agregação por
 * dia e por período. Módulo puro: não conhece usuários, disco nem HTTP.
 *
 * Cada tipo mora em seu arquivo (measure_<nome>.c) e exporta um `const measure_type`. As regras
 * de cada um estão em specs/004-habits-measures/data-model.md.
 *
 * Para acrescentar um tipo (exige spec):
 *   1. criar src/measure_<nome>.c com `const measure_type measure_<nome> = {…}`;
 *   2. declará-lo no fim deste cabeçalho;
 *   3. acrescentar uma linha à tabela de measures.c.
 * Nenhum outro arquivo de src/ muda.
 *
 * Posse de memória: os valores de entrada (`in`, `params`, `es`) são emprestados e nunca
 * retidos; `*out` é de posse do chamador (json_free). Em qualquer erro, `*out` fica NULL.
 *
 * Threads: sem estado global mutável; todas as funções são reentrantes.
 */
#ifndef NOTCHLOG_MEASURES_H
#define NOTCHLOG_MEASURES_H

#include <stdbool.h>
#include <stddef.h>

#include "calendar_math.h"
#include "json.h"

typedef enum {
    MEASURE_OK,
    MEASURE_INVALID,       /* parâmetro ou valor inválido; measure_error diz onde */
    MEASURE_INVALID_FIELD, /* `field` inexistente ou de texto */
    MEASURE_INVALID_QUERY, /* consulta que o tipo não aceita, ou `op`/`item` sem `field` */
    MEASURE_NOMEM
} measure_result;

/* Caminho do problema, relativo ao objeto validado: "campos[2].tipo". "" = o objeto inteiro. */
typedef struct {
    char campo[96];
} measure_error;

typedef struct {
    cal_day data;
    const json_value *valor; /* já normalizado por validate_value; emprestado */
} measure_entry;

typedef enum { MEASURE_OP_DEFAULT, MEASURE_OP_SUM, MEASURE_OP_MAX } measure_op;

/* Consulta de aggregate_bucket. Zerada = consulta vazia (usada pela meta). */
typedef struct {
    const char *field, *item; /* NULL = ausente */
    measure_op op;
    bool contar_dias; /* só `feito`: conta dias distintos em vez de registros */
} measure_query;

typedef struct measure_type {
    const char *nome;

    /* Valida `in` e devolve cópia normalizada (padrões preenchidos, chaves extras descartadas,
     * textos aparados). MEASURE_OK, MEASURE_INVALID (com *e) ou MEASURE_NOMEM. */
    measure_result (*validate_params)(const json_value *in, json_value **out, measure_error *e);

    /* Idem para o valor de um registro; params vem de validate_params. */
    measure_result (*validate_value)(const json_value *params, const json_value *in,
                                     json_value **out, measure_error *e);

    /* true se `novo` é aceitável para um hábito travado com `atual` (ambos normalizados);
     * senão false e *e preenchido. */
    bool (*params_locked_change)(const json_value *atual, const json_value *novo,
                                 measure_error *e);

    /* Valor do dia. n ≥ 1, todos do mesmo dia, em ordem de criação. */
    measure_result (*aggregate_day)(const json_value *params, const measure_entry *es, size_t n,
                                    json_value **out);

    /* Valor de um período. n ≥ 0, ordenados por data. *usados = registros que entraram no
     * cálculo. Sem registros: somas e contagens 0; média e máximo null. */
    measure_result (*aggregate_bucket)(const json_value *params, const measure_query *q,
                                       const measure_entry *es, size_t n, json_value **out,
                                       size_t *usados);
} measure_type;

/* Busca pelo nome exato; NULL se desconhecido. Ponteiro estático. */
const measure_type *measure_find(const char *nome, size_t len);

/* Percorre a tabela: quantidade de tipos e tipo i (NULL fora da faixa). */
size_t measure_count(void);
const measure_type *measure_at(size_t i);

/* ------------------------------------------------------------------------------------ */
/* Utilitários para os tipos                                                             */

#define MEASURE_NUMBER_MAX 1e9 /* maior número aceito em quantidade e campos numéricos */
#define MEASURE_UNIT_MAX 32    /* caracteres de uma unidade */

/* Preenche e (se não NULL) com o caminho formatado e devolve MEASURE_INVALID. */
measure_result measure_fail(measure_error *e, const char *fmt, ...);

/* MEASURE_OK se q não traz field, op nem item; senão MEASURE_INVALID_QUERY. */
measure_result measure_no_query(const measure_query *q);

/* Soma que não depende da ordem dos valores: ordena xs (modificado) e arredonda o resultado a
 * 6 casas. Valores ≥ 0. false se o total não for finito. */
bool measure_sum(double *xs, size_t n, double *out);

/* Arredonda x ≥ 0 a 6 casas decimais quando x < 9e12; acima disso devolve x. */
double measure_round(double x);

/* true se v é número em [min, max] com até 6 casas decimais; *out recebe o número. */
bool measure_decimal(const json_value *v, double min, double max, double *out);

/* true se v é número inteiro em [min, max]; *out recebe o inteiro. */
bool measure_integer(const json_value *v, long min, long max, long *out);

/* Copia o texto de `in`, aparado de espaços, se tiver min..max pontos de código e nenhum
 * caractere de controle. NULL se inválido ou sem memória (*nomem distingue os dois). */
json_value *measure_text(const json_value *in, size_t min, size_t max, bool *nomem);

/* true se a e b são strings iguais, ou se ambos são NULL. */
bool measure_same_text(const json_value *a, const json_value *b);

/* Número dos registros (valores numéricos) somado sem depender da ordem, para os tipos cujo
 * valor é um número. 0 se n = 0. MEASURE_OK ou MEASURE_NOMEM. */
measure_result measure_sum_entries(const measure_entry *es, size_t n, double *out);

/* *out = v; MEASURE_OK, ou MEASURE_NOMEM se v for NULL. */
measure_result measure_give(json_value **out, json_value *v);

/* ------------------------------------------------------------------------------------ */
/* Tipos registrados                                                                     */

extern const measure_type measure_feito;
extern const measure_type measure_quantidade;
extern const measure_type measure_duracao;
extern const measure_type measure_escala;
extern const measure_type measure_estruturado;

#endif
