/*
 * habits_fixture.c — ambiente de testes de hábitos. Contratos em habits_fixture.h.
 */
#include "habits_fixture.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int64_t hf_clock(void *ctx) {
    hf_env *e = ctx;
    return atomic_load(&e->now_ms);
}

cal_day hf_day(const char *date) {
    cal_day d;
    if (!cal_parse(date, strlen(date), &d)) {
        fprintf(stderr, "hf_day: data inválida no teste: %s\n", date);
        abort();
    }
    return d;
}

void hf_set_ms(hf_env *e, int64_t ms) { atomic_store(&e->now_ms, ms); }

void hf_set_day(hf_env *e, const char *date) {
    hf_set_ms(e, (int64_t)hf_day(date) * 86400000 + 12 * 3600000);
}

int hf_open(hf_env *e) {
    memset(e, 0, sizeof *e);
    hf_set_day(e, "2026-12-20");
    e->log = open_memstream(&e->logbuf, &e->loglen);
    if (e->log == NULL) return -1;
    e->env.base = fx_data_dir_new();
    if (e->env.base == NULL) return -1;
    snprintf(e->env.dir, sizeof e->env.dir, "%s/d", e->env.base);
    char err[256];
    if (storage_open(e->env.dir, e->log, &e->env.st, NULL, err, sizeof err) != 0) {
        fprintf(stderr, "hf_open: %s\n", err);
        return -1;
    }
    auth_config cfg;
    af_config(&cfg, &e->env, false);
    if (auth_open(&cfg, e->env.st, &e->env.a, err, sizeof err) != 0) {
        fprintf(stderr, "hf_open: %s\n", err);
        return -1;
    }
    if (projects_open(e->env.st, hf_clock, e, &e->p) != 0) {
        fprintf(stderr, "hf_open: projects_open: %s\n", strerror(errno));
        return -1;
    }
    if (habits_open(e->env.st, e->p, hf_clock, e, &e->h) != 0) {
        fprintf(stderr, "hf_open: habits_open: %s\n", strerror(errno));
        return -1;
    }
    return 0;
}

int hf_serve(hf_env *e) {
    auth_user u;
    if (af_add_user(&e->env, "ana", HF_PW, &u) != AUTH_OK) return -1;
    memcpy(e->ana, u.id, sizeof e->ana);
    if (af_add_user(&e->env, "bia", HF_PW, &u) != AUTH_OK) return -1;
    memcpy(e->bia, u.id, sizeof e->bia);
    if (fixture_create(&e->fx) != 0) return -1;
    server_config sc;
    server_config_default(&sc);
    sc.port = 0;
    sc.log = NULL;
    sc.web_root = e->fx.web_root;
    sc.vendor_root = e->fx.vendor_root;
    sc.read_timeout_ms = 2000;
    sc.request_deadline_ms = 4000;
    sc.auth = e->env.a;
    sc.storage = e->env.st;
    sc.habits = e->h;
    sc.projects = e->p;
    if (server_start(&sc, &e->srv) != 0) return -1;
    e->port = server_port(e->srv);
    if (!af_login_cookie(&e->env, e->port, "ana", HF_PW, e->ana_cookie)) return -1;
    if (!af_login_cookie(&e->env, e->port, "bia", HF_PW, e->bia_cookie)) return -1;
    return 0;
}

void hf_close(hf_env *e) {
    if (e->srv != NULL) {
        server_stop(e->srv);
        fixture_destroy(&e->fx);
    }
    habits_close(e->h);
    projects_close(e->p);
    af_close(&e->env);
    if (e->log != NULL) fclose(e->log);
    free(e->logbuf);
    memset(e, 0, sizeof *e);
}

int hf_new_user(hf_env *e, char uid[STORAGE_ID_LEN + 1]) {
    if (storage_new_id(uid) != 0) return -1;
    return storage_user_create(e->env.st, uid);
}

json_value *hf_parse(const char *text) {
    json_value *v = json_parse(text, strlen(text), NULL, NULL);
    if (v == NULL) {
        fprintf(stderr, "hf_parse: JSON inválido no teste: %s\n", text);
        abort();
    }
    return v;
}

char *hf_text(const json_value *v) {
    if (v == NULL) return NULL;
    size_t len;
    return json_serialize(v, &len);
}

static void copy_id(const json_value *out, const char *key, char id_out[STORAGE_ID_LEN + 1]) {
    if (id_out == NULL) return;
    id_out[0] = '\0';
    const json_value *id = json_object_get(json_object_get(out, key), "id");
    size_t n;
    const char *s = id ? json_string(id, &n) : NULL;
    if (s != NULL && n == STORAGE_ID_LEN) memcpy(id_out, s, STORAGE_ID_LEN + 1);
}

habits_result hf_create(hf_env *e, const char *uid, const char *body,
                        char id_out[STORAGE_ID_LEN + 1]) {
    json_value *b = hf_parse(body), *out = NULL;
    habits_result r = habits_create(e->h, uid, b, &out, NULL);
    copy_id(out, "habito", id_out);
    json_free(b);
    json_free(out);
    return r;
}

habits_result hf_update(hf_env *e, const char *uid, const char *hid, const char *body,
                        habits_error *e_out) {
    json_value *b = hf_parse(body), *out = NULL;
    habits_error err = {{0}};
    habits_result r = habits_update(e->h, uid, hid, b, &out, &err);
    if (e_out != NULL) *e_out = err;
    json_free(b);
    json_free(out);
    return r;
}

