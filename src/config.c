/*
 * config.c — catálogo de visualizações, configuração padrão, JSON ↔ user_config, leitura
 * tolerante e gravação atômica de users/<id>/config.json. Contratos em config.h; decisões em
 * specs/003-content-quiz-config/research.md (R4, R8).
 */
#include "config.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------------------------ */
/* Tabelas fixas                                                                         */

static const char *const VIEW_NAMES[VIEW_COUNT] = {"lista", "calendario", "linha_tempo"};

/* Catálogo (research R4): bit v = visualização v permitida; a de menor índice é o padrão. */
#define VB(v) (1u << (v))
static const unsigned AREA_VIEWS[AREA_COUNT] = {
    [AREA_TAREFAS] = VB(VIEW_LISTA),
    [AREA_PROJETOS] = VB(VIEW_LISTA),
    [AREA_HABITOS_CRIAR] = VB(VIEW_LISTA) | VB(VIEW_CALENDARIO) | VB(VIEW_LINHA_TEMPO),
    [AREA_HABITOS_PERDER] = VB(VIEW_LISTA) | VB(VIEW_CALENDARIO) | VB(VIEW_LINHA_TEMPO),
};
static const unsigned HABIT_VIEWS = VB(VIEW_LISTA) | VB(VIEW_CALENDARIO) | VB(VIEW_LINHA_TEMPO);

static const char *const FIELD_NAMES[CF_COUNT] = {
    "ordem_areas",
    "area_visivel.tarefas",   "area_visivel.projetos",
    "area_visivel.habitos_criar", "area_visivel.habitos_perder",
    "visualizacao.tarefas",   "visualizacao.projetos",
    "visualizacao.habitos_criar", "visualizacao.habitos_perder",
    "tema.paleta",            "tema.fonte",
    "tema.densidade",
};

static int index_of(const char *const *names, size_t n, const char *s, size_t len) {
    if (s == NULL) return -1;
    for (size_t i = 0; i < n; i++)
        if (strlen(names[i]) == len && memcmp(names[i], s, len) == 0) return (int)i;
    return -1;
}

const char *view_name(view_id v) { return (unsigned)v < VIEW_COUNT ? VIEW_NAMES[v] : NULL; }

int view_from_name(const char *s, size_t len) { return index_of(VIEW_NAMES, VIEW_COUNT, s, len); }

bool config_view_allowed(area_id a, view_id v) {
    return (unsigned)a < AREA_COUNT && (unsigned)v < VIEW_COUNT && (AREA_VIEWS[a] & VB(v)) != 0;
}

bool config_habit_view_allowed(view_id v) {
    return (unsigned)v < VIEW_COUNT && (HABIT_VIEWS & VB(v)) != 0;
}

view_id config_view_default(area_id a) {
    for (unsigned v = 0; v < VIEW_COUNT; v++)
        if (config_view_allowed(a, (view_id)v)) return (view_id)v;
    return VIEW_LISTA;
}

const char *config_field_name(config_field f) {
    return (unsigned)f < CF_COUNT ? FIELD_NAMES[f] : NULL;
}

int config_field_from_name(const char *s, size_t len) {
    return index_of(FIELD_NAMES, CF_COUNT, s, len);
}

const char *config_result_code(config_result r) {
    switch (r) {
    case CONFIG_OK: return "ok";
    case CONFIG_ERR_INVALID_BODY: return "invalid_body";
    case CONFIG_ERR_INVALID_AREAS: return "invalid_areas";
    case CONFIG_ERR_INVALID_VIEW: return "invalid_view";
    case CONFIG_ERR_INVALID_PALETTE: return "invalid_palette";
    case CONFIG_ERR_INVALID_FONT: return "invalid_font";
    case CONFIG_ERR_INVALID_DENSITY: return "invalid_density";
    case CONFIG_ERR_UNREADABLE: return "config_unreadable";
    default: return "internal";
    }
}

