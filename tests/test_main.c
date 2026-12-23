/*
 * test_main.c — runner da suíte: executa as suites na ordem da lista explícita, imprime o
 * nome e o tempo de cada uma, o resumo `N checks, M failed` e sai com 1 se houver falha.
 *
 * NOTCHLOG_SUITES=a,b (opcional) roda só as suites com esses nomes, para iterar durante o
 * desenvolvimento; os alvos do Makefile sempre rodam todas.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "harness.h"

unsigned long harness_checks = 0;
unsigned long harness_failures = 0;

#define TRUNC 200

static void print_escaped(const char *s, size_t n) {
    if (s == NULL) {
        fputs("NULL", stderr);
        return;
    }
    size_t shown = n > TRUNC ? TRUNC : n;
    fputc('"', stderr);
    for (size_t i = 0; i < shown; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') fprintf(stderr, "\\%c", c);
        else if (c >= 0x20 && c < 0x7f) fputc(c, stderr);
        else fprintf(stderr, "\\x%02x", c);
    }
    fputc('"', stderr);
    if (shown < n) fprintf(stderr, "...(+%zu bytes)", n - shown);
}

void harness_fail(const char *file, int line, const char *expr) {
    harness_failures++;
    fprintf(stderr, "%s:%d: FALHOU: %s\n", file, line, expr);
}

void harness_fail_int(const char *file, int line, const char *expr, long long a, long long b) {
    harness_failures++;
    fprintf(stderr, "%s:%d: FALHOU: %s (obtido %lld, esperado %lld)\n", file, line, expr, a, b);
}

void harness_fail_str(const char *file, int line, const char *expr, const char *a,
                      const char *b) {
    harness_failures++;
    fprintf(stderr, "%s:%d: FALHOU: %s (obtido ", file, line, expr);
    print_escaped(a, a ? strlen(a) : 0);
    fputs(", esperado ", stderr);
    print_escaped(b, b ? strlen(b) : 0);
    fputs(")\n", stderr);
}

void harness_fail_mem(const char *file, int line, const char *expr, const void *a,
                      const void *b, size_t n) {
    harness_failures++;
    fprintf(stderr, "%s:%d: FALHOU: %s (%zu bytes; obtido ", file, line, expr, n);
    print_escaped(a, n);
    fputs(", esperado ", stderr);
    print_escaped(b, n);
    fputs(")\n", stderr);
}

int harness_str_eq(const char *a, const char *b) {
    if (a == NULL || b == NULL) return a == b;
    return strcmp(a, b) == 0;
}

int harness_mem_eq(const void *a, const void *b, size_t n) {
    if (n == 0) return 1;
    if (a == NULL || b == NULL) return a == b;
    return memcmp(a, b, n) == 0;
}

/* Lista explícita de suites (ordem de execução). */
SUITE(http_basic);
SUITE(http_mime);
SUITE(http_path);
SUITE(http_limits);
SUITE(http_cookie);
SUITE(json_valid);
SUITE(json_invalid);
SUITE(json_write);
SUITE(server_lifecycle);
SUITE(health);
SUITE(static);
SUITE(web_refs);
SUITE(web_files);
SUITE(web_measures);
SUITE(web_visualizations);
SUITE(web_final);
SUITE(readme);
SUITE(traversal);
SUITE(limits_server);
SUITE(concurrency);
SUITE(storage_core);
SUITE(auth_password);
SUITE(auth_index);
SUITE(cli_user_add);
SUITE(auth_sessions);
SUITE(auth_throttle);
SUITE(auth_api_session);
SUITE(storage_atomic);
SUITE(storage_log);
SUITE(auth_api_isolation);
SUITE(auth_api_register);
SUITE(auth_api_secrets);
SUITE(auth_concurrency);
SUITE(storage_concurrency);
SUITE(content_load);
SUITE(content_themes);
SUITE(content_quiz_rules);
SUITE(quiz_answers);
SUITE(quiz_apply);
SUITE(config_core);
SUITE(config_api_quiz);
SUITE(quiz_overwrites);
SUITE(config_api_preview);
SUITE(config_put);
SUITE(config_load_fallback);
SUITE(config_api_rw);
SUITE(content_api);
SUITE(config_concurrency);
SUITE(http_query);
SUITE(calendar_math);
SUITE(measures_validate);
SUITE(measures_aggregate);
SUITE(domain_util);
SUITE(habits_crud);
SUITE(habits_api_crud);
SUITE(habits_entries);
SUITE(habits_replay);
SUITE(habits_api_entries);
SUITE(habits_locked);
SUITE(habits_api_locked);
SUITE(habits_today);
SUITE(habits_calendar);
SUITE(habits_series);
SUITE(habits_api_today);
SUITE(habits_api_calendar);
SUITE(habits_api_series);
SUITE(habits_concurrency);
SUITE(habits_random);
SUITE(habits_api_isolation);
SUITE(projects_crud);
SUITE(projects_api);
SUITE(tasks_crud);
SUITE(tasks_replay);
SUITE(tasks_api);
SUITE(today_tasks);
SUITE(today_api);
SUITE(scope_series);
SUITE(projects_history);
SUITE(history_api);
SUITE(projects_habits);
SUITE(project_detail_api);
SUITE(tasks_damage);
SUITE(projects_concurrency);
SUITE(projects_api_isolation);