habits_result hf_add(hf_env *e, const char *uid, const char *hid, const char *body,
                     char id_out[STORAGE_ID_LEN + 1]) {
    json_value *b = hf_parse(body), *out = NULL;
    habits_result r = habits_entry_add(e->h, uid, hid, b, &out, NULL);
    copy_id(out, "registro", id_out);
    json_free(b);
    json_free(out);
    return r;
}

habits_result hf_entry_put(hf_env *e, const char *uid, const char *eid, const char *body) {
    json_value *b = hf_parse(body), *out = NULL;
    habits_result r = habits_entry_update(e->h, uid, eid, b, &out, NULL);
    json_free(b);
    json_free(out);
    return r;
}

/* Acrescenta a resposta (ou o código de erro) ao array de fotos. */
static void snap_add(json_value **arr, habits_result r, json_value *out) {
    if (r != HABITS_OK) {
        json_free(out);
        out = json_new_string(habits_result_code(r), strlen(habits_result_code(r)));
    }
    json_array_put(arr, out);
}

char *hf_snapshot(hf_env *e, const char *uid) {
    cal_day today = cal_from_unix_ms(atomic_load(&e->now_ms));
    cal_day from = today - 364, to = today + 1;
    json_value *arr = json_new_array(), *list = NULL, *out = NULL;
    habits_result r = habits_list(e->h, uid, &list);
    if (r != HABITS_OK) {
        json_free(arr);
        json_free(list);
        return NULL;
    }
    r = habits_today(e->h, uid, today, &out);
    snap_add(&arr, r, out);
    r = habits_today(e->h, uid, today - 1, &out);
    snap_add(&arr, r, out);
    const json_value *hs = json_object_get(list, "habitos");
    for (size_t i = 0; i < json_array_len(hs); i++) {
        const char *hid = json_string(json_object_get(json_array_get(hs, i), "id"), NULL);
        r = habits_entries(e->h, uid, hid, NULL, NULL, &out);
        snap_add(&arr, r, out);
        r = habits_calendar(e->h, uid, hid, from, to, today, &out);
        snap_add(&arr, r, out);
        r = habits_series(e->h, uid, hid, CAL_WEEK, from, to, NULL, &out);
        snap_add(&arr, r, out);
        r = habits_series(e->h, uid, hid, CAL_MONTH, from, to, NULL, &out);
        snap_add(&arr, r, out);
    }
    json_array_put(&arr, list);
    char *text = hf_text(arr);
    json_free(arr);
    return text;
}

bool hf_same_after_forget(hf_env *e, const char *uid) {
    char *a = hf_snapshot(e, uid);
    habits_test_forget(e->h, uid);
    char *b = hf_snapshot(e, uid);
    bool same = a != NULL && b != NULL && strcmp(a, b) == 0;
    if (!same)
        fprintf(stderr, "hf_same_after_forget:\n  antes:  %.600s\n  depois: %.600s\n",
                a ? a : "(NULL)", b ? b : "(NULL)");
    free(a);
    free(b);
    return same;
}

size_t hf_log_mark(hf_env *e) {
    fflush(e->log);
    return e->loglen;
}

const char *hf_log_since(hf_env *e, size_t mark) {
    fflush(e->log);
    return e->logbuf != NULL && mark <= e->loglen ? e->logbuf + mark : "";
}

void hf_path(const hf_env *e, const char *uid, const char *name, char *out, size_t cap) {
    snprintf(out, cap, "%s/users/%s/%s", e->env.dir, uid, name);
}

char *hf_read(const hf_env *e, const char *uid, const char *name, size_t *len) {
    char p[512];
    hf_path(e, uid, name, p, sizeof p);
    return fx_read_file(p, len);
}

int hf_write(const hf_env *e, const char *uid, const char *name, const void *bytes, size_t len) {
    char p[512];
    hf_path(e, uid, name, p, sizeof p);
    return fx_write_file(p, bytes, len);
}

int hf_append(const hf_env *e, const char *uid, const char *name, const char *text) {
    char p[512];
    hf_path(e, uid, name, p, sizeof p);
    FILE *f = fopen(p, "ab");
    if (f == NULL) return -1;
    size_t n = strlen(text);
    int rc = fwrite(text, 1, n, f) == n ? 0 : -1;
    if (fclose(f) != 0) rc = -1;
    return rc;
}

int hf_truncate(const hf_env *e, const char *uid, const char *name, size_t len) {
    char p[512];
    hf_path(e, uid, name, p, sizeof p);
    return truncate(p, (off_t)len);
}

net_response *hf_req(uint16_t port, const char *method, const char *target, const char *ctype,
                     const char *body, const char *cookie) {
    size_t blen = body ? strlen(body) : 0;
    size_t cap = 1024 + strlen(target) + blen + (cookie ? strlen(cookie) : 0);
    char *buf = malloc(cap);
    if (buf == NULL) return NULL;
    int n = snprintf(buf, cap, "%s %s HTTP/1.1\r\nHost: h\r\n", method, target);
    if (ctype) n += snprintf(buf + n, cap - (size_t)n, "Content-Type: %s\r\n", ctype);
    if (cookie) n += snprintf(buf + n, cap - (size_t)n, "Cookie: %s\r\n", cookie);
    if (body || strcmp(method, "POST") == 0 || strcmp(method, "PUT") == 0)
        n += snprintf(buf + n, cap - (size_t)n, "Content-Length: %zu\r\n", blen);
    n += snprintf(buf + n, cap - (size_t)n, "\r\n%s", body ? body : "");
    net_response *r = net_request(port, buf, (size_t)n);
    free(buf);
    return r;
}

json_value *hf_body(const net_response *r) {
    if (r == NULL || r->body == NULL || r->body_len == 0) return NULL;
    return json_parse(r->body, r->body_len, NULL, NULL);
}
