/*
 * projects.c — estado por usuário, regras, persistência e leituras de projetos e tarefas.
 * Contratos em projects.h; decisões em specs/005-projects-tasks/research.md (R4 a R10).
 *
 * Estado de um usuário (data-model.md, "Estado em memória"):
 * - projs: projetos em ordem de criação (igual a projetos.json); a posição nunca muda, e é por ela
 *   que tarefas e transições citam o projeto;
 * - tasks: tarefas em ordem de criação, cada uma com o estado atual e as transições (criação e
 *   mudanças de status ou projeto), em ordem de data;
 * - tab: dispersão ID → tarefa.
 * Projetos e tarefas são carregados em duas etapas: listar projetos e validar o vínculo de um
 * hábito só precisam de projetos.json; o resto também precisa de tarefas.log.
 */
#include "projects.h"

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "domain_util.h"
#include "measures.h"

#define DOC_NAME "projetos.json"
#define LOG_NAME "tarefas.log"
#define NAME_MAX_CHARS 100
#define SCOPE_MAX_CHARS 4000
#define TITLE_MAX_CHARS 200
#define DOC_MAX JSON_DEFAULT_MAX_SIZE
#define ID_LEN STORAGE_ID_LEN

typedef enum { PROJ_ATIVO, PROJ_CONCLUIDO, PROJ_ABANDONADO, PROJ_STATUS_COUNT } proj_status;

static const char *const proj_status_names[] = {"ativo", "concluido", "abandonado"};

typedef struct {
    char id[ID_LEN + 1];
    json_value *nome, *escopo; /* strings aparadas */
    cal_day inicio, prazo;
    proj_status status;
    char concluido[CAL_MOMENT_LEN + 1]; /* "" = nulo */
} proj;

static const char *const task_status_names[] = {"aberta", "concluida", "descartada"};
#define TASK_STATUS_COUNT 3

typedef enum { EV_NENHUM, EV_CRIAR, EV_EDITAR, EV_CONCLUIR, EV_REABRIR, EV_DESCARTAR, EV_MOVER } event_kind;

static const char *const event_names[] = {"",        "criar",     "editar", "concluir",
                                          "reabrir", "descartar", "mover"};

/* Parte mutável de uma tarefa: o que um evento pode mudar. */
typedef struct {
    json_value *titulo; /* string aparada */
    size_t projeto;     /* índice em projs ou SCOPE_NO_PROJECT */
    task_status status;
    cal_day data; /* data_evento do último evento */
    char concluida[CAL_MOMENT_LEN + 1], descartada[CAL_MOMENT_LEN + 1]; /* "" = nulo */
    bool tem_prevista;
    cal_day prevista;
} task_def;

typedef struct {
    char id[ID_LEN + 1];
    uint64_t key;
    char criada[CAL_MOMENT_LEN + 1];
    task_def d;
    scope_transition *trans; /* a primeira é a criação */
    size_t ntrans, captrans;
} task;

typedef struct user_state {
    char uid[ID_LEN + 1];
    bool projects_loaded, tasks_loaded;
    proj *projs;
    size_t np, capp;
    task *tasks;
    size_t nt, capt;
    size_t *tab; /* endereçamento aberto: índice em tasks + 1, 0 = livre; potência de 2, ocupação ≤ 1/2 */
    size_t tabcap;
    struct user_state *next;
} user_state;

struct projects {
    storage *st;
    projects_clock clock;
    void *ctx;
    pthread_mutex_t reg; /* projects_reg: protege só `users`; sempre folha */
    user_state *users;
};

/* ------------------------------------------------------------------------------------ */
/* Resultados                                                                            */

static const struct {
    const char *code;
    int status;
} results[] = {
    [PROJECTS_OK] = {"ok", 200},
    [PROJECTS_ERR_INVALID_BODY] = {"invalid_body", 400},
    [PROJECTS_ERR_INVALID_NAME] = {"invalid_name", 400},
    [PROJECTS_ERR_INVALID_SCOPE] = {"invalid_scope", 400},
    [PROJECTS_ERR_INVALID_TITLE] = {"invalid_title", 400},
    [PROJECTS_ERR_INVALID_STATUS] = {"invalid_status", 400},
    [PROJECTS_ERR_INVALID_PROJECT] = {"invalid_project", 400},
    [PROJECTS_ERR_INVALID_DATE] = {"invalid_date", 400},
    [PROJECTS_ERR_INVALID_DEADLINE] = {"invalid_deadline", 400},
    [PROJECTS_ERR_INVALID_RANGE] = {"invalid_range", 400},
    [PROJECTS_ERR_INVALID_QUERY] = {"invalid_query", 400},
    [PROJECTS_ERR_PROJECT_NOT_FOUND] = {"project_not_found", 404},
    [PROJECTS_ERR_TASK_NOT_FOUND] = {"task_not_found", 404},
    [PROJECTS_ERR_LIMIT_REACHED] = {"limit_reached", 409},
    [PROJECTS_ERR_PROJECTS_UNREADABLE] = {"projects_unreadable", 500},
    [PROJECTS_ERR_TASKS_UNREADABLE] = {"tasks_unreadable", 500},
    [PROJECTS_ERR_INTERNAL] = {"internal", 500},
};

const char *projects_result_code(projects_result r) {
    return (unsigned)r <= PROJECTS_ERR_INTERNAL ? results[r].code : "internal";
}

int projects_result_status(projects_result r) {
    return (unsigned)r <= PROJECTS_ERR_INTERNAL ? results[r].status : 500;
}

static projects_result fail(projects_error *e, projects_result r, const char *campo) {
    if (e != NULL) snprintf(e->campo, sizeof e->campo, "%s", campo);
    return r;
}

static void warn(projects *p, const char *uid, const char *fmt, ...) {
    FILE *log = storage_log(p->st);
    if (log == NULL) return;
    char msg[384];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    fprintf(log, "notchlog: aviso: users/%s/%s\n", uid, msg);
    fflush(log);
}

/* ------------------------------------------------------------------------------------ */
/* Campos comuns                                                                         */

static bool get_date(const json_value *v, cal_day *out) {
    size_t n;
    const char *s = json_string(v, &n);
    return s != NULL && cal_parse(s, n, out);
}