/* ------------------------------------------------------------------------------------ */
/* Struct                                                                                */

/* Cópia profunda de um json_value (serializa e lê de volta: ida e volta garantida por json.h). */
static json_value *json_clone(const json_value *v) {
    size_t len;
    char *text = json_serialize(v, &len);
    if (text == NULL) return NULL;
    json_value *r = json_parse(text, len, NULL, NULL);
    free(text);
    return r;
}

int config_default(const content *c, user_config *out) {
    memset(out, 0, sizeof *out);
    for (size_t a = 0; a < AREA_COUNT; a++) {
        out->ordem[a] = (area_id)a;
        out->visivel[a] = true;
        out->vis[a] = config_view_default((area_id)a);
    }
    content_defaults(c, &out->paleta, &out->fonte, &out->densidade);
    out->quiz_respostas = json_new_object();
    if (out->quiz_respostas == NULL) {
        errno = ENOMEM;
        return -1;
    }
    return 0;
}

void config_clear(user_config *cfg) {
    if (cfg == NULL) return;
    free(cfg->habitos);
    json_free(cfg->quiz_respostas);
    memset(cfg, 0, sizeof *cfg);
}

int config_copy(const user_config *src, user_config *dst) {
    *dst = *src;
    dst->habitos = NULL;
    dst->quiz_respostas = NULL;
    if (src->n_habitos > 0) {
        dst->habitos = malloc(src->n_habitos * sizeof *dst->habitos);
        if (dst->habitos == NULL) goto oom;
        memcpy(dst->habitos, src->habitos, src->n_habitos * sizeof *dst->habitos);
    }
    dst->quiz_respostas = src->quiz_respostas ? json_clone(src->quiz_respostas) : json_new_object();
    if (dst->quiz_respostas == NULL) goto oom;
    return 0;
oom:
    config_clear(dst);
    errno = ENOMEM;
    return -1;
}

bool config_field_equal(const user_config *a, const user_config *b, config_field f) {
    switch (f) {
    case CF_ORDEM_AREAS: return memcmp(a->ordem, b->ordem, sizeof a->ordem) == 0;
    case CF_VISIVEL_TAREFAS:
    case CF_VISIVEL_PROJETOS:
    case CF_VISIVEL_HAB_CRIAR:
    case CF_VISIVEL_HAB_PERDER: {
        size_t i = (size_t)(f - CF_VISIVEL_TAREFAS);
        return a->visivel[i] == b->visivel[i];
    }
    case CF_VIS_TAREFAS:
    case CF_VIS_PROJETOS:
    case CF_VIS_HAB_CRIAR:
    case CF_VIS_HAB_PERDER: {
        size_t i = (size_t)(f - CF_VIS_TAREFAS);
        return a->vis[i] == b->vis[i];
    }
    case CF_PALETA: return a->paleta == b->paleta;
    case CF_FONTE: return a->fonte == b->fonte;
    case CF_DENSIDADE: return a->densidade == b->densidade;
    default: return true;
    }
}

static json_value *jstr(const char *s) { return s ? json_new_string(s, strlen(s)) : NULL; }

static bool put(json_value *o, const char *k, json_value *v) {
    if (o == NULL || v == NULL || json_object_set(o, k, strlen(k), v) != 0) {
        json_free(v);
        return false;
    }
    return true;
}

static bool push(json_value *a, json_value *v) {
    if (a == NULL || v == NULL || json_array_append(a, v) != 0) {
        json_free(v);
        return false;
    }
    return true;
}

static json_value *done(json_value *o, bool ok) {
    if (!ok) {
        json_free(o);
        return NULL;
    }
    return o;
}

