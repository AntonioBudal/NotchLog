/*
 * scope.c — cálculo da série de escopo (specs/005-projects-tasks/research.md, R7). Contratos em
 * scope.h.
 */
#include "scope.h"

#include <stdbool.h>
#include <stdlib.h>

/* Variação das contagens do projeto em uma data. */
typedef struct {
    cal_day data;
    int concluidas, total;
} delta;

static int cmp_delta(const void *a, const void *b) {
    const delta *x = a, *y = b;
    return (x->data > y->data) - (x->data < y->data);
}

int scope_series(const scope_task *ts, size_t nt, size_t projeto, cal_day ate, scope_point **out,
                 size_t *n) {
    *out = NULL;
    *n = 0;
    size_t cap = 0;
    for (size_t i = 0; i < nt; i++) cap += ts[i].n;
    if (cap == 0) return 0;
    delta *ds = malloc(cap * sizeof *ds);
    if (ds == NULL) return -1;

    /* Cada tarefa contribui com 0 ou 1 em cada contagem; interessa quando a contribuição muda. */
    size_t nd = 0;
    for (size_t i = 0; i < nt; i++) {
        int concluida = 0, conta = 0;
        for (size_t k = 0; k < ts[i].n && ts[i].t[k].data <= ate; k++) {
            const scope_transition *t = &ts[i].t[k];
            bool dentro = t->projeto == projeto && t->status != TASK_DESCARTADA;
            int c = dentro && t->status == TASK_CONCLUIDA;
            if (c != concluida || dentro != conta)
                ds[nd++] = (delta){t->data, c - concluida, dentro - conta};
            concluida = c;
            conta = dentro;
        }
    }
    if (nd == 0) {
        free(ds);
        return 0;
    }
    qsort(ds, nd, sizeof *ds, cmp_delta);

    scope_point *pts = malloc(nd * sizeof *pts);
    if (pts == NULL) {
        free(ds);
        return -1;
    }
    size_t np = 0;
    long c = 0, total = 0;
    for (size_t i = 0; i < nd;) {
        cal_day dia = ds[i].data;
        for (; i < nd && ds[i].data == dia; i++) {
            c += ds[i].concluidas;
            total += ds[i].total;
        }
        scope_point antes = np > 0 ? pts[np - 1] : (scope_point){0};
        if ((size_t)c != antes.concluidas || (size_t)total != antes.total)
            pts[np++] = (scope_point){dia, (size_t)c, (size_t)total};
    }
    free(ds);
    if (np == 0) {
        free(pts);
        pts = NULL;
    }
    *out = pts;
    *n = np;
    return 0;
}