/* Momento gravado: null vira "". false se ausente ou malformado. */
static bool get_moment(const json_value *v, char out[CAL_MOMENT_LEN + 1]) {
    out[0] = '\0';
    if (v == NULL) return false;
    if (json_type_of(v) == JSON_NULL) return true;
    size_t n;
    const char *s = json_string(v, &n);
    if (s == NULL || !cal_valid_moment(s, n)) return false;
    memcpy(out, s, CAL_MOMENT_LEN + 1);
    return true;
}

/* Índice de v em names[0..n), ou −1. */
static int name_index(const json_value *v, const char *const *names, int n) {
    for (int i = 0; i < n; i++)
        if (du_is_text(v, names[i])) return i;
    return -1;
}

/* ------------------------------------------------------------------------------------ */
/* Projeto: corpo ↔ struct                                                               */

static void proj_free(proj *pr) {
    json_free(pr->nome);
    json_free(pr->escopo);
    pr->nome = pr->escopo = NULL;
}

/*
 * Valida o corpo de um projeto na precedência de contracts/http-projects.md e preenche *pr (posse
 * do chamador → proj_free; zerado em erro). need_status: PUT e leitura do arquivo; senão, `ativo`.
 */
static projects_result parse_proj(const json_value *b, bool need_status, proj *pr,
                                  projects_error *e) {
    memset(pr, 0, sizeof *pr);
    if (b == NULL || json_type_of(b) != JSON_OBJECT) return fail(e, PROJECTS_ERR_INVALID_BODY, "");
    static const char *const required[] = {"nome", "escopo", "inicio", "prazo", "status"};
    for (int i = 0; i < (need_status ? 5 : 4); i++)
        if (json_object_get(b, required[i]) == NULL)
            return fail(e, PROJECTS_ERR_INVALID_BODY, required[i]);

    projects_result r;
    int st = PROJ_ATIVO;
    bool nomem = false;
    if ((pr->nome = measure_text(json_object_get(b, "nome"), 1, NAME_MAX_CHARS, &nomem)) == NULL)
        r = fail(e, PROJECTS_ERR_INVALID_NAME, "nome");
    else if ((pr->escopo = du_multiline(json_object_get(b, "escopo"), 1, SCOPE_MAX_CHARS,
                                        &nomem)) == NULL)
        r = fail(e, PROJECTS_ERR_INVALID_SCOPE, "escopo");
    else if (!get_date(json_object_get(b, "inicio"), &pr->inicio))
        r = fail(e, PROJECTS_ERR_INVALID_DATE, "inicio");
    else if (!get_date(json_object_get(b, "prazo"), &pr->prazo))
        r = fail(e, PROJECTS_ERR_INVALID_DATE, "prazo");
    else if (pr->prazo < pr->inicio)
        r = fail(e, PROJECTS_ERR_INVALID_DEADLINE, "prazo");
    else if (need_status && (st = name_index(json_object_get(b, "status"), proj_status_names,
                                             PROJ_STATUS_COUNT)) < 0)
        r = fail(e, PROJECTS_ERR_INVALID_STATUS, "status");
    else {
        pr->status = (proj_status)st;
        return PROJECTS_OK;
    }
    if (nomem) r = fail(e, PROJECTS_ERR_INTERNAL, "");
    proj_free(pr);
    memset(pr, 0, sizeof *pr);
    return r;
}

/* "" → null. */
static json_value *moment_json(const char *m) { return m[0] ? du_str(m) : json_new_null(); }

/* Projeto no formato de files.md. NULL sem memória. */
static json_value *proj_json(const proj *pr) {
    json_value *o = json_new_object();
    json_object_put(&o, "id", du_str(pr->id));
    json_object_put(&o, "nome", json_clone(pr->nome));
    json_object_put(&o, "escopo", json_clone(pr->escopo));
    json_object_put(&o, "inicio", du_date_json(pr->inicio));
    json_object_put(&o, "prazo", du_date_json(pr->prazo));
    json_object_put(&o, "status", du_str(proj_status_names[pr->status]));
    json_object_put(&o, "concluido_em", moment_json(pr->concluido));
    return o;
}

/* ------------------------------------------------------------------------------------ */
/* Tarefa ↔ JSON e tipo de evento                                                        */

static void def_free(task_def *d) {
    json_free(d->titulo);
    d->titulo = NULL;
}

/* Tarefa no formato de files.md. NULL sem memória. */
static json_value *task_json(const user_state *s, const char *id, const char *criada,
                             const task_def *d) {
    json_value *o = json_new_object();
    json_object_put(&o, "id", du_str(id));
    json_object_put(&o, "titulo", json_clone(d->titulo));
    json_object_put(&o, "projeto_id", d->projeto == SCOPE_NO_PROJECT ? json_new_null()
                                                                     : du_str(s->projs[d->projeto].id));
    json_object_put(&o, "status", du_str(task_status_names[d->status]));
    json_object_put(&o, "criada_em", du_str(criada));
    json_object_put(&o, "data_evento", du_date_json(d->data));
    json_object_put(&o, "concluida_em", moment_json(d->concluida));
    json_object_put(&o, "descartada_em", moment_json(d->descartada));
    json_object_put(&o, "data_prevista", d->tem_prevista ? du_date_json(d->prevista) : json_new_null());
    return o;
}

/* Tipo do evento que leva de `old` (NULL = tarefa nova) a `d`, na precedência de data-model.md. Um
 * data_evento diferente, sozinho, não é mudança. */
static event_kind derive_event(const task_def *old, const task_def *d) {
    if (old == NULL) return EV_CRIAR;
    if (d->status != old->status)
        return d->status == TASK_CONCLUIDA    ? EV_CONCLUIR
               : d->status == TASK_DESCARTADA ? EV_DESCARTAR
                                              : EV_REABRIR;
    if (d->projeto != old->projeto) return EV_MOVER;
    if (!measure_same_text(d->titulo, old->titulo) || d->tem_prevista != old->tem_prevista ||
        (d->tem_prevista && d->prevista != old->prevista))
        return EV_EDITAR;
    return EV_NENHUM;
}

static bool is_transition(event_kind k) { return k != EV_NENHUM && k != EV_EDITAR; }

/* ------------------------------------------------------------------------------------ */
/* Estado: dispersão, vetores e limpeza                                                  */

static task *find_task(const user_state *s, uint64_t key) {
    if (s->tabcap == 0) return NULL;
    for (size_t i = (size_t)key & (s->tabcap - 1);; i = (i + 1) & (s->tabcap - 1)) {
        if (s->tab[i] == 0) return NULL;
        task *t = &s->tasks[s->tab[i] - 1];
        if (t->key == key) return t;
    }
}

