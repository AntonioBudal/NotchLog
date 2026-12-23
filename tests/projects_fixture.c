/*
 * projects_fixture.c — atalhos de projetos e tarefas. Contratos em projects_fixture.h.
 */
#include "projects_fixture.h"

#include <stdlib.h>
#include <string.h>

/* Encerra uma operação de escrita: copia o id e o campo, libera e devolve r. */
static projects_result finish(projects_result r, json_value *body, json_value *out, const char *key,
                              char *id_out, const projects_error *err, projects_error *e_out) {
    if (r != PROJECTS_OK && out != NULL) {
        fprintf(stderr, "projects: *out preenchido em erro\n");
        abort();
    }
    if (id_out != NULL) {
        const char *s = json_string(json_object_get(json_object_get(out, key), "id"), NULL);
        snprintf(id_out, STORAGE_ID_LEN + 1, "%s", s ? s : "");
    }
    if (e_out != NULL) *e_out = *err;
    json_free(body);
    json_free(out);
    return r;
}

projects_result pf_project(hf_env *e, const char *uid, const char *body,
                           char id_out[STORAGE_ID_LEN + 1], projects_error *e_out) {
    json_value *b = hf_parse(body), *out = NULL;
    projects_error err = {{0}};
    projects_result r = projects_create(e->p, uid, b, &out, &err);
    return finish(r, b, out, "projeto", id_out, &err, e_out);
}

projects_result pf_project_put(hf_env *e, const char *uid, const char *pid, const char *body,
                               projects_error *e_out) {
    json_value *b = hf_parse(body), *out = NULL;
    projects_error err = {{0}};
    projects_result r = projects_update(e->p, uid, pid, b, &out, &err);
    return finish(r, b, out, "projeto", NULL, &err, e_out);
}

projects_result pf_task(hf_env *e, const char *uid, const char *body,
                        char id_out[STORAGE_ID_LEN + 1], projects_error *e_out) {
    json_value *b = hf_parse(body), *out = NULL;
    projects_error err = {{0}};
    projects_result r = tasks_create(e->p, uid, b, &out, &err);
    return finish(r, b, out, "tarefa", id_out, &err, e_out);
}

projects_result pf_task_put(hf_env *e, const char *uid, const char *tid, const char *body,
                            projects_error *e_out) {
    json_value *b = hf_parse(body), *out = NULL;
    projects_error err = {{0}};
    projects_result r = tasks_update(e->p, uid, tid, b, &out, &err);
    return finish(r, b, out, "tarefa", NULL, &err, e_out);
}

/* s entre aspas ou null, em um de 32 buffers rotativos. */
static const char *quoted(const char *s) {
    static char bufs[32][64];
    static unsigned k;
    if (s == NULL) return "null";
    char *b = bufs[k++ % 32];
    snprintf(b, sizeof bufs[0], "\"%s\"", s);
    return b;
}

const char *pf_task_body(const char *titulo, const char *pid, const char *prev, const char *status,
                         const char *data) {
    static char bufs[8][512];
    static unsigned k;
    char *b = bufs[k++ % 8];
    snprintf(b, sizeof bufs[0],
             "{\"titulo\":\"%s\",\"projeto_id\":%s,\"data_prevista\":%s%s%s,\"data_evento\":\"%s\"}",
             titulo, quoted(pid), quoted(prev), status ? ",\"status\":" : "",
             status ? quoted(status) : "", data);
    return b;
}

void pf_new_task(hf_env *e, const char *uid, const char *pid, const char *prev, const char *data,
                 char id_out[STORAGE_ID_LEN + 1]) {
    projects_result r = pf_task(e, uid, pf_task_body("T", pid, prev, NULL, data), id_out, NULL);
    if (r != PROJECTS_OK) {
        fprintf(stderr, "pf_new_task: %s\n", projects_result_code(r));
        abort();
    }
}

void pf_event(char *buf, size_t cap, const char *evento, const char *momento, const char *tid,
              const char *titulo, const char *pid, const char *status, const char *criada,
              const char *data, const char *concl, const char *desc, const char *prev) {
    snprintf(buf, cap,
             "{\"v\":1,\"evento\":\"%s\",\"momento_do_registro\":\"%s\",\"tarefa\":{\"id\":\"%s\","
             "\"titulo\":\"%s\",\"projeto_id\":%s,\"status\":\"%s\",\"criada_em\":\"%s\","
             "\"data_evento\":\"%s\",\"concluida_em\":%s,\"descartada_em\":%s,\"data_prevista\":%s}}\n",
             evento, momento, tid, titulo, quoted(pid), status, criada, data, quoted(concl),
             quoted(desc), quoted(prev));
}

size_t pf_log_lines(const hf_env *e, const char *uid) {
    size_t l = 0, n = 0;
    char *d = hf_read(e, uid, "tarefas.log", &l);
    for (size_t i = 0; d != NULL && i < l; i++) n += d[i] == '\n';
    free(d);
    return n;
}

void pf_new_project(hf_env *e, const char *uid, char id_out[STORAGE_ID_LEN + 1]) {
    projects_result r = pf_project(e, uid,
                                   "{\"nome\":\"P\",\"escopo\":\"x\",\"inicio\":\"2026-12-01\","
                                   "\"prazo\":\"2026-12-31\"}",
                                   id_out, NULL);
    if (r != PROJECTS_OK) {
        fprintf(stderr, "pf_new_project: %s\n", projects_result_code(r));
        abort();
    }
}