json_value *config_field_value(const content *c, const user_config *cfg, config_field f) {
    switch (f) {
    case CF_ORDEM_AREAS: {
        json_value *a = json_new_array();
        bool ok = a != NULL;
        for (size_t i = 0; ok && i < AREA_COUNT; i++) ok = push(a, jstr(area_name(cfg->ordem[i])));
        return done(a, ok);
    }
    case CF_VISIVEL_TAREFAS:
    case CF_VISIVEL_PROJETOS:
    case CF_VISIVEL_HAB_CRIAR:
    case CF_VISIVEL_HAB_PERDER: return json_new_bool(cfg->visivel[f - CF_VISIVEL_TAREFAS]);
    case CF_VIS_TAREFAS:
    case CF_VIS_PROJETOS:
    case CF_VIS_HAB_CRIAR:
    case CF_VIS_HAB_PERDER: return jstr(view_name(cfg->vis[f - CF_VIS_TAREFAS]));
    case CF_PALETA: return jstr(content_theme_id(c, (size_t)cfg->paleta));
    case CF_FONTE: return jstr(content_font_id(c, (size_t)cfg->fonte));
    case CF_DENSIDADE: return jstr(densidade_name(cfg->densidade));
    default: return NULL;
    }
}

config_result config_validate(const user_config *cfg) {
    bool seen[AREA_COUNT] = {false};
    bool any = false;
    for (size_t i = 0; i < AREA_COUNT; i++) {
        unsigned a = (unsigned)cfg->ordem[i];
        if (a >= AREA_COUNT || seen[a]) return CONFIG_ERR_INVALID_AREAS;
        seen[a] = true;
        any = any || cfg->visivel[i];
    }
    if (!any) return CONFIG_ERR_INVALID_AREAS;
    for (size_t a = 0; a < AREA_COUNT; a++)
        if (!config_view_allowed((area_id)a, cfg->vis[a])) return CONFIG_ERR_INVALID_VIEW;
    for (size_t i = 0; i < cfg->n_habitos; i++)
        if (!config_habit_view_allowed(cfg->habitos[i].vis)) return CONFIG_ERR_INVALID_VIEW;
    return CONFIG_OK;
}

/* ------------------------------------------------------------------------------------ */
/* Serialização                                                                          */

json_value *config_to_json(const content *c, const user_config *cfg) {
    json_value *doc = json_new_object();
    bool ok = put(doc, "v", json_new_number(1));

    json_value *areas = json_new_array();
    for (size_t i = 0; ok && areas != NULL && i < AREA_COUNT; i++) {
        area_id a = cfg->ordem[i];
        json_value *o = json_new_object();
        bool k = put(o, "id", jstr(area_name(a))) && put(o, "visivel", json_new_bool(cfg->visivel[a])) &&
                 put(o, "visualizacao", jstr(view_name(cfg->vis[a])));
        ok = push(areas, done(o, k));
    }
    ok = ok && areas != NULL;
    if (!ok) json_free(areas);
    else ok = put(doc, "areas", areas);

    json_value *hv = json_new_object();
    for (size_t i = 0; ok && hv != NULL && i < cfg->n_habitos; i++)
        ok = put(hv, cfg->habitos[i].id, jstr(view_name(cfg->habitos[i].vis)));
    ok = ok && hv != NULL;
    if (!ok) json_free(hv);
    else ok = put(doc, "visualizacoes_habitos", hv);

    if (ok) {
        json_value *tema = json_new_object();
        bool k = put(tema, "paleta", jstr(content_theme_id(c, (size_t)cfg->paleta))) &&
                 put(tema, "fonte", jstr(content_font_id(c, (size_t)cfg->fonte))) &&
                 put(tema, "densidade", jstr(densidade_name(cfg->densidade)));
        ok = put(doc, "tema", done(tema, k));
    }
    ok = ok && put(doc, "quiz_concluido", json_new_bool(cfg->quiz_concluido));
    ok = ok && put(doc, "quiz_respostas", cfg->quiz_respostas ? json_clone(cfg->quiz_respostas)
                                                              : json_new_object());
    return done(doc, ok);
}