static void tab_put(size_t *tab, size_t cap, uint64_t key, size_t idx) {
    size_t i = (size_t)key & (cap - 1);
    while (tab[i] != 0) i = (i + 1) & (cap - 1);
    tab[i] = idx + 1;
}

/* Garante espaço para mais uma tarefa em tasks e tab. 0 / −1 (memória). */
static int tasks_reserve(user_state *s) {
    if (s->nt == s->capt) {
        size_t nc = s->capt ? s->capt * 2 : 32;
        task *nt = realloc(s->tasks, nc * sizeof *nt);
        if (nt == NULL) return -1;
        s->tasks = nt;
        s->capt = nc;
    }
    if ((s->nt + 1) * 2 > s->tabcap) {
        size_t nc = s->tabcap ? s->tabcap * 2 : 64;
        size_t *nt = calloc(nc, sizeof *nt);
        if (nt == NULL) return -1;
        for (size_t i = 0; i < s->nt; i++) tab_put(nt, nc, s->tasks[i].key, i);
        free(s->tab);
        s->tab = nt;
        s->tabcap = nc;
    }
    return 0;
}

/* Garante espaço para mais uma transição. 0 / −1 (memória). */
static int trans_reserve(task *t) {
    if (t->ntrans < t->captrans) return 0;
    size_t nc = t->captrans ? t->captrans * 2 : 2;
    scope_transition *nt = realloc(t->trans, nc * sizeof *nt);
    if (nt == NULL) return -1;
    t->trans = nt;
    t->captrans = nc;
    return 0;
}

/* Aplica o evento já gravado: *d vira o estado da tarefa (o anterior volta em *d). Exige
 * trans_reserve antes, se for transição. */
static void task_apply(task *t, event_kind k, task_def *d) {
    if (is_transition(k))
        t->trans[t->ntrans++] = (scope_transition){d->data, d->projeto, d->status};
    task_def old = t->d;
    t->d = *d;
    *d = old;
}

/* Põe a tarefa nova (consumida) no fim. Exige tasks_reserve antes. */
static void task_push(user_state *s, const task *t) {
    tab_put(s->tab, s->tabcap, t->key, s->nt);
    s->tasks[s->nt++] = *t;
}

static void task_free(task *t) {
    def_free(&t->d);
    free(t->trans);
    t->trans = NULL;
}

static void tasks_clear(user_state *s) {
    for (size_t i = 0; i < s->nt; i++) task_free(&s->tasks[i]);
    free(s->tasks);
    free(s->tab);
    s->tasks = NULL;
    s->tab = NULL;
    s->nt = s->capt = s->tabcap = 0;
    s->tasks_loaded = false;
}

/* Descarta tudo: a próxima operação relê o disco. */
static void state_clear(user_state *s) {
    tasks_clear(s);
    for (size_t i = 0; i < s->np; i++) proj_free(&s->projs[i]);
    free(s->projs);
    s->projs = NULL;
    s->np = s->capp = 0;
    s->projects_loaded = false;
}

static proj *find_proj(user_state *s, const char *pid) {
    for (size_t i = 0; i < s->np; i++)
        if (memcmp(s->projs[i].id, pid, ID_LEN) == 0) return &s->projs[i];
    return NULL;
}

/* ------------------------------------------------------------------------------------ */
/* Carga do disco                                                                        */

/* Lê o projeto it gravado para a próxima posição de projs (já reservada). *why = motivo. */
static projects_result load_proj(user_state *s, const json_value *it, char *why, size_t cap) {
    proj *pr = &s->projs[s->np];
    projects_error e = {""};
    projects_result r = parse_proj(it, true, pr, &e);
    if (r == PROJECTS_ERR_INTERNAL) return r;
    if (r != PROJECTS_OK) {
        snprintf(why, cap, "projeto %zu: %s%s%s", s->np, projects_result_code(r),
                 e.campo[0] ? " em " : "", e.campo);
        return PROJECTS_ERR_PROJECTS_UNREADABLE;
    }
    const char *bad = NULL;
    if (!du_get_id(json_object_get(it, "id"), pr->id) || find_proj(s, pr->id) != NULL)
        bad = "id ausente, malformado ou repetido";
    else if (!get_moment(json_object_get(it, "concluido_em"), pr->concluido) ||
             (pr->concluido[0] != '\0') != (pr->status == PROJ_CONCLUIDO))
        bad = "concluido_em incoerente com o status";
    if (bad != NULL) {
        snprintf(why, cap, "projeto %zu: %s", s->np, bad);
        proj_free(pr);
        return PROJECTS_ERR_PROJECTS_UNREADABLE;
    }
    s->np++;
    return PROJECTS_OK;
}

static projects_result load_projects(projects *p, user_state *s) {
    if (s->projects_loaded) return PROJECTS_OK;
    json_value *doc = NULL;
    if (storage_doc_read(p->st, s->uid, DOC_NAME, &doc) != 0) {
        if (errno == ENOENT) {
            s->projects_loaded = true;
            return PROJECTS_OK;
        }
        if (errno == ENOMEM) return PROJECTS_ERR_INTERNAL;
        warn(p, s->uid, "%s ilegível: %s", DOC_NAME, storage_last_error());
        return PROJECTS_ERR_PROJECTS_UNREADABLE;
    }
    const json_value *arr = json_object_get(doc, "projetos");
    size_t n = json_array_len(arr);
    projects_result r = PROJECTS_OK;
    char why[192] = "";
    if (arr == NULL || json_type_of(arr) != JSON_ARRAY) {
        snprintf(why, sizeof why, "\"projetos\" precisa ser uma lista");
        r = PROJECTS_ERR_PROJECTS_UNREADABLE;
    } else if (n > 0 && (s->projs = calloc(n, sizeof *s->projs)) == NULL) {
        r = PROJECTS_ERR_INTERNAL;
    } else {
        s->capp = n;
    }
    for (size_t i = 0; r == PROJECTS_OK && i < n; i++)
        r = load_proj(s, json_array_get(arr, i), why, sizeof why);
    json_free(doc);
    if (r != PROJECTS_OK) {
        if (r == PROJECTS_ERR_PROJECTS_UNREADABLE) warn(p, s->uid, "%s ilegível: %s", DOC_NAME, why);
        state_clear(s);
        return r;
    }
    s->projects_loaded = true;
    return PROJECTS_OK;
}