/* Texto da resposta (consumida) ou do código de erro. */
static char *text_of(projects_result r, json_value *out) {
    char *t = r == PROJECTS_OK ? hf_text(out) : strdup(projects_result_code(r));
    json_free(out);
    return t;
}

char *pf_list_text(hf_env *e, const char *uid) {
    json_value *out = NULL;
    projects_result r = projects_list(e->p, uid, &out);
    return text_of(r, out);
}

char *pf_get_text(hf_env *e, const char *uid, const char *pid) {
    json_value *out = NULL;
    projects_result r = projects_get(e->p, uid, pid, &out);
    return text_of(r, out);
}

char *pf_tasks_text(hf_env *e, const char *uid, const tasks_filter *f) {
    json_value *out = NULL;
    projects_result r = tasks_list(e->p, uid, f, &out);
    return text_of(r, out);
}

char *pf_today_text(hf_env *e, const char *uid, const char *date) {
    json_value *out = NULL;
    projects_result r = projects_today(e->p, uid, hf_day(date), &out);
    return text_of(r, out);
}

char *pf_history_text(hf_env *e, const char *uid, const char *pid, const char *date) {
    json_value *out = NULL;
    projects_result r = projects_history(e->p, uid, pid, hf_day(date), &out);
    return text_of(r, out);
}

char *pf_task_text(hf_env *e, const char *uid, const char *tid) {
    json_value *out = NULL;
    char *t = NULL;
    if (tasks_list(e->p, uid, NULL, &out) != PROJECTS_OK) return NULL;
    const json_value *arr = json_object_get(out, "tarefas");
    for (size_t i = 0; t == NULL && i < json_array_len(arr); i++) {
        const json_value *it = json_array_get(arr, i);
        const char *id = json_string(json_object_get(it, "id"), NULL);
        if (id != NULL && strcmp(id, tid) == 0) t = hf_text(it);
    }
    json_free(out);
    return t;
}

/* Acrescenta a resposta (ou o código de erro) ao array de fotos. */
static void snap_add(json_value **arr, projects_result r, json_value *out) {
    if (r != PROJECTS_OK) {
        json_free(out);
        out = json_new_string(projects_result_code(r), strlen(projects_result_code(r)));
    }
    json_array_put(arr, out);
}

char *pf_snapshot(hf_env *e, const char *uid) {
    cal_day hoje = cal_from_unix_ms(atomic_load(&e->now_ms));
    json_value *arr = json_new_array(), *list = NULL, *out = NULL;
    projects_result r = projects_list(e->p, uid, &list);
    const json_value *ps = json_object_get(list, "projetos");
    for (size_t i = 0; r == PROJECTS_OK && i < json_array_len(ps); i++) {
        const char *pid = json_string(json_object_get(json_array_get(ps, i), "id"), NULL);
        projects_result g = projects_get(e->p, uid, pid, &out);
        snap_add(&arr, g, out);
        for (cal_day d = hoje - 8; d <= hoje + 4; d += 4) {
            g = projects_history(e->p, uid, pid, d, &out);
            snap_add(&arr, g, out);
        }
    }
    snap_add(&arr, r, list);
    r = tasks_list(e->p, uid, NULL, &out);
    snap_add(&arr, r, out);
    for (cal_day d = hoje - 5; d <= hoje + 10; d += 5) {
        r = projects_today(e->p, uid, d, &out);
        snap_add(&arr, r, out);
    }
    char *t = hf_text(arr);
    json_free(arr);
    return t;
}

bool pf_same_after_forget(hf_env *e, const char *uid) {
    char *a = pf_snapshot(e, uid);
    projects_test_forget(e->p, uid);
    char *b = pf_snapshot(e, uid);
    bool same = a != NULL && b != NULL && strcmp(a, b) == 0;
    if (!same)
        fprintf(stderr, "pf_same_after_forget:\n  antes:  %.900s\n  depois: %.900s\n",
                a ? a : "(NULL)", b ? b : "(NULL)");
    free(a);
    free(b);
    return same;
}

bool pf_file_is(const hf_env *e, const char *uid, const char *name, const char *bytes, size_t len) {
    size_t l = 0;
    char *d = hf_read(e, uid, name, &l);
    bool same = d != NULL && l == len && memcmp(d, bytes, len) == 0;
    free(d);
    return same;
}

int pf_seed_projects(hf_env *e, const char *uid, size_t n, size_t escopo_len) {
    char *escopo = malloc(escopo_len + 1), *buf = NULL;
    size_t len = 0;
    memset(escopo, 'x', escopo_len);
    escopo[escopo_len] = '\0';
    FILE *f = open_memstream(&buf, &len);
    fputs("{\"v\":1,\"projetos\":[", f);
    for (size_t i = 1; i <= n; i++)
        fprintf(f,
                "%s{\"id\":\"%016zx\",\"nome\":\"P%zu\",\"escopo\":\"%s\",\"inicio\":\"2026-01-01\","
                "\"prazo\":\"2026-12-31\",\"status\":\"ativo\",\"concluido_em\":null}",
                i > 1 ? "," : "", i, i, escopo);
    fputs("]}", f);
    fclose(f);
    int rc = hf_write(e, uid, "projetos.json", buf, len);
    free(buf);
    free(escopo);
    projects_test_forget(e->p, uid);
    return rc;
}