/* ------------------------------------------------------------------------------------ */
/* Visualizações por hábito                                                              */

static int habit_cmp(const void *a, const void *b) {
    return strcmp(((const config_habit_view *)a)->id, ((const config_habit_view *)b)->id);
}

/* ------------------------------------------------------------------------------------ */
/* PUT (estrito)                                                                         */

static const char *path_fmt(char *buf, size_t cap, const char *fmt, size_t i, const char *suffix) {
    if (buf == NULL || cap == 0) return "areas";
    snprintf(buf, cap, fmt, i, suffix);
    return buf;
}

static bool str_of(const json_value *v, const char **s, size_t *len) {
    if (v == NULL || json_type_of(v) != JSON_STRING) return false;
    *s = json_string(v, len);
    return true;
}

config_result config_from_put(const content *c, const json_value *body, user_config *out,
                              char *field_buf, size_t fcap, const char **campo) {
    memset(out, 0, sizeof *out);
    *campo = NULL;
    config_result r = CONFIG_OK;
    const json_value *areas, *hv, *tema, *tp, *tf, *td;

    /* 1. invalid_body: blocos presentes e com o tipo certo. */
    if (body == NULL || json_type_of(body) != JSON_OBJECT) return CONFIG_ERR_INVALID_BODY;
    areas = json_object_get(body, "areas");
    hv = json_object_get(body, "visualizacoes_habitos");
    tema = json_object_get(body, "tema");
    if (areas == NULL || json_type_of(areas) != JSON_ARRAY) {
        *campo = "areas";
        return CONFIG_ERR_INVALID_BODY;
    }
    if (hv == NULL || json_type_of(hv) != JSON_OBJECT) {
        *campo = "visualizacoes_habitos";
        return CONFIG_ERR_INVALID_BODY;
    }
    if (tema == NULL || json_type_of(tema) != JSON_OBJECT) {
        *campo = "tema";
        return CONFIG_ERR_INVALID_BODY;
    }
    tp = json_object_get(tema, "paleta");
    tf = json_object_get(tema, "fonte");
    td = json_object_get(tema, "densidade");
    if (tp == NULL || json_type_of(tp) != JSON_STRING) {
        *campo = "tema.paleta";
        return CONFIG_ERR_INVALID_BODY;
    }
    if (tf == NULL || json_type_of(tf) != JSON_STRING) {
        *campo = "tema.fonte";
        return CONFIG_ERR_INVALID_BODY;
    }
    if (td == NULL || json_type_of(td) != JSON_STRING) {
        *campo = "tema.densidade";
        return CONFIG_ERR_INVALID_BODY;
    }

    /* 2. invalid_areas. */
    if (json_array_len(areas) != AREA_COUNT) {
        *campo = "areas";
        return CONFIG_ERR_INVALID_AREAS;
    }
    user_config u;
    memset(&u, 0, sizeof u);
    bool seen[AREA_COUNT] = {false}, any = false;
    for (size_t i = 0; i < AREA_COUNT; i++) {
        const json_value *it = json_array_get(areas, i);
        if (json_type_of(it) != JSON_OBJECT) {
            *campo = path_fmt(field_buf, fcap, "areas[%zu]%s", i, "");
            return CONFIG_ERR_INVALID_AREAS;
        }
        const char *s;
        size_t len;
        int a = str_of(json_object_get(it, "id"), &s, &len) ? area_from_name(s, len) : -1;
        if (a < 0 || seen[a]) {
            *campo = path_fmt(field_buf, fcap, "areas[%zu]%s", i, ".id");
            return CONFIG_ERR_INVALID_AREAS;
        }
        seen[a] = true;
        const json_value *vis = json_object_get(it, "visivel");
        if (vis == NULL || json_type_of(vis) != JSON_BOOL) {
            *campo = path_fmt(field_buf, fcap, "areas[%zu]%s", i, ".visivel");
            return CONFIG_ERR_INVALID_AREAS;
        }
        u.ordem[i] = (area_id)a;
        u.visivel[a] = json_bool(vis);
        any = any || u.visivel[a];
    }
    if (!any) {
        *campo = "areas";
        return CONFIG_ERR_INVALID_AREAS;
    }

    /* 3. invalid_view: por área e por hábito. */
    for (size_t i = 0; i < AREA_COUNT; i++) {
        const json_value *it = json_array_get(areas, i);
        const char *s;
        size_t len;
        int v = str_of(json_object_get(it, "visualizacao"), &s, &len) ? view_from_name(s, len) : -1;
        if (v < 0 || !config_view_allowed(u.ordem[i], (view_id)v)) {
            *campo = path_fmt(field_buf, fcap, "areas[%zu]%s", i, ".visualizacao");
            return CONFIG_ERR_INVALID_VIEW;
        }
        u.vis[u.ordem[i]] = (view_id)v;
    }
    size_t nh = json_object_len(hv);
    if (nh > CONFIG_HABITS_MAX) {
        *campo = "visualizacoes_habitos";
        return CONFIG_ERR_INVALID_VIEW;
    }
    for (size_t i = 0; i < nh; i++) {
        size_t klen;
        const char *k = json_object_key_at(hv, i, &klen);
        if (klen != STORAGE_ID_LEN || !storage_valid_id(k)) {
            *campo = "visualizacoes_habitos";
            return CONFIG_ERR_INVALID_VIEW;
        }
        const char *s;
        size_t len;
        int v = str_of(json_object_value_at(hv, i), &s, &len) ? view_from_name(s, len) : -1;
        if (v < 0 || !config_habit_view_allowed((view_id)v)) {
            if (field_buf != NULL && fcap > 0) {
                snprintf(field_buf, fcap, "visualizacoes_habitos.%s", k);
                *campo = field_buf;
            } else {
                *campo = "visualizacoes_habitos";
            }
            return CONFIG_ERR_INVALID_VIEW;
        }
    }

    /* 4–6. paleta, fonte, densidade. */
    const char *s;
    size_t len;
    str_of(tp, &s, &len);
    if ((u.paleta = content_theme_find(c, s, len)) < 0) {
        *campo = "tema.paleta";
        return CONFIG_ERR_INVALID_PALETTE;
    }
    str_of(tf, &s, &len);
    if ((u.fonte = content_font_find(c, s, len)) < 0) {
        *campo = "tema.fonte";
        return CONFIG_ERR_INVALID_FONT;
    }
    str_of(td, &s, &len);
    int d = densidade_from_name(s, len);
    if (d < 0) {
        *campo = "tema.densidade";
        return CONFIG_ERR_INVALID_DENSITY;
    }
    u.densidade = (densidade_id)d;

    /* Válido: aloca as partes dinâmicas. */
    if (nh > 0) {
        u.habitos = malloc(nh * sizeof *u.habitos);
        if (u.habitos == NULL) goto oom;
        for (size_t i = 0; i < nh; i++) {
            const char *k = json_object_key_at(hv, i, NULL);
            memcpy(u.habitos[i].id, k, STORAGE_ID_LEN + 1);
            str_of(json_object_value_at(hv, i), &s, &len);
            u.habitos[i].vis = (view_id)view_from_name(s, len);
        }
        u.n_habitos = nh;
        qsort(u.habitos, nh, sizeof *u.habitos, habit_cmp);
    }
    u.quiz_respostas = json_new_object();
    if (u.quiz_respostas == NULL) goto oom;
    *out = u;
    return r;
oom:
    config_clear(&u);
    errno = ENOMEM;
    return CONFIG_ERR_INTERNAL;
}

