/*
 * test_scope.c — série de escopo com valores calculados à mão (scope_series).
 *
 * Notação: tarefas separadas por ';', transições por espaço. "3c0" = no dia 3 de dezembro de 2026
 * passou a concluída (a = aberta, c = concluida, d = descartada) no projeto 0 ('-' = avulsa). Série:
 * "3:1/5" = no dia 3, 1 de 5.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "habits_fixture.h"
#include "harness.h"
#include "scope.h"

#define MAX_T 8

/* Série de `tarefas` como texto (free). */
static char *series_of(const char *tarefas, size_t projeto, int ate) {
    const cal_day base = hf_day("2026-11-30"); /* dia 1 = 12-01 */
    scope_transition tr[MAX_T][MAX_T];
    scope_task ts[MAX_T];
    size_t nt = 0;
    for (const char *s = tarefas; *s;) {
        size_t n = 0;
        while (*s && *s != ';') {
            char *end;
            long dia = strtol(s, &end, 10);
            tr[nt][n++] = (scope_transition){
                base + (cal_day)dia, end[1] == '-' ? SCOPE_NO_PROJECT : (size_t)(end[1] - '0'),
                end[0] == 'a' ? TASK_ABERTA : end[0] == 'c' ? TASK_CONCLUIDA : TASK_DESCARTADA};
            s = end + 2;
            while (*s == ' ') s++;
        }
        ts[nt] = (scope_task){tr[nt], n};
        nt++;
        if (*s == ';') s++;
    }
    scope_point *pts = (scope_point *)&nt; /* precisa ser sobrescrito */
    size_t np = 99;
    CHECK_INT_EQ(scope_series(nt ? ts : NULL, nt, projeto, base + ate, &pts, &np), 0);
    CHECK((np == 0) == (pts == NULL));
    char *out = NULL;
    size_t len;
    FILE *f = open_memstream(&out, &len);
    for (size_t i = 0; i < np; i++)
        fprintf(f, "%s%d:%zu/%zu", i ? " " : "", (int)(pts[i].data - base), pts[i].concluidas,
                pts[i].total);
    fclose(f);
    free(pts);
    return out;
}

SUITE(scope_series) {
    static const struct {
        const char *tarefas;
        size_t projeto;
        int ate;
        const char *serie;
    } casos[] = {
        /* US4.1: crescimento. */
        {"1a0 3c0;1a0;1a0;5a0;5a0", 0, 10, "1:0/3 3:1/3 5:1/5"},
        /* US4.2: descarte. */
        {"1a0 6d0", 0, 10, "1:0/1 6:0/0"},
        {"1a0 6d0", 0, 5, "1:0/1"},
        /* US4.3: aberta movida. */
        {"1a0 4a1", 0, 10, "1:0/1 4:0/0"},
        {"1a0 4a1", 1, 10, "4:0/1"},
        /* US4.4: concluída movida. */
        {"1a0 2c0 4c1", 0, 10, "1:0/1 2:1/1 4:0/0"},
        {"1a0 2c0 4c1", 1, 10, "4:1/1"},
        /* US4.5: reabertura. */
        {"1a0 3c0 8a0", 0, 10, "1:0/1 3:1/1 8:0/1"},
        /* US4.7: posteriores a `ate` não entram; o próprio dia entra. */
        {"1a0 3c0 8a0", 0, 7, "1:0/1 3:1/1"},
        {"1a0 3c0 8a0", 0, 8, "1:0/1 3:1/1 8:0/1"},
        /* Exemplo de data-model.md. */
        {"1a0 3c0;1a0 6d0;1a0 5a1;5a0", 0, 10, "1:0/3 3:1/3 6:1/2"},
        /* Ida e volta entre projetos. */
        {"1a0 2a1 5a0", 0, 10, "1:0/1 2:0/0 5:0/1"},
        {"1a0 2a1 5a0", 1, 10, "2:0/1 5:0/0"},
        {"1a0 4a1 4a0", 0, 10, "1:0/1"},
        {"1a0 4a1 4a0", 1, 10, ""},
        /* Descarte e reabertura. */
        {"1a0 2d0 4a0", 0, 10, "1:0/1 2:0/0 4:0/1"},
        /* Criada e descartada no mesmo dia. */
        {"3a0 3d0", 0, 10, ""},
        /* Mudanças que se cancelam no dia: na mesma tarefa e entre tarefas. */
        {"1a0 3c0 3a0", 0, 10, "1:0/1"},
        {"1a0 4d0;4a0", 0, 10, "1:0/1"},
        {"1a0 2c0 5a0;1a0 5c0", 0, 10, "1:0/2 2:1/2"},
        /* Criada e concluída no mesmo dia. */
        {"2a0 2c0", 0, 10, "2:1/1"},
        /* Avulsas entram e saem. */
        {"1a- 3a0", 0, 10, "3:0/1"},
        {"1a0 3a-", 0, 10, "1:0/1 3:0/0"},
        /* Concluída ↔ descartada; movida enquanto descartada. */
        {"1a0 2c0 3d0 4c0", 0, 10, "1:0/1 2:1/1 3:0/0 4:1/1"},
        {"1a0 2d0 3d1 4a1", 0, 10, "1:0/1 2:0/0"},
        {"1a0 2d0 3d1 4a1", 1, 10, "4:0/1"},
        /* Movida e concluída num só evento. */
        {"1a0 4c1", 1, 10, "4:1/1"},
        /* Ordem das tarefas diferente da ordem das datas. */
        {"5a0;1a0;3a0", 0, 10, "1:0/1 3:0/2 5:0/3"},
        /* Antes do primeiro evento, sem tarefas e só tarefas de outros. */
        {"5a0", 0, 4, ""},
        {"", 0, 10, ""},
        {"1a1 2c1;1a-", 0, 10, ""},
    };
    for (size_t i = 0; i < sizeof casos / sizeof casos[0]; i++) {
        char *s = series_of(casos[i].tarefas, casos[i].projeto, casos[i].ate);
        if (s == NULL || strcmp(s, casos[i].serie) != 0) fprintf(stderr, "  caso %zu\n", i);
        CHECK_STR_EQ(s, casos[i].serie);
        free(s);
    }
}