typedef struct {
    user_state *s;
    const char *why; /* motivo da recusa */
    size_t line;     /* linha do evento em processamento */
} replay_ctx;

#define REPLAY_BAD 1
#define REPLAY_NOMEM 2

/* Lê o snapshot gravado: id, criada_em e a parte mutável (posse do chamador → def_free). Todas as
 * chaves são obrigatórias. Devolve 0, REPLAY_BAD (com rc->why) ou REPLAY_NOMEM. */
static int read_snapshot(replay_ctx *rc, const json_value *o, task *t) {
    memset(t, 0, sizeof *t);
    task_def *d = &t->d;
    d->projeto = SCOPE_NO_PROJECT;
    if (!du_get_id(json_object_get(o, "id"), t->id)) {
        rc->why = "id da tarefa ausente ou malformado";
        return REPLAY_BAD;
    }
    t->key = du_id_key(t->id);
    const json_value *proj_id = json_object_get(o, "projeto_id");
    const json_value *prevista = json_object_get(o, "data_prevista");
    int st = name_index(json_object_get(o, "status"), task_status_names, TASK_STATUS_COUNT);
    if (proj_id == NULL || prevista == NULL) {
        rc->why = "campo ausente";
        return REPLAY_BAD;
    }
    if (json_type_of(proj_id) != JSON_NULL) {
        char pid[ID_LEN + 1];
        const proj *pr = du_get_id(proj_id, pid) ? find_proj(rc->s, pid) : NULL;
        if (pr == NULL) {
            rc->why = "projeto inexistente";
            return REPLAY_BAD;
        }
        d->projeto = (size_t)(pr - rc->s->projs);
    }
    d->tem_prevista = json_type_of(prevista) != JSON_NULL;
    if (st < 0)
        rc->why = "status inválido";
    else if (!get_date(json_object_get(o, "data_evento"), &d->data))
        rc->why = "data_evento inválida";
    else if (d->tem_prevista && !get_date(prevista, &d->prevista))
        rc->why = "data_prevista inválida";
    else if (!get_moment(json_object_get(o, "criada_em"), t->criada) || t->criada[0] == '\0')
        rc->why = "criada_em inválido";
    else if (!get_moment(json_object_get(o, "concluida_em"), d->concluida) ||
             !get_moment(json_object_get(o, "descartada_em"), d->descartada))
        rc->why = "marca de tempo inválida";
    else {
        d->status = (task_status)st;
        bool nomem;
        d->titulo = measure_text(json_object_get(o, "titulo"), 1, TITLE_MAX_CHARS, &nomem);
        if (d->titulo != NULL) return 0;
        if (nomem) return REPLAY_NOMEM;
        rc->why = "titulo inválido";
    }
    return REPLAY_BAD;
}

/* Coerência do evento com a tarefa atual (t NULL = desconhecida): motivo da recusa, ou NULL. Data de
 * evento futura não é dano: o limite superior vale só na requisição. */
static const char *event_problem(const task *t, event_kind kind, const char *momento,
                                 const task *nova) {
    const task_def *d = &nova->d;
    if (kind == EV_CRIAR && t != NULL) return "criar com ID já usado";
    if (kind != EV_CRIAR && t == NULL) return "evento de tarefa desconhecida";
    if (derive_event(t != NULL ? &t->d : NULL, d) != kind)
        return "evento não corresponde à mudança registrada";
    if (strcmp(nova->criada, t != NULL ? t->criada : momento) != 0)
        return "criada_em diferente do momento da criação";
    if (t == NULL && d->status != TASK_ABERTA) return "tarefa criada com status diferente de aberta";
    if ((d->concluida[0] != '\0') != (d->status == TASK_CONCLUIDA) ||
        (d->descartada[0] != '\0') != (d->status == TASK_DESCARTADA))
        return "marcas de tempo incoerentes com o status";
    if (t != NULL && d->status == t->d.status &&
        (strcmp(d->concluida, t->d.concluida) != 0 || strcmp(d->descartada, t->d.descartada) != 0))
        return "marcas de tempo alteradas sem mudança de status";
    if (t != NULL && is_transition(kind) && d->data < t->trans[t->ntrans - 1].data)
        return "transição fora de ordem";
    return NULL;
}

static int replay_event(void *ctx, const json_value *ev, size_t line) {
    replay_ctx *rc = ctx;
    rc->line = line;
    user_state *s = rc->s;
    int kind = name_index(json_object_get(ev, "evento"), event_names + 1, EV_MOVER) + 1;
    if (kind == EV_NENHUM) {
        rc->why = "evento desconhecido";
        return REPLAY_BAD;
    }
    char momento[CAL_MOMENT_LEN + 1];
    if (!get_moment(json_object_get(ev, "momento_do_registro"), momento) || momento[0] == '\0') {
        rc->why = "momento_do_registro inválido";
        return REPLAY_BAD;
    }
    task nova;
    int r = read_snapshot(rc, json_object_get(ev, "tarefa"), &nova);
    if (r != 0) return r;
    task *t = find_task(s, nova.key);
    rc->why = event_problem(t, (event_kind)kind, momento, &nova);
    if (rc->why != NULL) {
        r = REPLAY_BAD;
    } else if (trans_reserve(t != NULL ? t : &nova) != 0 || (t == NULL && tasks_reserve(s) != 0)) {
        r = REPLAY_NOMEM;
    } else if (t != NULL) {
        task_apply(t, (event_kind)kind, &nova.d);
    } else {
        nova.trans[nova.ntrans++] = (scope_transition){nova.d.data, nova.d.projeto, nova.d.status};
        task_push(s, &nova);
        return 0;
    }
    task_free(&nova); /* recusada, ou o estado anterior da tarefa */
    return r;
}