/* ------------------------------------------------------------------------------------ */
/* Leitura (tolerante) e gravação                                                        */

static bool well_formed_id(const char *s, size_t len) {
    if (len == 0 || len > CONTENT_ID_MAX || strlen(s) != len) return false;
    for (size_t i = 0; i < len; i++) {
        char ch = s[i];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_')) return false;
    }
    return true;
}

static void warn(FILE *log, const char *user_id, const char *what, const char *s) {
    if (log != NULL)
        fprintf(log, "aviso: users/%s/config.json: %s desconhecida \"%s\"; usando o padrão\n",
                user_id, what, s);
}

/* Estrutura de doc → *u (já com o padrão). Devolve NULL ou o motivo da ilegibilidade. */
static const char *parse_doc(const content *c, const json_value *doc, const char *user_id,
                             FILE *log, user_config *u) {
    const json_value *areas = json_object_get(doc, "areas");
    if (areas == NULL || json_type_of(areas) != JSON_ARRAY || json_array_len(areas) != AREA_COUNT)
        return "\"areas\" deve listar as 4 áreas";
    bool seen[AREA_COUNT] = {false}, any = false;
    for (size_t i = 0; i < AREA_COUNT; i++) {
        const json_value *it = json_array_get(areas, i);
        if (json_type_of(it) != JSON_OBJECT) return "item de \"areas\" não é objeto";
        const char *s;
        size_t len;
        int a = str_of(json_object_get(it, "id"), &s, &len) ? area_from_name(s, len) : -1;
        if (a < 0) return "área desconhecida";
        if (seen[a]) return "área repetida";
        seen[a] = true;
        const json_value *vis = json_object_get(it, "visivel");
        if (vis == NULL || json_type_of(vis) != JSON_BOOL) return "\"visivel\" deve ser booleano";
        if (!str_of(json_object_get(it, "visualizacao"), &s, &len) || !well_formed_id(s, len))
            return "\"visualizacao\" inválida";
        u->ordem[i] = (area_id)a;
        u->visivel[a] = json_bool(vis);
        any = any || u->visivel[a];
        int v = view_from_name(s, len);
        if (v >= 0 && config_view_allowed((area_id)a, (view_id)v)) {
            u->vis[a] = (view_id)v;
        } else {
            u->vis[a] = config_view_default((area_id)a);
            warn(log, user_id, "visualização", s);
        }
    }
    if (!any) return "nenhuma área visível";

    const json_value *hv = json_object_get(doc, "visualizacoes_habitos");
    if (hv == NULL || json_type_of(hv) != JSON_OBJECT) return "\"visualizacoes_habitos\" inválido";
    size_t nh = json_object_len(hv);
    if (nh > CONFIG_HABITS_MAX) return "visualizações por hábito demais";
    if (nh > 0) {
        u->habitos = malloc(nh * sizeof *u->habitos);
        if (u->habitos == NULL) return NULL; /* tratado pelo chamador como falta de memória */
    }
    for (size_t i = 0; i < nh; i++) {
        size_t klen, len;
        const char *k = json_object_key_at(hv, i, &klen);
        const char *s;
        if (klen != STORAGE_ID_LEN || !storage_valid_id(k)) return "id de hábito inválido";
        if (!str_of(json_object_value_at(hv, i), &s, &len) || !well_formed_id(s, len))
            return "visualização de hábito inválida";
        int v = view_from_name(s, len);
        if (v < 0 || !config_habit_view_allowed((view_id)v)) {
            warn(log, user_id, "visualização", s);
            continue; /* sem entrada = padrão do hábito */
        }
        memcpy(u->habitos[u->n_habitos].id, k, STORAGE_ID_LEN + 1);
        u->habitos[u->n_habitos].vis = (view_id)v;
        u->n_habitos++;
    }
    if (u->n_habitos > 0) qsort(u->habitos, u->n_habitos, sizeof *u->habitos, habit_cmp);

    const json_value *tema = json_object_get(doc, "tema");
    if (tema == NULL || json_type_of(tema) != JSON_OBJECT) return "\"tema\" inválido";
    const char *s;
    size_t len;
    if (!str_of(json_object_get(tema, "paleta"), &s, &len) || !well_formed_id(s, len))
        return "\"tema.paleta\" inválido";
    int i = content_theme_find(c, s, len);
    if (i >= 0) u->paleta = i;
    else warn(log, user_id, "paleta", s);
    if (!str_of(json_object_get(tema, "fonte"), &s, &len) || !well_formed_id(s, len))
        return "\"tema.fonte\" inválido";
    i = content_font_find(c, s, len);
    if (i >= 0) u->fonte = i;
    else warn(log, user_id, "fonte", s);
    if (!str_of(json_object_get(tema, "densidade"), &s, &len) || !well_formed_id(s, len))
        return "\"tema.densidade\" inválido";
    i = densidade_from_name(s, len);
    if (i >= 0) u->densidade = (densidade_id)i;
    else warn(log, user_id, "densidade", s);

    const json_value *qc = json_object_get(doc, "quiz_concluido");
    if (qc == NULL || json_type_of(qc) != JSON_BOOL) return "\"quiz_concluido\" inválido";
    u->quiz_concluido = json_bool(qc);
    const json_value *qr = json_object_get(doc, "quiz_respostas");
    if (qr == NULL || json_type_of(qr) != JSON_OBJECT) return "\"quiz_respostas\" inválido";
    return NULL;
}

