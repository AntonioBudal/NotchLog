/*
 * scope.h — histórico de escopo de um projeto: quantas tarefas havia e quantas estavam concluídas,
 * por data, a partir das transições das tarefas (criação, conclusão, reabertura, descarte e
 * mudança de projeto). Não conhece JSON, disco nem locks.
 *
 * Posse de memória: as entradas são emprestadas só durante a chamada; a série devolvida é do
 * chamador (free).
 *
 * Threads: funções puras e reentrantes.
 */
#ifndef NOTCHLOG_SCOPE_H
#define NOTCHLOG_SCOPE_H

#include <stddef.h>
#include <stdint.h>

#include "calendar_math.h"

#define SCOPE_NO_PROJECT SIZE_MAX /* tarefa avulsa */

typedef enum { TASK_ABERTA, TASK_CONCLUIDA, TASK_DESCARTADA } task_status;

/* Estado da tarefa a partir de `data`. `projeto` é um índice escolhido pelo chamador. */
typedef struct {
    cal_day data;
    size_t projeto;
    task_status status;
} scope_transition;

/* Transições de uma tarefa, em ordem não decrescente de data; no mesmo dia vale a última.
 * Emprestadas. */
typedef struct {
    const scope_transition *t;
    size_t n;
} scope_task;

/* Valores no fim do dia `data`, válidos até o ponto seguinte. total = abertas + concluídas. */
typedef struct {
    cal_day data;
    size_t concluidas, total;
} scope_point;

/*
 * Série do projeto até `ate`, inclusive: um ponto por data em que o par (concluidas, total) difere
 * do ponto anterior, começando de (0, 0), em ordem crescente. O último ponto é a situação em `ate`;
 * sem pontos, 0 de 0.
 * Retorna 0 com *out (do chamador, free; NULL se *n = 0), ou −1 sem memória (*out NULL, *n 0).
 */
int scope_series(const scope_task *ts, size_t nt, size_t projeto, cal_day ate, scope_point **out,
                 size_t *n);

#endif