static projects_result load_tasks(projects *p, user_state *s) {
    projects_result r = load_projects(p, s);
    if (r != PROJECTS_OK || s->tasks_loaded) return r;
    replay_ctx rc = {s, "", 0};
    size_t bad = 0;
    errno = 0;
    int rr = storage_log_read(p->st, s->uid, LOG_NAME, replay_event, &rc, &bad);
    if (rr == 0) {
        s->tasks_loaded = true;
        return PROJECTS_OK;
    }
    int err = errno;
    tasks_clear(s);
    if (rr == REPLAY_NOMEM || (rr == -1 && err == ENOMEM)) return PROJECTS_ERR_INTERNAL;
    if (rr == REPLAY_BAD)
        warn(p, s->uid, "%s ilegível na linha %zu: %s", LOG_NAME, rc.line, rc.why);
    else if (err == EBADMSG)
        warn(p, s->uid, "%s ilegível na linha %zu: linha danificada", LOG_NAME, bad);
    else
        warn(p, s->uid, "%s ilegível: %s", LOG_NAME, storage_last_error());
    return PROJECTS_ERR_TASKS_UNREADABLE;
}

/* ------------------------------------------------------------------------------------ */
/* Abertura, estados e lock                                                              */

int projects_open(storage *st, projects_clock clock, void *ctx, projects **out) {
    if (out != NULL) *out = NULL;
    if (st == NULL || out == NULL) {
        errno = EINVAL;
        return -1;
    }
    projects *p = calloc(1, sizeof *p);
    if (p == NULL) return -1;
    if (pthread_mutex_init(&p->reg, NULL) != 0) {
        free(p);
        errno = ENOMEM;
        return -1;
    }
    p->st = st;
    p->clock = clock ? clock : du_real_clock;
    p->ctx = ctx;
    *out = p;
    return 0;
}

void projects_close(projects *p) {
    if (p == NULL) return;
    user_state *s = p->users;
    while (s != NULL) {
        user_state *next = s->next;
        state_clear(s);
        free(s);
        s = next;
    }
    pthread_mutex_destroy(&p->reg);
    free(p);
}

/* Acha ou cria o estado do usuário, cujo lock já está seguro. NULL sem memória. */
static user_state *get_state(projects *p, const char *uid) {
    pthread_mutex_lock(&p->reg);
    user_state *s = p->users;
    while (s != NULL && strcmp(s->uid, uid) != 0) s = s->next;
    if (s == NULL && (s = calloc(1, sizeof *s)) != NULL) {
        memcpy(s->uid, uid, ID_LEN + 1);
        s->next = p->users;
        p->users = s;
    }
    pthread_mutex_unlock(&p->reg);
    return s;
}

/* Toma o lock do usuário e acha (ou cria) o seu estado. Em erro o lock não fica seguro. */
static projects_result begin(projects *p, const char *uid, user_state **out) {
    if (storage_user_lock(p->st, uid) != 0) return PROJECTS_ERR_INTERNAL;
    *out = get_state(p, uid);
    if (*out != NULL) return PROJECTS_OK;
    storage_user_unlock(p->st, uid);
    return PROJECTS_ERR_INTERNAL;
}

static void end(projects *p, const char *uid) { storage_user_unlock(p->st, uid); }

/* Entrega resp em *out se r == PROJECTS_OK; senão a libera. */
static projects_result give(projects_result r, json_value *resp, json_value **out) {
    if (r == PROJECTS_OK && resp == NULL) r = PROJECTS_ERR_INTERNAL;
    if (r == PROJECTS_OK) *out = resp;
    else json_free(resp);
    return r;
}

projects_result projects_exists_locked(projects *p, const char *uid, const char *pid,
                                       bool *existe) {
    *existe = false;
    if (!storage_valid_id(pid)) return PROJECTS_OK;
    user_state *s = get_state(p, uid);
    if (s == NULL) return PROJECTS_ERR_INTERNAL;
    projects_result r = load_projects(p, s);
    if (r == PROJECTS_OK) *existe = find_proj(s, pid) != NULL;
    return r;
}

#ifdef NOTCHLOG_TEST_HOOKS
void projects_test_forget(projects *p, const char *uid) {
    user_state *s;
    if (begin(p, uid, &s) != PROJECTS_OK) return;
    state_clear(s);
    end(p, uid);
}
#endif

/* ------------------------------------------------------------------------------------ */
/* Projetos                                                                              */

/* Grava projetos.json com os projetos atuais; over substitui projs[idx], e com idx = np é
 * acrescentado no fim. Documento longo demais → LIMIT_REACHED sem gravar. Falha de disco descarta o
 * estado. */
static projects_result save_doc(projects *p, user_state *s, size_t idx, const proj *over) {
    json_value *arr = json_new_array();
    for (size_t i = 0; i < s->np; i++) json_array_put(&arr, proj_json(i == idx ? over : &s->projs[i]));
    if (idx == s->np) json_array_put(&arr, proj_json(over));
    json_value *doc = du_wrap("projetos", arr);
    size_t len;
    char *text = doc ? json_serialize(doc, &len) : NULL;
    projects_result r = PROJECTS_OK;
    if (text == NULL) r = PROJECTS_ERR_INTERNAL;
    else if (len > DOC_MAX) r = PROJECTS_ERR_LIMIT_REACHED;
    free(text);
    if (r == PROJECTS_OK && storage_doc_write(p->st, s->uid, DOC_NAME, doc) != 0) {
        r = PROJECTS_ERR_INTERNAL;
        state_clear(s);
    }
    json_free(doc);
    return r;
}

projects_result projects_list(projects *p, const char *uid, json_value **out) {
    *out = NULL;
    user_state *s;
    projects_result r = begin(p, uid, &s);
    if (r != PROJECTS_OK) return r;
    json_value *resp = NULL;
    if ((r = load_projects(p, s)) == PROJECTS_OK) {
        json_value *arr = json_new_array();
        for (size_t i = 0; i < s->np; i++) json_array_put(&arr, proj_json(&s->projs[i]));
        resp = du_wrap("projetos", arr);
    }
    end(p, uid);
    return give(r, resp, out);
}

projects_result projects_get(projects *p, const char *uid, const char *pid, json_value **out) {
    *out = NULL;
    if (!storage_valid_id(pid)) return PROJECTS_ERR_PROJECT_NOT_FOUND;
    user_state *s;
    projects_result r = begin(p, uid, &s);
    if (r != PROJECTS_OK) return r;
    json_value *resp = NULL;
    if ((r = load_tasks(p, s)) == PROJECTS_OK) {
        const proj *pr = find_proj(s, pid);
        if (pr == NULL) {
            r = PROJECTS_ERR_PROJECT_NOT_FOUND;
        } else {
            size_t idx = (size_t)(pr - s->projs), concluidas = 0, total = 0;
            for (size_t i = 0; i < s->nt; i++) {
                const task_def *d = &s->tasks[i].d;
                if (d->projeto != idx || d->status == TASK_DESCARTADA) continue;
                total++;
                concluidas += d->status == TASK_CONCLUIDA;
            }
            json_value *c = json_new_object();
            json_object_put(&c, "concluidas", json_new_number((double)concluidas));
            json_object_put(&c, "total", json_new_number((double)total));
            resp = du_wrap("projeto", proj_json(pr));
            json_object_put(&resp, "tarefas", c);
        }
    }
    end(p, uid);
    return give(r, resp, out);
}