static const struct {
    const char *name;
    void (*fn)(void);
} suites[] = {
    {"http_basic", suite_http_basic},
    {"http_mime", suite_http_mime},
    {"http_path", suite_http_path},
    {"http_limits", suite_http_limits},
    {"http_cookie", suite_http_cookie},
    {"json_valid", suite_json_valid},
    {"json_invalid", suite_json_invalid},
    {"json_write", suite_json_write},
    {"server_lifecycle", suite_server_lifecycle},
    {"health", suite_health},
    {"static", suite_static},
    {"web_refs", suite_web_refs},
    {"web_files", suite_web_files},
    {"web_measures", suite_web_measures},
    {"web_visualizations", suite_web_visualizations},
    {"web_final", suite_web_final},
    {"readme", suite_readme},
    {"traversal", suite_traversal},
    {"limits_server", suite_limits_server},
    {"concurrency", suite_concurrency},
    {"storage_core", suite_storage_core},
    {"auth_password", suite_auth_password},
    {"auth_index", suite_auth_index},
    {"cli_user_add", suite_cli_user_add},
    {"auth_sessions", suite_auth_sessions},
    {"auth_throttle", suite_auth_throttle},
    {"auth_api_session", suite_auth_api_session},
    {"storage_atomic", suite_storage_atomic},
    {"storage_log", suite_storage_log},
    {"auth_api_isolation", suite_auth_api_isolation},
    {"auth_api_register", suite_auth_api_register},
    {"auth_api_secrets", suite_auth_api_secrets},
    {"auth_concurrency", suite_auth_concurrency},
    {"storage_concurrency", suite_storage_concurrency},
    {"content_load", suite_content_load},
    {"content_themes", suite_content_themes},
    {"content_quiz_rules", suite_content_quiz_rules},
    {"quiz_answers", suite_quiz_answers},
    {"quiz_apply", suite_quiz_apply},
    {"config_core", suite_config_core},
    {"config_api_quiz", suite_config_api_quiz},
    {"quiz_overwrites", suite_quiz_overwrites},
    {"config_api_preview", suite_config_api_preview},
    {"config_put", suite_config_put},
    {"config_load_fallback", suite_config_load_fallback},
    {"config_api_rw", suite_config_api_rw},
    {"content_api", suite_content_api},
    {"config_concurrency", suite_config_concurrency},
    {"http_query", suite_http_query},
    {"calendar_math", suite_calendar_math},
    {"measures_validate", suite_measures_validate},
    {"measures_aggregate", suite_measures_aggregate},
    {"domain_util", suite_domain_util},
    {"habits_crud", suite_habits_crud},
    {"habits_api_crud", suite_habits_api_crud},
    {"habits_entries", suite_habits_entries},
    {"habits_replay", suite_habits_replay},
    {"habits_api_entries", suite_habits_api_entries},
    {"habits_locked", suite_habits_locked},
    {"habits_api_locked", suite_habits_api_locked},
    {"habits_today", suite_habits_today},
    {"habits_calendar", suite_habits_calendar},
    {"habits_series", suite_habits_series},
    {"habits_api_today", suite_habits_api_today},
    {"habits_api_calendar", suite_habits_api_calendar},
    {"habits_api_series", suite_habits_api_series},
    {"habits_concurrency", suite_habits_concurrency},
    {"habits_random", suite_habits_random},
    {"habits_api_isolation", suite_habits_api_isolation},
    {"projects_crud", suite_projects_crud},
    {"projects_api", suite_projects_api},
    {"tasks_crud", suite_tasks_crud},
    {"tasks_replay", suite_tasks_replay},
    {"tasks_api", suite_tasks_api},
    {"today_tasks", suite_today_tasks},
    {"today_api", suite_today_api},
    {"scope_series", suite_scope_series},
    {"projects_history", suite_projects_history},
    {"history_api", suite_history_api},
    {"projects_habits", suite_projects_habits},
    {"project_detail_api", suite_project_detail_api},
    {"tasks_damage", suite_tasks_damage},
    {"projects_concurrency", suite_projects_concurrency},
    {"projects_api_isolation", suite_projects_api_isolation},
};

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

/* true se name está na lista separada por vírgulas (lista NULL ou vazia = todas). */
static int selected(const char *list, const char *name) {
    if (list == NULL || *list == '\0') return 1;
    size_t n = strlen(name);
    for (const char *p = list; *p;) {
        const char *e = strchr(p, ',');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l == n && strncmp(p, name, n) == 0) return 1;
        p += l + (e != NULL);
    }
    return 0;
}

int main(void) {
    double t_all = now_ms();
    const char *only = getenv("NOTCHLOG_SUITES");
    for (size_t i = 0; i < sizeof suites / sizeof suites[0]; i++) {
        if (!selected(only, suites[i].name)) continue;
        unsigned long f0 = harness_failures, c0 = harness_checks;
        double t0 = now_ms();
        suites[i].fn();
        printf("%-20s %6lu checks %4lu failed %9.1f ms\n", suites[i].name,
               harness_checks - c0, harness_failures - f0, now_ms() - t0);
        fflush(stdout);
    }
    printf("total: %.1f ms\n", now_ms() - t_all);
    printf("%lu checks, %lu failed\n", harness_checks, harness_failures);
    return harness_failures ? 1 : 0;
}