config_result config_load(const content *c, storage *st, const char *user_id, FILE *log,
                          user_config *out, bool *exists) {
    memset(out, 0, sizeof *out);
    if (exists) *exists = false;
    json_value *doc = NULL;
    if (storage_doc_read(st, user_id, "config.json", &doc) != 0) {
        int e = errno;
        if (e == ENOENT) {
            if (config_default(c, out) != 0) return CONFIG_ERR_INTERNAL;
            return CONFIG_OK;
        }
        if (e == EINVAL) {
            if (log != NULL)
                fprintf(log, "aviso: users/%s/config.json ilegível: %s\n", user_id,
                        storage_last_error()[0] ? storage_last_error() : "JSON inválido");
            return CONFIG_ERR_UNREADABLE;
        }
        errno = e;
        return CONFIG_ERR_INTERNAL;
    }
    user_config u;
    if (config_default(c, &u) != 0) {
        json_free(doc);
        return CONFIG_ERR_INTERNAL;
    }
    json_free(u.quiz_respostas);
    u.quiz_respostas = NULL;
    const char *why = parse_doc(c, doc, user_id, log, &u);
    if (why == NULL && json_object_len(json_object_get(doc, "visualizacoes_habitos")) > 0 &&
        u.habitos == NULL) {
        json_free(doc);
        config_clear(&u);
        errno = ENOMEM;
        return CONFIG_ERR_INTERNAL;
    }
    if (why != NULL) {
        if (log != NULL) fprintf(log, "aviso: users/%s/config.json ilegível: %s\n", user_id, why);
        json_free(doc);
        config_clear(&u);
        return CONFIG_ERR_UNREADABLE;
    }
    u.quiz_respostas = json_clone(json_object_get(doc, "quiz_respostas"));
    json_free(doc);
    if (u.quiz_respostas == NULL) {
        config_clear(&u);
        errno = ENOMEM;
        return CONFIG_ERR_INTERNAL;
    }
    *out = u;
    if (exists) *exists = true;
    return CONFIG_OK;
}

config_result config_save(const content *c, storage *st, const char *user_id,
                          const user_config *cfg) {
    json_value *doc = config_to_json(c, cfg);
    if (doc == NULL) {
        errno = ENOMEM;
        return CONFIG_ERR_INTERNAL;
    }
    int rc = storage_doc_write(st, user_id, "config.json", doc);
    int e = errno;
    json_free(doc);
    errno = e;
    return rc == 0 ? CONFIG_OK : CONFIG_ERR_INTERNAL;
}