projects_result projects_create(projects *p, const char *uid, const json_value *body,
                                json_value **out, projects_error *e) {
    *out = NULL;
    proj pr;
    projects_result r = parse_proj(body, false, &pr, e);
    if (r != PROJECTS_OK) return r;
    user_state *s;
    if ((r = begin(p, uid, &s)) != PROJECTS_OK) {
        proj_free(&pr);
        return r;
    }
    json_value *resp = NULL;
    r = load_projects(p, s);
    if (r == PROJECTS_OK && s->np >= PROJECTS_MAX) r = PROJECTS_ERR_LIMIT_REACHED;
    if (r == PROJECTS_OK) {
        do {
            if (storage_new_id(pr.id) != 0) r = PROJECTS_ERR_INTERNAL;
        } while (r == PROJECTS_OK && find_proj(s, pr.id) != NULL);
    }
    /* Memória antes, disco depois, estado por último (research R9). */
    if (r == PROJECTS_OK && s->np == s->capp) {
        size_t nc = s->capp ? s->capp * 2 : 8;
        proj *np = realloc(s->projs, nc * sizeof *np);
        if (np == NULL) {
            r = PROJECTS_ERR_INTERNAL;
        } else {
            s->projs = np;
            s->capp = nc;
        }
    }
    if (r == PROJECTS_OK && (resp = du_wrap("projeto", proj_json(&pr))) == NULL)
        r = PROJECTS_ERR_INTERNAL;
    if (r == PROJECTS_OK) r = save_doc(p, s, s->np, &pr);
    if (r == PROJECTS_OK) {
        s->projs[s->np++] = pr;
        pr.nome = pr.escopo = NULL;
    }
    end(p, uid);
    proj_free(&pr);
    return give(r, resp, out);
}

projects_result projects_update(projects *p, const char *uid, const char *pid,
                                const json_value *body, json_value **out, projects_error *e) {
    *out = NULL;
    if (!storage_valid_id(pid)) return PROJECTS_ERR_PROJECT_NOT_FOUND;
    proj pr;
    projects_result r = parse_proj(body, true, &pr, e);
    if (r != PROJECTS_OK) return r;
    user_state *s;
    if ((r = begin(p, uid, &s)) != PROJECTS_OK) {
        proj_free(&pr);
        return r;
    }
    json_value *resp = NULL;
    proj *cur = NULL;
    r = load_projects(p, s);
    if (r == PROJECTS_OK && (cur = find_proj(s, pid)) == NULL) r = PROJECTS_ERR_PROJECT_NOT_FOUND;
    if (r == PROJECTS_OK) {
        memcpy(pr.id, cur->id, sizeof pr.id);
        if (pr.status == cur->status) memcpy(pr.concluido, cur->concluido, sizeof pr.concluido);
        else if (pr.status == PROJ_CONCLUIDO) cal_format_moment(p->clock(p->ctx), pr.concluido);
        if ((resp = du_wrap("projeto", proj_json(&pr))) == NULL) r = PROJECTS_ERR_INTERNAL;
    }
    if (r == PROJECTS_OK) r = save_doc(p, s, (size_t)(cur - s->projs), &pr);
    if (r == PROJECTS_OK) { /* em sucesso o estado não é descartado: cur continua válido */
        proj old = *cur;
        *cur = pr;
        pr = old;
    }
    end(p, uid);
    proj_free(&pr);
    return give(r, resp, out);
}

/* ------------------------------------------------------------------------------------ */
/* Tarefas                                                                               */

/* Corpo de tarefa antes de conhecer o estado: d.projeto só é resolvido sob o lock. */
typedef struct {
    task_def d;
    char projeto[ID_LEN + 1]; /* "" = avulsa */
} task_in;

/*
 * Valida a forma do corpo na precedência de contracts/http-projects.md e preenche *in (in->d é posse
 * do chamador → def_free; vazio em erro). put: exige todas as chaves; senão, status `aberta`.
 */
static projects_result parse_task(projects *p, const json_value *b, bool put, task_in *in,
                                  projects_error *e) {
    memset(in, 0, sizeof *in);
    in->d.projeto = SCOPE_NO_PROJECT;
    if (b == NULL || json_type_of(b) != JSON_OBJECT) return fail(e, PROJECTS_ERR_INVALID_BODY, "");
    static const struct {
        const char *key;
        bool post; /* obrigatória também na criação */
    } required[] = {{"titulo", true},
                    {"projeto_id", false},
                    {"data_prevista", false},
                    {"status", false},
                    {"data_evento", true}};
    for (int i = 0; i < 5; i++)
        if ((put || required[i].post) && json_object_get(b, required[i].key) == NULL)
            return fail(e, PROJECTS_ERR_INVALID_BODY, required[i].key);

    bool nomem;
    task_def *d = &in->d;
    d->titulo = measure_text(json_object_get(b, "titulo"), 1, TITLE_MAX_CHARS, &nomem);
    if (d->titulo == NULL)
        return nomem ? PROJECTS_ERR_INTERNAL : fail(e, PROJECTS_ERR_INVALID_TITLE, "titulo");
    const json_value *proj_id = du_opt(b, "projeto_id"), *prevista = du_opt(b, "data_prevista");
    d->tem_prevista = prevista != NULL;
    int st = put ? name_index(json_object_get(b, "status"), task_status_names, TASK_STATUS_COUNT)
                 : TASK_ABERTA;
    projects_result r = PROJECTS_OK;
    if (proj_id != NULL && !du_get_id(proj_id, in->projeto))
        r = fail(e, PROJECTS_ERR_INVALID_PROJECT, "projeto_id");
    else if (prevista != NULL && !get_date(prevista, &d->prevista))
        r = fail(e, PROJECTS_ERR_INVALID_DATE, "data_prevista");
    else if (st < 0)
        r = fail(e, PROJECTS_ERR_INVALID_STATUS, "status");
    else if (!get_date(json_object_get(b, "data_evento"), &d->data) ||
             d->data > cal_from_unix_ms(p->clock(p->ctx)) + 1)
        r = fail(e, PROJECTS_ERR_INVALID_DATE, "data_evento");
    if (r != PROJECTS_OK) {
        def_free(d);
        return r;
    }
    d->status = (task_status)st;
    return PROJECTS_OK;
}

/* Resolve in->projeto no estado: inexistente → INVALID_PROJECT. */
static projects_result resolve_project(user_state *s, task_in *in, projects_error *e) {
    if (in->projeto[0] == '\0') return PROJECTS_OK;
    const proj *pr = find_proj(s, in->projeto);
    if (pr == NULL) return fail(e, PROJECTS_ERR_INVALID_PROJECT, "projeto_id");
    in->d.projeto = (size_t)(pr - s->projs);
    return PROJECTS_OK;
}

/* Monta a resposta em *resp e anexa ao log um evento com o snapshot. Só retorna PROJECTS_OK depois
 * do fsync; o estado em memória é atualizado pelo chamador. Falha de disco descarta o estado. */
static projects_result append_event(projects *p, user_state *s, event_kind k, const char *momento,
                                    json_value *snapshot, json_value **resp) {
    *resp = du_wrap("tarefa", json_clone(snapshot));
    json_value *ev = du_wrap("evento", du_str(event_names[k]));
    json_object_put(&ev, "momento_do_registro", du_str(momento));
    json_object_put(&ev, "tarefa", snapshot);
    size_t len;
    char *text = ev != NULL && *resp != NULL ? json_serialize(ev, &len) : NULL;
    projects_result r = PROJECTS_OK;
    if (text == NULL) r = PROJECTS_ERR_INTERNAL;
    else if (len > STORAGE_LOG_LINE_MAX) r = PROJECTS_ERR_LIMIT_REACHED;
    free(text);
    if (r == PROJECTS_OK && storage_log_append(p->st, s->uid, LOG_NAME, ev) != 0) {
        r = errno == EBADMSG ? PROJECTS_ERR_TASKS_UNREADABLE : PROJECTS_ERR_INTERNAL;
        if (r == PROJECTS_ERR_TASKS_UNREADABLE)
            warn(p, s->uid, "%s ilegível: %s", LOG_NAME, storage_last_error());
        state_clear(s);
    }
    json_free(ev);
    return r;
}

projects_result tasks_list(projects *p, const char *uid, const tasks_filter *f, json_value **out) {
    *out = NULL;
    static const tasks_filter todas = {0};
    if (f == NULL) f = &todas;
    if (f->projeto_id != NULL && f->avulsas) return PROJECTS_ERR_INVALID_QUERY;
    if (f->projeto_id != NULL && !storage_valid_id(f->projeto_id))
        return PROJECTS_ERR_PROJECT_NOT_FOUND;
    user_state *s;
    projects_result r = begin(p, uid, &s);
    if (r != PROJECTS_OK) return r;
    json_value *resp = NULL;
    r = load_tasks(p, s);
    size_t idx = SCOPE_NO_PROJECT;
    if (r == PROJECTS_OK && f->projeto_id != NULL) {
        const proj *pr = find_proj(s, f->projeto_id);
        if (pr == NULL) r = PROJECTS_ERR_PROJECT_NOT_FOUND;
        else idx = (size_t)(pr - s->projs);
    }
    if (r == PROJECTS_OK) {
        bool por_projeto = f->projeto_id != NULL || f->avulsas;
        json_value *arr = json_new_array();
        for (size_t i = 0; i < s->nt; i++) {
            const task *t = &s->tasks[i];
            if (por_projeto && t->d.projeto != idx) continue;
            if (f->status != NULL && t->d.status != *f->status) continue;
            json_array_put(&arr, task_json(s, t->id, t->criada, &t->d));
        }
        resp = du_wrap("tarefas", arr);
    }
    end(p, uid);
    return give(r, resp, out);
}

projects_result tasks_create(projects *p, const char *uid, const json_value *body,
                             json_value **out, projects_error *e) {
    *out = NULL;
    task_in in;
    projects_result r = parse_task(p, body, false, &in, e);
    if (r != PROJECTS_OK) return r;
    task nova = {.d = in.d};
    user_state *s;
    if ((r = begin(p, uid, &s)) != PROJECTS_OK) {
        task_free(&nova);
        return r;
    }
    json_value *resp = NULL;
    r = load_tasks(p, s);
    if (r == PROJECTS_OK) r = resolve_project(s, &in, e);
    nova.d.projeto = in.d.projeto;
    if (r == PROJECTS_OK && s->nt >= TASKS_MAX) r = PROJECTS_ERR_LIMIT_REACHED;
    if (r == PROJECTS_OK) {
        do {
            if (storage_new_id(nova.id) != 0) r = PROJECTS_ERR_INTERNAL;
            else nova.key = du_id_key(nova.id);
        } while (r == PROJECTS_OK && find_task(s, nova.key) != NULL);
    }
    /* Memória antes, disco depois, estado por último (research R9). */
    if (r == PROJECTS_OK && (tasks_reserve(s) != 0 || trans_reserve(&nova) != 0))
        r = PROJECTS_ERR_INTERNAL;
    if (r == PROJECTS_OK) {
        cal_format_moment(p->clock(p->ctx), nova.criada);
        r = append_event(p, s, EV_CRIAR, nova.criada, task_json(s, nova.id, nova.criada, &nova.d),
                         &resp);
    }
    if (r == PROJECTS_OK) {
        nova.trans[nova.ntrans++] = (scope_transition){nova.d.data, nova.d.projeto, nova.d.status};
        task_push(s, &nova);
        memset(&nova, 0, sizeof nova);
    }
    end(p, uid);
    task_free(&nova);
    return give(r, resp, out);
}

projects_result tasks_update(projects *p, const char *uid, const char *tid,
                             const json_value *body, json_value **out, projects_error *e) {
    *out = NULL;
    if (!storage_valid_id(tid)) return PROJECTS_ERR_TASK_NOT_FOUND;
    task_in in;
    projects_result r = parse_task(p, body, true, &in, e);
    if (r != PROJECTS_OK) return r;
    user_state *s;
    if ((r = begin(p, uid, &s)) != PROJECTS_OK) {
        def_free(&in.d);
        return r;
    }
    task_def *d = &in.d;
    json_value *resp = NULL;
    task *t = NULL;
    r = load_tasks(p, s);
    if (r == PROJECTS_OK && (t = find_task(s, du_id_key(tid))) == NULL) r = PROJECTS_ERR_TASK_NOT_FOUND;
    if (r == PROJECTS_OK) r = resolve_project(s, &in, e);
    if (r == PROJECTS_OK) {
        event_kind k = derive_event(&t->d, d);
        if (k == EV_NENHUM) {
            resp = du_wrap("tarefa", task_json(s, t->id, t->criada, &t->d));
        } else if (is_transition(k) && d->data < t->trans[t->ntrans - 1].data) {
            r = fail(e, PROJECTS_ERR_INVALID_DATE, "data_evento");
        } else if (is_transition(k) && trans_reserve(t) != 0) {
            r = PROJECTS_ERR_INTERNAL;
        } else {
            char momento[CAL_MOMENT_LEN + 1];
            cal_format_moment(p->clock(p->ctx), momento);
            if (d->status == t->d.status) { /* marcas preservadas */
                memcpy(d->concluida, t->d.concluida, sizeof d->concluida);
                memcpy(d->descartada, t->d.descartada, sizeof d->descartada);
            } else if (d->status == TASK_CONCLUIDA) {
                memcpy(d->concluida, momento, sizeof d->concluida);
            } else if (d->status == TASK_DESCARTADA) {
                memcpy(d->descartada, momento, sizeof d->descartada);
            }
            r = append_event(p, s, k, momento, task_json(s, t->id, t->criada, d), &resp);
            if (r == PROJECTS_OK) task_apply(t, k, d);
        }
    }
    end(p, uid);
    def_free(d);
    return give(r, resp, out);
}

/* ------------------------------------------------------------------------------------ */
/* Leituras calculadas                                                                   */

projects_result projects_history(projects *p, const char *uid, const char *pid, cal_day date,
                                 json_value **out) {
    *out = NULL;
    if (!storage_valid_id(pid)) return PROJECTS_ERR_PROJECT_NOT_FOUND;
    user_state *s;
    projects_result r = begin(p, uid, &s);
    if (r != PROJECTS_OK) return r;
    json_value *resp = NULL;
    const proj *pr = NULL;
    scope_task *ts = NULL;
    scope_point *pts = NULL;
    size_t n = 0;
    r = load_tasks(p, s);
    if (r == PROJECTS_OK && (pr = find_proj(s, pid)) == NULL) r = PROJECTS_ERR_PROJECT_NOT_FOUND;
    if (r == PROJECTS_OK) {
        ts = malloc((s->nt + 1) * sizeof *ts);
        for (size_t i = 0; ts != NULL && i < s->nt; i++)
            ts[i] = (scope_task){s->tasks[i].trans, s->tasks[i].ntrans};
        if (ts == NULL || scope_series(ts, s->nt, (size_t)(pr - s->projs), date, &pts, &n) != 0)
            r = PROJECTS_ERR_INTERNAL;
    }
    if (r == PROJECTS_OK) {
        json_value *serie = json_new_array();
        for (size_t i = 0; i < n; i++) {
            json_value *pt = json_new_object();
            json_object_put(&pt, "data", du_date_json(pts[i].data));
            json_object_put(&pt, "concluidas", json_new_number((double)pts[i].concluidas));
            json_object_put(&pt, "total", json_new_number((double)pts[i].total));
            json_array_put(&serie, pt);
        }
        scope_point fim = n > 0 ? pts[n - 1] : (scope_point){0};
        resp = du_wrap("projeto_id", du_str(pr->id));
        json_object_put(&resp, "data", du_date_json(date));
        json_object_put(&resp, "inicio", du_date_json(pr->inicio));
        json_object_put(&resp, "prazo", du_date_json(pr->prazo));
        json_object_put(&resp, "dias_desde_inicio", json_new_number((double)(date - pr->inicio)));
        json_object_put(&resp, "dias_ate_prazo", json_new_number((double)(pr->prazo - date)));
        json_object_put(&resp, "concluidas", json_new_number((double)fim.concluidas));
        json_object_put(&resp, "total", json_new_number((double)fim.total));
        json_object_put(&resp, "serie", serie);
    }
    end(p, uid);
    free(ts);
    free(pts);
    return give(r, resp, out);
}

/* Tarefa prevista até o dia: data e posição, que também é a ordem de criação. */
typedef struct {
    cal_day prevista;
    size_t idx;
} due;

static int cmp_due(const void *a, const void *b) {
    const due *x = a, *y = b;
    if (x->prevista != y->prevista) return x->prevista < y->prevista ? -1 : 1;
    return (x->idx > y->idx) - (x->idx < y->idx);
}

projects_result projects_today(projects *p, const char *uid, cal_day date, json_value **out) {
    *out = NULL;
    user_state *s;
    projects_result r = begin(p, uid, &s);
    if (r != PROJECTS_OK) return r;
    json_value *arr = NULL;
    due *ds = NULL;
    r = load_tasks(p, s);
    if (r == PROJECTS_OK && (ds = malloc((s->nt + 1) * sizeof *ds)) == NULL) r = PROJECTS_ERR_INTERNAL;
    if (r == PROJECTS_OK) {
        size_t n = 0;
        for (size_t i = 0; i < s->nt; i++) {
            const task_def *d = &s->tasks[i].d;
            if (d->status != TASK_ABERTA || !d->tem_prevista || d->prevista > date) continue;
            if (d->projeto != SCOPE_NO_PROJECT && s->projs[d->projeto].status != PROJ_ATIVO) continue;
            ds[n++] = (due){d->prevista, i};
        }
        qsort(ds, n, sizeof *ds, cmp_due);
        arr = json_new_array();
        for (size_t i = 0; i < n; i++) {
            const task *t = &s->tasks[ds[i].idx];
            json_value *it = json_new_object();
            json_object_put(&it, "tarefa", task_json(s, t->id, t->criada, &t->d));
            json_object_put(&it, "projeto_nome", t->d.projeto == SCOPE_NO_PROJECT
                                                     ? json_new_null()
                                                     : json_clone(s->projs[t->d.projeto].nome));
            json_object_put(&it, "dias_atraso", json_new_number((double)(date - ds[i].prevista)));
            json_array_put(&arr, it);
        }
    }
    end(p, uid);
    free(ds);
    return give(r, arr, out);
}
