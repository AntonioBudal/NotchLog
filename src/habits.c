/*
 * habits.c — estado por usuário, regras, persistência e agregações dos hábitos. Contratos em
 * habits.h; decisões em specs/004-habits-measures/research.md (R5, R6, R9, R10).
 *
 * Estado de um usuário (data-model.md, "Estado em memória"):
 * - hs: hábitos em ordem de criação (igual a habitos.json);
 * - tab: dispersão de registros por ID, com os excluídos (para responder 409 em vez de 404);
 * - hs[i].vig: registros vigentes do hábito, ordenados por (data, seq), onde seq é a ordem do
 *   `add` no log;
 * - hs[i].travado: houve algum `add` do hábito, mesmo que excluído depois.
 * Hábitos e registros são carregados em duas etapas: listar e cadastrar só precisam de
 * habitos.json; o resto também precisa de registros.log.
 */
#include "habits.h"

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define DOC_NAME "habitos.json"
#define LOG_NAME "registros.log"
#define NAME_MAX_CHARS 100
#define NOTE_MAX_CHARS 2000
#define GOAL_MAX 1e9
#define DOC_MAX JSON_DEFAULT_MAX_SIZE
#define ID_LEN STORAGE_ID_LEN

typedef enum { FREQ_NONE, FREQ_DIARIA, FREQ_DIAS_FIXOS, FREQ_X_SEMANA, FREQ_X_MES, FREQ_LIVRE } freq_kind;

static const char *const freq_names[] = {"", "diaria", "dias_fixos", "x_por_semana", "x_por_mes",
                                         "livre"};
static const char *const period_names[] = {"dia", "semana", "mes"}; /* ordem de cal_period */

/* Definição de um hábito: tudo o que o PUT substitui. */
typedef struct {
    json_value *nome; /* string aparada */
    bool perder;
    const measure_type *tipo;
    json_value *params; /* normalizado pelo tipo */
    freq_kind freq;
    unsigned dias; /* dias_fixos: bit (d − 1) para d = 1 (segunda) … 7 (domingo) */
    int vezes;     /* x_por_semana, x_por_mes */
    bool tem_meta;
    double meta;
    cal_period meta_periodo;
    char projeto[ID_LEN + 1]; /* "" = nenhum */
    bool arquivado;
} habit_def;

typedef struct {
    char id[ID_LEN + 1];
    uint64_t key;
    size_t habit; /* índice em hs */
    cal_day data;
    uint64_t seq;
    char momento[CAL_MOMENT_LEN + 1];
    json_value *valor; /* normalizado; NULL depois de excluído */
    char *nota;        /* NULL = sem nota */
    size_t nota_len;
    bool excluido;
} entry;

typedef struct {
    char id[ID_LEN + 1];
    habit_def d;
    bool travado;
    entry **vig;
    size_t nvig, capvig;
} habit;

typedef struct user_state {
    char uid[ID_LEN + 1];
    bool habits_loaded, entries_loaded;
    habit *hs;
    size_t nh, caph;
    entry **tab; /* endereçamento aberto; capacidade potência de 2, ocupação ≤ 1/2 */
    size_t tabcap, nent;
    uint64_t seq;
    struct user_state *next;
} user_state;

struct habits {
    storage *st;
    habits_clock clock;
    void *ctx;
    pthread_mutex_t reg; /* habits_reg: protege só `users`; sempre folha */
    user_state *users;
};

/* ------------------------------------------------------------------------------------ */
/* Resultados                                                                            */

static const struct {
    const char *code;
    int status;
} results[] = {
    [HABITS_OK] = {"ok", 200},
    [HABITS_ERR_INVALID_BODY] = {"invalid_body", 400},
    [HABITS_ERR_INVALID_NAME] = {"invalid_name", 400},
    [HABITS_ERR_INVALID_DIRECTION] = {"invalid_direction", 400},
    [HABITS_ERR_INVALID_MEASURE] = {"invalid_measure", 400},
    [HABITS_ERR_INVALID_PARAMS] = {"invalid_params", 400},
    [HABITS_ERR_INVALID_FREQUENCY] = {"invalid_frequency", 400},
    [HABITS_ERR_INVALID_GOAL] = {"invalid_goal", 400},
    [HABITS_ERR_INVALID_PROJECT] = {"invalid_project", 400},
    [HABITS_ERR_INVALID_PRESET] = {"invalid_preset", 400},
    [HABITS_ERR_INVALID_VALUE] = {"invalid_value", 400},
    [HABITS_ERR_INVALID_NOTE] = {"invalid_note", 400},
    [HABITS_ERR_INVALID_DATE] = {"invalid_date", 400},
    [HABITS_ERR_INVALID_RANGE] = {"invalid_range", 400},
    [HABITS_ERR_INVALID_QUERY] = {"invalid_query", 400},
    [HABITS_ERR_INVALID_FIELD] = {"invalid_field", 400},
    [HABITS_ERR_HABIT_NOT_FOUND] = {"habit_not_found", 404},
    [HABITS_ERR_ENTRY_NOT_FOUND] = {"entry_not_found", 404},
    [HABITS_ERR_HABIT_LOCKED] = {"habit_locked", 409},
    [HABITS_ERR_HABIT_ARCHIVED] = {"habit_archived", 409},
    [HABITS_ERR_HABIT_CHANGE_NOT_ALLOWED] = {"habit_change_not_allowed", 409},
    [HABITS_ERR_ENTRY_DELETED] = {"entry_deleted", 409},
    [HABITS_ERR_LIMIT_REACHED] = {"limit_reached", 409},
    [HABITS_ERR_HABITS_UNREADABLE] = {"habits_unreadable", 500},
    [HABITS_ERR_ENTRIES_UNREADABLE] = {"entries_unreadable", 500},
    [HABITS_ERR_INTERNAL] = {"internal", 500},
};

const char *habits_result_code(habits_result r) {
    return (unsigned)r <= HABITS_ERR_INTERNAL ? results[r].code : "internal";
}

int habits_result_status(habits_result r) {
    return (unsigned)r <= HABITS_ERR_INTERNAL ? results[r].status : 500;
}

static habits_result fail(habits_error *e, habits_result r, const char *fmt, ...) {
    if (e != NULL) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(e->campo, sizeof e->campo, fmt, ap);
        va_end(ap);
    }
    return r;
}

/* "prefixo" ou "prefixo.sub" (sub vazio = só o prefixo). */
static habits_result fail_sub(habits_error *e, habits_result r, const char *prefix,
                              const char *sub) {
    return fail(e, r, "%s%s%s", prefix, sub[0] ? "." : "", sub);
}

static void warn(habits *h, const char *uid, const char *fmt, ...) {
    FILE *log = storage_log(h->st);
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
/* Utilitários de JSON                                                                   */

static json_value *str(const char *s) { return json_new_string(s, strlen(s)); }

/* Valor da chave com null tratado como ausente. */
static const json_value *opt(const json_value *o, const char *key) {
    const json_value *v = json_object_get(o, key);
    return v != NULL && json_type_of(v) == JSON_NULL ? NULL : v;
}

static bool is_text(const json_value *v, const char *s) {
    size_t n;
    const char *p = json_string(v, &n);
    return p != NULL && n == strlen(s) && memcmp(p, s, n) == 0;
}

/* Copia para out um ID de 16 hex minúsculos; false se v não for um. */
static bool get_id(const json_value *v, char out[ID_LEN + 1]) {
    size_t n;
    const char *s = json_string(v, &n);
    if (s == NULL || n != ID_LEN || !storage_valid_id(s)) return false;
    memcpy(out, s, ID_LEN + 1);
    return true;
}

static uint64_t id_key(const char *id) {
    uint64_t k = 0;
    for (int i = 0; i < ID_LEN; i++) {
        char c = id[i];
        k = k << 4 | (uint64_t)(c <= '9' ? c - '0' : c - 'a' + 10);
    }
    return k;
}

static json_value *date_json(cal_day d) {
    char buf[CAL_DATE_LEN + 1];
    cal_format(d, buf);
    return json_new_string(buf, CAL_DATE_LEN);
}

/* {"v":1,"<key>":val}; val é consumido. */
static json_value *wrap(const char *key, json_value *val) {
    json_value *o = json_new_object();
    json_object_put(&o, "v", json_new_number(1));
    json_object_put(&o, key, val);
    return o;
}

/* ------------------------------------------------------------------------------------ */
/* Definição de hábito: corpo ↔ struct                                                   */

static void def_free(habit_def *d) {
    json_free(d->nome);
    json_free(d->params);
    d->nome = d->params = NULL;
}

/* Frequência de um hábito `criar`. */
static habits_result parse_freq(const json_value *f, habit_def *d, habits_error *e) {
    const habits_result R = HABITS_ERR_INVALID_FREQUENCY;
    if (f == NULL || json_type_of(f) != JSON_OBJECT) return fail(e, R, "frequencia");
    const json_value *tipo = json_object_get(f, "tipo");
    d->freq = FREQ_NONE;
    for (int k = FREQ_DIARIA; k <= FREQ_LIVRE; k++)
        if (is_text(tipo, freq_names[k])) d->freq = (freq_kind)k;
    if (d->freq == FREQ_NONE) return fail(e, R, "frequencia.tipo");
    if (d->freq == FREQ_DIAS_FIXOS) {
        const json_value *dias = json_object_get(f, "dias");
        size_t n = json_array_len(dias);
        if (n < 1 || n > 7) return fail(e, R, "frequencia.dias");
        for (size_t i = 0; i < n; i++) {
            long x;
            if (!measure_integer(json_array_get(dias, i), 1, 7, &x) || (d->dias >> (x - 1) & 1))
                return fail(e, R, "frequencia.dias");
            d->dias |= 1u << (x - 1);
        }
    } else if (d->freq == FREQ_X_SEMANA || d->freq == FREQ_X_MES) {
        long x;
        if (!measure_integer(json_object_get(f, "vezes"), 1, d->freq == FREQ_X_SEMANA ? 7 : 31, &x))
            return fail(e, R, "frequencia.vezes");
        d->vezes = (int)x;
    }
    return HABITS_OK;
}

static habits_result parse_goal(const json_value *m, habit_def *d, habits_error *e) {
    const habits_result R = HABITS_ERR_INVALID_GOAL;
    if (m == NULL) return HABITS_OK;
    if (json_type_of(m) != JSON_OBJECT) return fail(e, R, "meta");
    const json_value *v = json_object_get(m, "valor");
    double x = v != NULL && json_type_of(v) == JSON_NUMBER ? json_number(v) : -1;
    if (!(x <= GOAL_MAX && (d->perder ? x >= 0 : x > 0))) return fail(e, R, "meta.valor");
    const json_value *p = opt(m, "periodo");
    d->meta_periodo = CAL_DAY_P;
    if (p != NULL) {
        int k = 0;
        while (k < 3 && !is_text(p, period_names[k])) k++;
        if (k == 3) return fail(e, R, "meta.periodo");
        d->meta_periodo = (cal_period)k;
    }
    d->tem_meta = true;
    d->meta = x == 0 ? 0 : x; /* −0 vira 0 */
    return HABITS_OK;
}

/*
 * Valida o corpo de um hábito na precedência de contracts/http-habits.md e preenche *d (posse do
 * chamador → def_free; zerado em erro). need_arquivado: PUT e leitura do arquivo.
 */
static habits_result parse_def(const json_value *b, bool need_arquivado, habit_def *d,
                               habits_error *e) {
    memset(d, 0, sizeof *d);
    if (b == NULL || json_type_of(b) != JSON_OBJECT) return fail(e, HABITS_ERR_INVALID_BODY, "%s", "");
    static const char *const required[] = {"nome", "direcao", "tipo_medida"};
    for (int i = 0; i < 3; i++)
        if (json_object_get(b, required[i]) == NULL)
            return fail(e, HABITS_ERR_INVALID_BODY, "%s", required[i]);
    const json_value *arq = json_object_get(b, "arquivado");
    if (need_arquivado && (arq == NULL || json_type_of(arq) != JSON_BOOL))
        return fail(e, HABITS_ERR_INVALID_BODY, "arquivado");
    d->arquivado = need_arquivado && json_bool(arq);

    habits_result r;
    bool nomem;
    d->nome = measure_text(json_object_get(b, "nome"), 1, NAME_MAX_CHARS, &nomem);
    if (d->nome == NULL) {
        r = nomem ? HABITS_ERR_INTERNAL : fail(e, HABITS_ERR_INVALID_NAME, "nome");
        goto bad;
    }
    const json_value *dir = json_object_get(b, "direcao");
    d->perder = is_text(dir, "perder");
    if (!d->perder && !is_text(dir, "criar")) {
        r = fail(e, HABITS_ERR_INVALID_DIRECTION, "direcao");
        goto bad;
    }
    size_t tl;
    const char *tn = json_string(json_object_get(b, "tipo_medida"), &tl);
    d->tipo = measure_find(tn, tl);
    if (d->tipo == NULL) {
        r = fail(e, HABITS_ERR_INVALID_MEASURE, "tipo_medida");
        goto bad;
    }
    const json_value *par = json_object_get(b, "parametros");
    json_value *empty = par == NULL ? json_new_object() : NULL;
    measure_error me = {""};
    measure_result mr = par == NULL && empty == NULL
                            ? MEASURE_NOMEM
                            : d->tipo->validate_params(par ? par : empty, &d->params, &me);
    json_free(empty);
    if (mr != MEASURE_OK) {
        r = mr == MEASURE_NOMEM ? HABITS_ERR_INTERNAL
                                : fail_sub(e, HABITS_ERR_INVALID_PARAMS, "parametros", me.campo);
        goto bad;
    }
    const json_value *f = opt(b, "frequencia");
    if (d->perder) {
        if (f != NULL) {
            r = fail(e, HABITS_ERR_INVALID_FREQUENCY, "frequencia");
            goto bad;
        }
    } else if ((r = parse_freq(f, d, e)) != HABITS_OK) {
        goto bad;
    }
    if ((r = parse_goal(opt(b, "meta"), d, e)) != HABITS_OK) goto bad;
    const json_value *proj = opt(b, "projeto_id");
    if (proj != NULL && !get_id(proj, d->projeto)) {
        r = fail(e, HABITS_ERR_INVALID_PROJECT, "projeto_id");
        goto bad;
    }
    const json_value *preset = json_object_get(b, "preset");
    if (preset != NULL && !is_text(preset, "personalizado")) {
        r = fail(e, HABITS_ERR_INVALID_PRESET, "preset");
        goto bad;
    }
    return HABITS_OK;
bad:
    def_free(d);
    memset(d, 0, sizeof *d);
    return r;
}

/* Hábito no formato de files.md. NULL sem memória. */
static json_value *habit_json(const char *id, const habit_def *d) {
    json_value *o = json_new_object();
    json_object_put(&o, "id", str(id));
    json_object_put(&o, "nome", json_clone(d->nome));
    json_object_put(&o, "direcao", str(d->perder ? "perder" : "criar"));
    json_object_put(&o, "tipo_medida", str(d->tipo->nome));
    json_object_put(&o, "parametros", json_clone(d->params));
    if (d->freq != FREQ_NONE) {
        json_value *f = json_new_object();
        json_object_put(&f, "tipo", str(freq_names[d->freq]));
        if (d->freq == FREQ_DIAS_FIXOS) {
            json_value *a = json_new_array();
            for (int k = 1; k <= 7; k++)
                if (d->dias >> (k - 1) & 1) json_array_put(&a, json_new_number(k));
            json_object_put(&f, "dias", a);
        } else if (d->freq == FREQ_X_SEMANA || d->freq == FREQ_X_MES) {
            json_object_put(&f, "vezes", json_new_number(d->vezes));
        }
        json_object_put(&o, "frequencia", f);
    }
    if (d->tem_meta) {
        json_value *m = json_new_object();
        json_object_put(&m, "valor", json_new_number(d->meta));
        json_object_put(&m, "periodo", str(period_names[d->meta_periodo]));
        json_object_put(&o, "meta", m);
    }
    if (d->projeto[0]) json_object_put(&o, "projeto_id", str(d->projeto));
    json_object_put(&o, "preset", str("personalizado"));
    json_object_put(&o, "arquivado", json_new_bool(d->arquivado));
    return o;
}

/* ------------------------------------------------------------------------------------ */
/* Registros: corpo e validação comum                                                    */

/* Nota opcional: ausente, null ou "" = sem nota. Até 2000 caracteres; só \t, \n e \r de controle.
 * *nota recebe cópia (NULL = sem nota). false se inválida; *nomem distingue falta de memória. */
static bool parse_note(const json_value *v, char **nota, size_t *len, bool *nomem) {
    *nota = NULL;
    *len = 0;
    *nomem = false;
    if (v == NULL || json_type_of(v) == JSON_NULL) return true;
    size_t n;
    const char *s = json_string(v, &n);
    if (s == NULL) return false;
    size_t chars = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if ((c < 0x20 && c != '\t' && c != '\n' && c != '\r') || c == 0x7f) return false;
        if ((c & 0xc0) != 0x80) chars++;
    }
    if (chars > NOTE_MAX_CHARS) return false;
    if (n == 0) return true;
    *nota = malloc(n + 1);
    if (*nota == NULL) {
        *nomem = true;
        return false;
    }
    memcpy(*nota, s, n + 1);
    *len = n;
    return true;
}

/* Campos de um registro antes de pertencer ao estado. */
typedef struct {
    char id[ID_LEN + 1];
    char habito[ID_LEN + 1]; /* "" = ausente */
    cal_day data;
    char momento[CAL_MOMENT_LEN + 1];
    const json_value *valor_in; /* emprestado do corpo */
    char *nota;
    size_t nota_len;
} entry_in;

/* Corpo de POST/PUT de registro: forma, data e nota (o valor depende do hábito). */
static habits_result parse_entry_body(habits *h, const json_value *b, entry_in *in,
                                      habits_error *e) {
    memset(in, 0, sizeof *in);
    if (b == NULL || json_type_of(b) != JSON_OBJECT) return fail(e, HABITS_ERR_INVALID_BODY, "%s", "");
    const json_value *data = json_object_get(b, "data");
    if (data == NULL) return fail(e, HABITS_ERR_INVALID_BODY, "data");
    in->valor_in = json_object_get(b, "valor");
    if (in->valor_in == NULL) return fail(e, HABITS_ERR_INVALID_BODY, "valor");
    const json_value *hid = opt(b, "habito_id");
    if (hid != NULL && !get_id(hid, in->habito)) return fail(e, HABITS_ERR_INVALID_BODY, "habito_id");
    size_t dl;
    const char *ds = json_string(data, &dl);
    int64_t now = h->clock(h->ctx);
    if (!cal_parse(ds, dl, &in->data) || in->data > cal_from_unix_ms(now) + 1)
        return fail(e, HABITS_ERR_INVALID_DATE, "data");
    bool nomem;
    if (!parse_note(json_object_get(b, "nota"), &in->nota, &in->nota_len, &nomem))
        return nomem ? HABITS_ERR_INTERNAL : fail(e, HABITS_ERR_INVALID_NOTE, "nota");
    cal_format_moment(now, in->momento);
    return HABITS_OK;
}

static json_value *entry_json(const user_state *s, const entry *en) {
    json_value *o = json_new_object();
    json_object_put(&o, "id", str(en->id));
    json_object_put(&o, "habito_id", str(s->hs[en->habit].id));
    json_object_put(&o, "data", date_json(en->data));
    json_object_put(&o, "momento_do_registro", str(en->momento));
    json_object_put(&o, "valor", json_clone(en->valor));
    if (en->nota != NULL) json_object_put(&o, "nota", json_new_string(en->nota, en->nota_len));
    return o;
}

/* ------------------------------------------------------------------------------------ */
/* Estado: dispersão, vetores por hábito e limpeza                                       */

static entry *tab_find(const user_state *s, uint64_t key) {
    if (s->tabcap == 0) return NULL;
    for (size_t i = (size_t)key & (s->tabcap - 1);; i = (i + 1) & (s->tabcap - 1)) {
        if (s->tab[i] == NULL) return NULL;
        if (s->tab[i]->key == key) return s->tab[i];
    }
}

/* Garante espaço para mais um registro na dispersão. 0 / −1 (memória). */
static int tab_reserve(user_state *s) {
    if ((s->nent + 1) * 2 <= s->tabcap) return 0;
    size_t nc = s->tabcap ? s->tabcap * 2 : 64;
    entry **nt = calloc(nc, sizeof *nt);
    if (nt == NULL) return -1;
    for (size_t i = 0; i < s->tabcap; i++) {
        entry *en = s->tab[i];
        if (en == NULL) continue;
        size_t j = (size_t)en->key & (nc - 1);
        while (nt[j] != NULL) j = (j + 1) & (nc - 1);
        nt[j] = en;
    }
    free(s->tab);
    s->tab = nt;
    s->tabcap = nc;
    return 0;
}

/* Exige tab_reserve antes. */
static void tab_insert(user_state *s, entry *en) {
    size_t j = (size_t)en->key & (s->tabcap - 1);
    while (s->tab[j] != NULL) j = (j + 1) & (s->tabcap - 1);
    s->tab[j] = en;
    s->nent++;
}

static int vig_reserve(habit *hb) {
    if (hb->nvig < hb->capvig) return 0;
    size_t nc = hb->capvig ? hb->capvig * 2 : 8;
    entry **nv = realloc(hb->vig, nc * sizeof *nv);
    if (nv == NULL) return -1;
    hb->vig = nv;
    hb->capvig = nc;
    return 0;
}

static bool before(const entry *a, cal_day data, uint64_t seq) {
    return a->data < data || (a->data == data && a->seq < seq);
}

/* Primeira posição cujo registro não vem antes de (data, seq). */
static size_t vig_pos(const habit *hb, cal_day data, uint64_t seq) {
    size_t lo = 0, hi = hb->nvig;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (before(hb->vig[mid], data, seq)) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

/* Primeiro registro com data ≥ d. */
static size_t vig_lower(const habit *hb, cal_day d) { return vig_pos(hb, d, 0); }

/* Exige vig_reserve antes. */
static void vig_insert(habit *hb, entry *en) {
    size_t p = vig_pos(hb, en->data, en->seq);
    memmove(hb->vig + p + 1, hb->vig + p, (hb->nvig - p) * sizeof *hb->vig);
    hb->vig[p] = en;
    hb->nvig++;
}

static void vig_remove(habit *hb, const entry *en) {
    size_t p = vig_pos(hb, en->data, en->seq);
    if (p >= hb->nvig || hb->vig[p] != en) return; /* não ocorre: invariante do estado */
    memmove(hb->vig + p, hb->vig + p + 1, (hb->nvig - p - 1) * sizeof *hb->vig);
    hb->nvig--;
}

static void entry_free(entry *en) {
    if (en == NULL) return;
    json_free(en->valor);
    free(en->nota);
    free(en);
}

static void entries_clear(user_state *s) {
    for (size_t i = 0; i < s->tabcap; i++) entry_free(s->tab[i]);
    free(s->tab);
    s->tab = NULL;
    s->tabcap = s->nent = 0;
    s->seq = 0;
    for (size_t i = 0; i < s->nh; i++) {
        free(s->hs[i].vig);
        s->hs[i].vig = NULL;
        s->hs[i].nvig = s->hs[i].capvig = 0;
        s->hs[i].travado = false;
    }
    s->entries_loaded = false;
}

/* Descarta tudo: a próxima operação relê o disco. */
static void state_clear(user_state *s) {
    entries_clear(s);
    for (size_t i = 0; i < s->nh; i++) def_free(&s->hs[i].d);
    free(s->hs);
    s->hs = NULL;
    s->nh = s->caph = 0;
    s->habits_loaded = false;
}

static habit *find_habit(user_state *s, const char *hid) {
    for (size_t i = 0; i < s->nh; i++)
        if (memcmp(s->hs[i].id, hid, ID_LEN) == 0) return &s->hs[i];
    return NULL;
}

/* ------------------------------------------------------------------------------------ */
/* Carga do disco                                                                        */

static habits_result load_habits(habits *h, user_state *s) {
    if (s->habits_loaded) return HABITS_OK;
    json_value *doc = NULL;
    if (storage_doc_read(h->st, s->uid, DOC_NAME, &doc) != 0) {
        if (errno == ENOENT) {
            s->habits_loaded = true;
            return HABITS_OK;
        }
        if (errno == ENOMEM) return HABITS_ERR_INTERNAL;
        warn(h, s->uid, "%s ilegível: %s", DOC_NAME, storage_last_error());
        return HABITS_ERR_HABITS_UNREADABLE;
    }
    const json_value *arr = json_object_get(doc, "habitos");
    size_t n = json_array_len(arr);
    habits_result r = HABITS_OK;
    char why[192] = "";
    if (arr == NULL || json_type_of(arr) != JSON_ARRAY) {
        snprintf(why, sizeof why, "\"habitos\" precisa ser uma lista");
        r = HABITS_ERR_HABITS_UNREADABLE;
    } else if (n > 0 && (s->hs = calloc(n, sizeof *s->hs)) == NULL) {
        r = HABITS_ERR_INTERNAL;
    }
    s->caph = n;
    for (size_t i = 0; r == HABITS_OK && i < n; i++) {
        const json_value *it = json_array_get(arr, i);
        habit *hb = &s->hs[i];
        habits_error e = {""};
        if (!get_id(json_object_get(it, "id"), hb->id) || find_habit(s, hb->id) != NULL) {
            snprintf(why, sizeof why, "hábito %zu: id ausente, malformado ou repetido", i);
            r = HABITS_ERR_HABITS_UNREADABLE;
            break;
        }
        habits_result pr = parse_def(it, true, &hb->d, &e);
        if (pr == HABITS_ERR_INTERNAL) {
            r = pr;
        } else if (pr != HABITS_OK) {
            snprintf(why, sizeof why, "hábito %zu: %s%s%s", i, habits_result_code(pr),
                     e.campo[0] ? " em " : "", e.campo);
            r = HABITS_ERR_HABITS_UNREADABLE;
        } else {
            s->nh++;
        }
    }
    json_free(doc);
    if (r != HABITS_OK) {
        if (r == HABITS_ERR_HABITS_UNREADABLE) warn(h, s->uid, "%s ilegível: %s", DOC_NAME, why);
        state_clear(s);
        return r;
    }
    s->habits_loaded = true;
    return HABITS_OK;
}

typedef struct {
    habits *h;
    user_state *s;
    const char *why;
    size_t line; /* linha do evento em processamento */
} replay_ctx;

#define REPLAY_BAD 1
#define REPLAY_NOMEM 2

/* Lê um registro gravado em `add` ou `edit`. Devolve 0, REPLAY_BAD (com rc->why) ou REPLAY_NOMEM.
 * Em sucesso *valor e *nota são de posse do chamador. */
static int read_stored(replay_ctx *rc, const json_value *reg, entry_in *in, size_t *habit_idx,
                       json_value **valor) {
    *valor = NULL;
    memset(in, 0, sizeof *in);
    rc->why = "registro malformado";
    if (reg == NULL || json_type_of(reg) != JSON_OBJECT || !get_id(json_object_get(reg, "id"), in->id))
        return REPLAY_BAD;
    habit *hb = get_id(json_object_get(reg, "habito_id"), in->habito) ? find_habit(rc->s, in->habito)
                                                                      : NULL;
    if (hb == NULL) {
        rc->why = "hábito inexistente";
        return REPLAY_BAD;
    }
    *habit_idx = (size_t)(hb - rc->s->hs);
    size_t n;
    const char *ds = json_string(json_object_get(reg, "data"), &n);
    if (!cal_parse(ds, n, &in->data)) {
        rc->why = "data inválida";
        return REPLAY_BAD;
    }
    const char *ms = json_string(json_object_get(reg, "momento_do_registro"), &n);
    if (!cal_valid_moment(ms, n)) {
        rc->why = "momento_do_registro inválido";
        return REPLAY_BAD;
    }
    memcpy(in->momento, ms, CAL_MOMENT_LEN + 1);
    measure_result mr = hb->d.tipo->validate_value(hb->d.params, json_object_get(reg, "valor"),
                                                   valor, NULL);
    if (mr != MEASURE_OK) {
        rc->why = "valor inválido para o hábito";
        return mr == MEASURE_NOMEM ? REPLAY_NOMEM : REPLAY_BAD;
    }
    bool nomem;
    if (!parse_note(json_object_get(reg, "nota"), &in->nota, &in->nota_len, &nomem)) {
        json_free(*valor);
        *valor = NULL;
        rc->why = "nota inválida";
        return nomem ? REPLAY_NOMEM : REPLAY_BAD;
    }
    return 0;
}

static int replay_event(void *ctx, const json_value *ev, size_t line) {
    replay_ctx *rc = ctx;
    rc->line = line;
    user_state *s = rc->s;
    const json_value *kind = json_object_get(ev, "evento");
    bool add = is_text(kind, "add"), edit = is_text(kind, "edit");
    if (is_text(kind, "del")) {
        char id[ID_LEN + 1];
        entry *en = get_id(json_object_get(ev, "id"), id) ? tab_find(s, id_key(id)) : NULL;
        if (en == NULL || en->excluido) {
            rc->why = "del de registro inexistente ou já excluído";
            return REPLAY_BAD;
        }
        en->excluido = true;
        json_free(en->valor);
        free(en->nota);
        en->valor = NULL;
        en->nota = NULL;
        return 0;
    }
    if (!add && !edit) {
        rc->why = "evento desconhecido";
        return REPLAY_BAD;
    }
    entry_in in;
    size_t hi;
    json_value *valor;
    int r = read_stored(rc, json_object_get(ev, "registro"), &in, &hi, &valor);
    if (r != 0) return r;
    entry *en = tab_find(s, id_key(in.id));
    if (add) {
        if (en != NULL) {
            rc->why = "add com ID já usado";
            r = REPLAY_BAD;
        } else if (tab_reserve(s) != 0 || (en = calloc(1, sizeof *en)) == NULL) {
            r = REPLAY_NOMEM;
        } else {
            memcpy(en->id, in.id, sizeof en->id);
            en->key = id_key(in.id);
            en->habit = hi;
            en->seq = ++s->seq;
            memcpy(en->momento, in.momento, sizeof en->momento);
            tab_insert(s, en);
            s->hs[hi].travado = true;
        }
    } else if (en == NULL || en->excluido) {
        rc->why = "edit de registro inexistente ou excluído";
        r = REPLAY_BAD;
    } else if (en->habit != hi || strcmp(en->momento, in.momento) != 0) {
        rc->why = "edit muda habito_id ou momento_do_registro";
        r = REPLAY_BAD;
    }
    if (r != 0) {
        json_free(valor);
        free(in.nota);
        return r;
    }
    json_free(en->valor);
    free(en->nota);
    en->data = in.data;
    en->valor = valor;
    en->nota = in.nota;
    en->nota_len = in.nota_len;
    return 0;
}

static int cmp_entry(const void *a, const void *b) {
    const entry *x = *(entry *const *)a, *y = *(entry *const *)b;
    if (x->data != y->data) return x->data < y->data ? -1 : 1;
    return x->seq < y->seq ? -1 : x->seq > y->seq;
}

static habits_result load_entries(habits *h, user_state *s) {
    habits_result r = load_habits(h, s);
    if (r != HABITS_OK || s->entries_loaded) return r;
    replay_ctx rc = {h, s, "", 0};
    size_t bad = 0;
    errno = 0;
    int rr = storage_log_read(h->st, s->uid, LOG_NAME, replay_event, &rc, &bad);
    if (rr == 0) {
        /* Vetores por hábito, só com vigentes, na ordem (data, seq). */
        for (size_t i = 0; rr == 0 && i < s->tabcap; i++) {
            entry *en = s->tab[i];
            if (en == NULL || en->excluido) continue;
            habit *hb = &s->hs[en->habit];
            if (vig_reserve(hb) != 0) rr = REPLAY_NOMEM;
            else hb->vig[hb->nvig++] = en;
        }
        for (size_t i = 0; rr == 0 && i < s->nh; i++)
            if (s->hs[i].nvig > 1) /* vig é NULL sem registros */
                qsort(s->hs[i].vig, s->hs[i].nvig, sizeof *s->hs[i].vig, cmp_entry);
    }
    if (rr == 0) {
        s->entries_loaded = true;
        return HABITS_OK;
    }
    int err = errno;
    entries_clear(s);
    if (rr == REPLAY_NOMEM || (rr == -1 && err == ENOMEM)) return HABITS_ERR_INTERNAL;
    if (rr == -1 && err == EBADMSG)
        warn(h, s->uid, "%s ilegível na linha %zu: linha danificada", LOG_NAME, bad);
    else if (rr == REPLAY_BAD)
        warn(h, s->uid, "%s ilegível na linha %zu: %s", LOG_NAME, rc.line, rc.why);
    else
        warn(h, s->uid, "%s ilegível: %s", LOG_NAME, storage_last_error());
    return HABITS_ERR_ENTRIES_UNREADABLE;
}

/* ------------------------------------------------------------------------------------ */
/* Gravação                                                                              */

/* Documento com os hábitos atuais; over substitui a definição de hs[idx]; extra (com extra_id) é
 * acrescentado no fim. NULL sem memória. */
static json_value *build_doc(const user_state *s, size_t idx, const habit_def *over,
                             const char *extra_id, const habit_def *extra) {
    json_value *arr = json_new_array();
    for (size_t i = 0; i < s->nh; i++)
        json_array_put(&arr, habit_json(s->hs[i].id, i == idx && over ? over : &s->hs[i].d));
    if (extra != NULL) json_array_put(&arr, habit_json(extra_id, extra));
    json_value *doc = json_new_object();
    json_object_put(&doc, "v", json_new_number(1));
    json_object_put(&doc, "habitos", arr);
    return doc;
}

/* Grava o documento (consumido). Falha de disco descarta o estado. */
static habits_result save_doc(habits *h, user_state *s, json_value *doc) {
    if (doc == NULL) return HABITS_ERR_INTERNAL;
    size_t len;
    char *text = json_serialize(doc, &len);
    habits_result r = HABITS_OK;
    if (text == NULL) r = HABITS_ERR_INTERNAL;
    else if (len > DOC_MAX) r = HABITS_ERR_LIMIT_REACHED;
    free(text);
    if (r == HABITS_OK && storage_doc_write(h->st, s->uid, DOC_NAME, doc) != 0) {
        r = HABITS_ERR_INTERNAL;
        state_clear(s);
    }
    json_free(doc);
    return r;
}

/* Anexa o evento (consumido) ao log. Linha longa demais → LIMIT_REACHED sem gravar. Falha de
 * disco descarta o estado. */
static habits_result append_event(habits *h, user_state *s, json_value *ev) {
    if (ev == NULL) return HABITS_ERR_INTERNAL;
    size_t len;
    char *text = json_serialize(ev, &len);
    habits_result r = HABITS_OK;
    if (text == NULL) r = HABITS_ERR_INTERNAL;
    else if (len > STORAGE_LOG_LINE_MAX) r = HABITS_ERR_LIMIT_REACHED;
    free(text);
    if (r == HABITS_OK && storage_log_append(h->st, s->uid, LOG_NAME, ev) != 0) {
        r = errno == EBADMSG ? HABITS_ERR_ENTRIES_UNREADABLE : HABITS_ERR_INTERNAL;
        if (r == HABITS_ERR_ENTRIES_UNREADABLE)
            warn(h, s->uid, "%s ilegível: %s", LOG_NAME, storage_last_error());
        state_clear(s);
    }
    json_free(ev);
    return r;
}

/* {"v":1,"evento":kind,"registro":reg}; reg é consumido. */
static json_value *record_event(const char *kind, json_value *reg) {
    json_value *ev = json_new_object();
    json_object_put(&ev, "v", json_new_number(1));
    json_object_put(&ev, "evento", str(kind));
    json_object_put(&ev, "registro", reg);
    return ev;
}

/* ------------------------------------------------------------------------------------ */
/* Abertura, estados e lock                                                              */

static int64_t real_clock(void *ctx) {
    (void)ctx;
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int habits_open(storage *st, habits_clock clock, void *ctx, habits **out) {
    if (out != NULL) *out = NULL;
    if (st == NULL || out == NULL) {
        errno = EINVAL;
        return -1;
    }
    habits *h = calloc(1, sizeof *h);
    if (h == NULL) return -1;
    if (pthread_mutex_init(&h->reg, NULL) != 0) {
        free(h);
        errno = ENOMEM;
        return -1;
    }
    h->st = st;
    h->clock = clock ? clock : real_clock;
    h->ctx = ctx;
    *out = h;
    return 0;
}

void habits_close(habits *h) {
    if (h == NULL) return;
    user_state *s = h->users;
    while (s != NULL) {
        user_state *next = s->next;
        state_clear(s);
        free(s);
        s = next;
    }
    pthread_mutex_destroy(&h->reg);
    free(h);
}

/* Toma o lock do usuário e acha (ou cria) o seu estado. Em erro o lock não fica seguro. */
static habits_result begin(habits *h, const char *uid, user_state **out) {
    if (storage_user_lock(h->st, uid) != 0) return HABITS_ERR_INTERNAL;
    pthread_mutex_lock(&h->reg);
    user_state *s = h->users;
    while (s != NULL && strcmp(s->uid, uid) != 0) s = s->next;
    if (s == NULL && (s = calloc(1, sizeof *s)) != NULL) {
        memcpy(s->uid, uid, ID_LEN + 1);
        s->next = h->users;
        h->users = s;
    }
    pthread_mutex_unlock(&h->reg);
    if (s == NULL) {
        storage_user_unlock(h->st, uid);
        return HABITS_ERR_INTERNAL;
    }
    *out = s;
    return HABITS_OK;
}

static void end(habits *h, const char *uid) { storage_user_unlock(h->st, uid); }

#ifdef NOTCHLOG_TEST_HOOKS
void habits_test_forget(habits *h, const char *uid) {
    user_state *s;
    if (begin(h, uid, &s) != HABITS_OK) return;
    state_clear(s);
    end(h, uid);
}
#endif

/* Começa uma operação sobre um hábito: valida hid, toma o lock, carrega (com registros, se
 * entries) e acha o hábito. Com HABITS_OK o lock fica seguro e o chamador termina com end. */
static habits_result begin_habit(habits *h, const char *uid, const char *hid, bool entries,
                                 user_state **s, habit **hb) {
    if (!storage_valid_id(hid)) return HABITS_ERR_HABIT_NOT_FOUND;
    habits_result r = begin(h, uid, s);
    if (r != HABITS_OK) return r;
    r = entries ? load_entries(h, *s) : load_habits(h, *s);
    if (r == HABITS_OK && (*hb = find_habit(*s, hid)) == NULL) r = HABITS_ERR_HABIT_NOT_FOUND;
    if (r != HABITS_OK) end(h, uid);
    return r;
}

/* ------------------------------------------------------------------------------------ */
/* Hábitos                                                                               */

habits_result habits_list(habits *h, const char *uid, json_value **out) {
    *out = NULL;
    user_state *s;
    habits_result r = begin(h, uid, &s);
    if (r != HABITS_OK) return r;
    r = load_habits(h, s);
    if (r == HABITS_OK) {
        json_value *arr = json_new_array();
        for (size_t i = 0; i < s->nh; i++) json_array_put(&arr, habit_json(s->hs[i].id, &s->hs[i].d));
        *out = wrap("habitos", arr);
        if (*out == NULL) r = HABITS_ERR_INTERNAL;
    }
    end(h, uid);
    return r;
}

/* {"v":1,"habito":…} com a definição d; NULL sem memória. */
static json_value *habit_body(const char *id, const habit_def *d) {
    return wrap("habito", habit_json(id, d));
}

habits_result habits_get(habits *h, const char *uid, const char *hid, json_value **out) {
    *out = NULL;
    user_state *s;
    habit *hb;
    habits_result r = begin_habit(h, uid, hid, false, &s, &hb);
    if (r != HABITS_OK) return r;
    *out = habit_body(hb->id, &hb->d);
    end(h, uid);
    return *out ? HABITS_OK : HABITS_ERR_INTERNAL;
}

habits_result habits_create(habits *h, const char *uid, const json_value *body, json_value **out,
                            habits_error *e) {
    *out = NULL;
    habit_def d;
    habits_result r = parse_def(body, false, &d, e);
    if (r != HABITS_OK) return r;
    user_state *s;
    if ((r = begin(h, uid, &s)) != HABITS_OK) {
        def_free(&d);
        return r;
    }
    char id[ID_LEN + 1];
    json_value *resp = NULL;
    r = load_habits(h, s);
    if (r == HABITS_OK && s->nh >= HABITS_MAX) r = HABITS_ERR_LIMIT_REACHED;
    if (r == HABITS_OK) {
        do {
            if (storage_new_id(id) != 0) r = HABITS_ERR_INTERNAL;
        } while (r == HABITS_OK && find_habit(s, id) != NULL);
    }
    if (r == HABITS_OK && s->nh == s->caph) {
        size_t nc = s->caph ? s->caph * 2 : 8;
        habit *nh = realloc(s->hs, nc * sizeof *nh);
        if (nh == NULL) r = HABITS_ERR_INTERNAL;
        else {
            s->hs = nh;
            s->caph = nc;
        }
    }
    if (r == HABITS_OK && (resp = habit_body(id, &d)) == NULL) r = HABITS_ERR_INTERNAL;
    if (r == HABITS_OK) r = save_doc(h, s, build_doc(s, SIZE_MAX, NULL, id, &d));
    if (r == HABITS_OK && s->habits_loaded) {
        habit *hb = &s->hs[s->nh++];
        memset(hb, 0, sizeof *hb);
        memcpy(hb->id, id, sizeof hb->id);
        hb->d = d;
        d.nome = d.params = NULL;
    }
    end(h, uid);
    def_free(&d);
    if (r != HABITS_OK) {
        json_free(resp);
        return r;
    }
    *out = resp;
    return HABITS_OK;
}

habits_result habits_update(habits *h, const char *uid, const char *hid, const json_value *body,
                            json_value **out, habits_error *e) {
    *out = NULL;
    if (!storage_valid_id(hid)) return HABITS_ERR_HABIT_NOT_FOUND;
    habit_def d;
    habits_result r = parse_def(body, true, &d, e);
    if (r != HABITS_OK) return r;
    user_state *s;
    habit *hb;
    if ((r = begin_habit(h, uid, hid, true, &s, &hb)) != HABITS_OK) {
        def_free(&d);
        return r;
    }
    if (hb->travado) {
        measure_error me = {""};
        if (d.perder != hb->d.perder) r = fail(e, HABITS_ERR_HABIT_LOCKED, "direcao");
        else if (d.tipo != hb->d.tipo) r = fail(e, HABITS_ERR_HABIT_LOCKED, "tipo_medida");
        else if (!d.tipo->params_locked_change(hb->d.params, d.params, &me))
            r = fail_sub(e, HABITS_ERR_HABIT_LOCKED, "parametros", me.campo);
    }
    json_value *resp = NULL;
    if (r == HABITS_OK && (resp = habit_body(hb->id, &d)) == NULL) r = HABITS_ERR_INTERNAL;
    if (r == HABITS_OK) r = save_doc(h, s, build_doc(s, (size_t)(hb - s->hs), &d, NULL, NULL));
    if (r == HABITS_OK) { /* save_doc não descarta o estado em sucesso: hb continua válido */
        habit_def old = hb->d;
        hb->d = d;
        d = old;
    }
    end(h, uid);
    def_free(&d);
    if (r != HABITS_OK) {
        json_free(resp);
        return r;
    }
    *out = resp;
    return HABITS_OK;
}

habits_result habits_archive(habits *h, const char *uid, const char *hid, json_value **out) {
    *out = NULL;
    user_state *s;
    habit *hb;
    habits_result r = begin_habit(h, uid, hid, false, &s, &hb);
    if (r != HABITS_OK) return r;
    habit_def d = hb->d; /* cópia rasa: os ponteiros continuam do hábito */
    d.arquivado = true;
    json_value *resp = habit_body(hb->id, &d);
    if (resp == NULL) r = HABITS_ERR_INTERNAL;
    else if (!hb->d.arquivado)
        r = save_doc(h, s, build_doc(s, (size_t)(hb - s->hs), &d, NULL, NULL));
    if (r == HABITS_OK) hb->d.arquivado = true;
    end(h, uid);
    if (r != HABITS_OK) {
        json_free(resp);
        return r;
    }
    *out = resp;
    return HABITS_OK;
}

/* ------------------------------------------------------------------------------------ */
/* Registros                                                                             */

habits_result habits_entries(habits *h, const char *uid, const char *hid, const cal_day *from,
                             const cal_day *to, json_value **out) {
    *out = NULL;
    if (!storage_valid_id(hid)) return HABITS_ERR_HABIT_NOT_FOUND;
    if (from != NULL && to != NULL && *from > *to) return HABITS_ERR_INVALID_RANGE;
    user_state *s;
    habit *hb;
    habits_result r = begin_habit(h, uid, hid, true, &s, &hb);
    if (r != HABITS_OK) return r;
    size_t lo = from ? vig_lower(hb, *from) : 0;
    size_t hi = to ? vig_lower(hb, *to + 1) : hb->nvig;
    json_value *arr = json_new_array();
    for (size_t i = hi; i-- > lo;) json_array_put(&arr, entry_json(s, hb->vig[i]));
    *out = wrap("registros", arr);
    end(h, uid);
    return *out ? HABITS_OK : HABITS_ERR_INTERNAL;
}

/* Valor do corpo validado pelo tipo do hábito. */
static habits_result check_value(const habit *hb, const json_value *in, json_value **out,
                                 habits_error *e) {
    measure_error me = {""};
    measure_result mr = hb->d.tipo->validate_value(hb->d.params, in, out, &me);
    if (mr == MEASURE_OK) return HABITS_OK;
    return mr == MEASURE_NOMEM ? HABITS_ERR_INTERNAL
                               : fail_sub(e, HABITS_ERR_INVALID_VALUE, "valor", me.campo);
}

habits_result habits_entry_add(habits *h, const char *uid, const char *hid,
                               const json_value *body, json_value **out, habits_error *e) {
    *out = NULL;
    if (!storage_valid_id(hid)) return HABITS_ERR_HABIT_NOT_FOUND;
    entry_in in;
    habits_result r = parse_entry_body(h, body, &in, e);
    if (r != HABITS_OK) return r;
    user_state *s;
    habit *hb;
    if ((r = begin_habit(h, uid, hid, true, &s, &hb)) != HABITS_OK) {
        free(in.nota);
        return r;
    }
    entry *en = NULL;
    json_value *valor = NULL, *resp = NULL;
    if (hb->d.arquivado) r = HABITS_ERR_HABIT_ARCHIVED;
    if (r == HABITS_OK) r = check_value(hb, in.valor_in, &valor, e);
    /* Memória antes, disco depois, estado por último (research R6). */
    if (r == HABITS_OK && (tab_reserve(s) != 0 || vig_reserve(hb) != 0 ||
                           (en = calloc(1, sizeof *en)) == NULL))
        r = HABITS_ERR_INTERNAL;
    if (r == HABITS_OK) {
        do {
            if (storage_new_id(en->id) != 0) r = HABITS_ERR_INTERNAL;
            en->key = id_key(en->id);
        } while (r == HABITS_OK && tab_find(s, en->key) != NULL);
    }
    if (r == HABITS_OK) {
        en->habit = (size_t)(hb - s->hs);
        en->data = in.data;
        en->seq = s->seq + 1;
        memcpy(en->momento, in.momento, sizeof en->momento);
        en->valor = valor;
        en->nota = in.nota;
        en->nota_len = in.nota_len;
        valor = NULL;
        in.nota = NULL;
        json_value *reg = entry_json(s, en);
        resp = wrap("registro", json_clone(reg));
        if (resp == NULL) {
            json_free(reg);
            r = HABITS_ERR_INTERNAL;
        } else {
            r = append_event(h, s, record_event("add", reg));
        }
    }
    if (r == HABITS_OK) {
        s->seq = en->seq;
        tab_insert(s, en);
        vig_insert(hb, en);
        hb->travado = true;
        en = NULL;
    }
    end(h, uid);
    entry_free(en);
    json_free(valor);
    free(in.nota);
    if (r != HABITS_OK) {
        json_free(resp);
        return r;
    }
    *out = resp;
    return HABITS_OK;
}

/* Começa uma operação sobre um registro vigente; como begin_habit. */
static habits_result begin_entry(habits *h, const char *uid, const char *eid, user_state **s,
                                 entry **en) {
    if (!storage_valid_id(eid)) return HABITS_ERR_ENTRY_NOT_FOUND;
    habits_result r = begin(h, uid, s);
    if (r != HABITS_OK) return r;
    r = load_entries(h, *s);
    if (r == HABITS_OK) {
        *en = tab_find(*s, id_key(eid));
        if (*en == NULL) r = HABITS_ERR_ENTRY_NOT_FOUND;
        else if ((*en)->excluido) r = HABITS_ERR_ENTRY_DELETED;
    }
    if (r != HABITS_OK) end(h, uid);
    return r;
}

habits_result habits_entry_update(habits *h, const char *uid, const char *eid,
                                  const json_value *body, json_value **out, habits_error *e) {
    *out = NULL;
    if (!storage_valid_id(eid)) return HABITS_ERR_ENTRY_NOT_FOUND;
    entry_in in;
    habits_result r = parse_entry_body(h, body, &in, e);
    if (r != HABITS_OK) return r;
    user_state *s;
    entry *en;
    if ((r = begin_entry(h, uid, eid, &s, &en)) != HABITS_OK) {
        free(in.nota);
        return r;
    }
    habit *hb = &s->hs[en->habit];
    json_value *valor = NULL, *resp = NULL;
    if (in.habito[0] && memcmp(in.habito, hb->id, ID_LEN) != 0)
        r = HABITS_ERR_HABIT_CHANGE_NOT_ALLOWED;
    if (r == HABITS_OK) r = check_value(hb, in.valor_in, &valor, e);
    if (r == HABITS_OK) {
        entry next = *en; /* snapshot completo do resultado; os ponteiros são do corpo */
        next.data = in.data;
        next.valor = valor;
        next.nota = in.nota;
        next.nota_len = in.nota_len;
        json_value *reg = entry_json(s, &next);
        resp = wrap("registro", json_clone(reg));
        if (resp == NULL) {
            json_free(reg);
            r = HABITS_ERR_INTERNAL;
        } else {
            r = append_event(h, s, record_event("edit", reg));
        }
    }
    if (r == HABITS_OK) {
        vig_remove(hb, en);
        json_free(en->valor);
        free(en->nota);
        en->data = in.data;
        en->valor = valor;
        en->nota = in.nota;
        en->nota_len = in.nota_len;
        valor = NULL;
        in.nota = NULL;
        vig_insert(hb, en); /* a posição liberada por vig_remove basta */
    }
    end(h, uid);
    json_free(valor);
    free(in.nota);
    if (r != HABITS_OK) {
        json_free(resp);
        return r;
    }
    *out = resp;
    return HABITS_OK;
}

habits_result habits_entry_delete(habits *h, const char *uid, const char *eid) {
    user_state *s;
    entry *en;
    habits_result r = begin_entry(h, uid, eid, &s, &en);
    if (r != HABITS_OK) return r;
    json_value *ev = json_new_object();
    json_object_put(&ev, "v", json_new_number(1));
    json_object_put(&ev, "evento", str("del"));
    json_object_put(&ev, "id", str(en->id));
    r = append_event(h, s, ev);
    if (r == HABITS_OK) {
        vig_remove(&s->hs[en->habit], en);
        en->excluido = true;
        json_free(en->valor);
        free(en->nota);
        en->valor = NULL;
        en->nota = NULL;
    }
    end(h, uid);
    return r;
}

/* ------------------------------------------------------------------------------------ */
/* Agregações                                                                            */

/* Registros vigentes de [lo, hi] como measure_entry (posse do chamador: free; nunca NULL em
 * sucesso, mesmo vazio). NULL sem memória. */
static measure_entry *slice(const habit *hb, cal_day lo, cal_day hi, size_t *n) {
    size_t a = vig_lower(hb, lo), b = vig_lower(hb, hi + 1);
    *n = b > a ? b - a : 0;
    measure_entry *es = malloc((*n + 1) * sizeof *es);
    if (es == NULL) return NULL;
    for (size_t i = 0; i < *n; i++) {
        es[i].data = hb->vig[a + i]->data;
        es[i].valor = hb->vig[a + i]->valor;
    }
    return es;
}

static size_t distinct_days(const measure_entry *es, size_t n) {
    size_t k = 0;
    for (size_t i = 0; i < n; i++)
        if (i == 0 || es[i].data != es[i - 1].data) k++;
    return k;
}

static habits_result from_measure(measure_result mr) {
    switch (mr) {
    case MEASURE_OK: return HABITS_OK;
    case MEASURE_INVALID_FIELD: return HABITS_ERR_INVALID_FIELD;
    case MEASURE_INVALID_QUERY: return HABITS_ERR_INVALID_QUERY;
    default: return HABITS_ERR_INTERNAL;
    }
}

/* Dias entre ref e o último registro com data ≤ ref; null se não houver. */
static json_value *days_since(const habit *hb, cal_day ref) {
    size_t p = vig_lower(hb, ref + 1);
    if (p == 0) return json_new_null();
    return json_new_number((double)(ref - hb->vig[p - 1]->data));
}

/* Valor agregado do dia de es[0..n) (null se n = 0). */
static habits_result day_value(const habit *hb, const measure_entry *es, size_t n,
                               json_value **out) {
    if (n == 0) {
        *out = json_new_null();
        return *out ? HABITS_OK : HABITS_ERR_INTERNAL;
    }
    return from_measure(hb->d.tipo->aggregate_day(hb->d.params, es, n, out));
}

habits_result habits_calendar(habits *h, const char *uid, const char *hid, cal_day from,
                              cal_day to, cal_day ref, json_value **out) {
    *out = NULL;
    if (!storage_valid_id(hid)) return HABITS_ERR_HABIT_NOT_FOUND;
    if (from > to || to - from + 1 > HABITS_CALENDAR_DAYS_MAX) return HABITS_ERR_INVALID_RANGE;
    user_state *s;
    habit *hb;
    habits_result r = begin_habit(h, uid, hid, true, &s, &hb);
    if (r != HABITS_OK) return r;
    size_t n;
    measure_entry *es = slice(hb, from, to, &n);
    json_value *dias = es ? json_new_array() : NULL;
    for (size_t i = 0; r == HABITS_OK && dias != NULL && i < n;) {
        size_t j = i;
        while (j < n && es[j].data == es[i].data) j++;
        json_value *val = NULL;
        r = day_value(hb, es + i, j - i, &val);
        json_value *d = json_new_object();
        json_object_put(&d, "data", date_json(es[i].data));
        json_object_put(&d, "valor", val);
        json_object_put(&d, "registros", json_new_number((double)(j - i)));
        json_array_put(&dias, d);
        i = j;
    }
    json_value *o = json_new_object();
    json_object_put(&o, "v", json_new_number(1));
    json_object_put(&o, "habito_id", str(hb->id));
    json_object_put(&o, "from", date_json(from));
    json_object_put(&o, "to", date_json(to));
    json_object_put(&o, "dias", dias);
    if (hb->d.perder) json_object_put(&o, "dias_desde_ultima_ocorrencia", days_since(hb, ref));
    end(h, uid);
    free(es);
    if (r == HABITS_OK && o == NULL) r = HABITS_ERR_INTERNAL;
    if (r != HABITS_OK) {
        json_free(o);
        return r;
    }
    *out = o;
    return HABITS_OK;
}

habits_result habits_series(habits *h, const char *uid, const char *hid, cal_period bucket,
                            cal_day from, cal_day to, const measure_query *q, json_value **out) {
    *out = NULL;
    if (!storage_valid_id(hid)) return HABITS_ERR_HABIT_NOT_FOUND;
    if (bucket != CAL_WEEK && bucket != CAL_MONTH) return HABITS_ERR_INVALID_QUERY;
    if (from > to || to - from + 1 > HABITS_SERIES_DAYS_MAX) return HABITS_ERR_INVALID_RANGE;
    user_state *s;
    habit *hb;
    habits_result r = begin_habit(h, uid, hid, true, &s, &hb);
    if (r != HABITS_OK) return r;
    measure_query mq = {0};
    if (q != NULL) mq = *q;
    mq.contar_dias = !hb->d.perder; /* só `feito` usa: dias distintos em criar */
    json_value *pontos = json_new_array();
    for (cal_day p = cal_period_start(bucket, from); r == HABITS_OK && p <= to;) {
        cal_day next = cal_period_next(bucket, p);
        size_t n, used = 0;
        measure_entry *es = slice(hb, p < from ? from : p, next - 1 > to ? to : next - 1, &n);
        json_value *val = NULL;
        r = es ? from_measure(hb->d.tipo->aggregate_bucket(hb->d.params, &mq, es, n, &val, &used))
               : HABITS_ERR_INTERNAL;
        free(es);
        char label[CAL_PERIOD_CAP];
        cal_period_label(bucket, p, label);
        json_value *pt = json_new_object();
        json_object_put(&pt, "periodo", str(label));
        json_object_put(&pt, "inicio", date_json(p));
        json_object_put(&pt, "valor", val);
        json_object_put(&pt, "registros", json_new_number((double)used));
        json_array_put(&pontos, pt);
        p = next;
    }
    json_value *o = json_new_object();
    json_object_put(&o, "v", json_new_number(1));
    json_object_put(&o, "habito_id", str(hb->id));
    json_object_put(&o, "bucket", str(bucket == CAL_WEEK ? "week" : "month"));
    json_object_put(&o, "from", date_json(from));
    json_object_put(&o, "to", date_json(to));
    json_object_put(&o, "pontos", pontos);
    end(h, uid);
    if (r == HABITS_OK && o == NULL) r = HABITS_ERR_INTERNAL;
    if (r != HABITS_OK) {
        json_free(o);
        return r;
    }
    *out = o;
    return HABITS_OK;
}

/* Um hábito do resumo do dia; NULL sem memória. *grupo: 0 esperados, 1 livres, 2 perder, −1 fora. */
static json_value *today_item(const user_state *s, const habit *hb, cal_day date, int *grupo) {
    const habit_def *d = &hb->d;
    *grupo = -1;
    json_value *periodo = NULL;
    if (d->perder) {
        *grupo = 2;
    } else if (d->freq == FREQ_LIVRE) {
        *grupo = 1;
    } else if (d->freq == FREQ_DIARIA) {
        *grupo = 0;
    } else if (d->freq == FREQ_DIAS_FIXOS) {
        if (d->dias >> (cal_weekday(date) - 1) & 1) *grupo = 0;
    } else {
        /* Presença pelos dias anteriores a date; contagem exibida incluindo date. */
        cal_day start = cal_period_start(d->freq == FREQ_X_SEMANA ? CAL_WEEK : CAL_MONTH, date);
        size_t n;
        measure_entry *es = slice(hb, start, date, &n);
        if (es == NULL) return NULL;
        size_t antes = n, todos = distinct_days(es, n);
        while (antes > 0 && es[antes - 1].data == date) antes--;
        if (distinct_days(es, antes) < (size_t)d->vezes) *grupo = 0;
        free(es);
        periodo = json_new_object();
        json_object_put(&periodo, "contagem", json_new_number((double)todos));
        json_object_put(&periodo, "alvo", json_new_number(d->vezes));
        if (periodo == NULL) return NULL;
    }
    if (*grupo < 0) { /* fora do dia: o chamador descarta */
        json_free(periodo);
        return json_new_null();
    }

    size_t n;
    measure_entry *es = slice(hb, date, date, &n);
    json_value *o = es ? json_new_object() : NULL;
    json_object_put(&o, "habito", habit_json(hb->id, d));
    json_value *regs = json_new_array();
    size_t first = vig_lower(hb, date);
    for (size_t i = 0; i < n; i++) json_array_put(&regs, entry_json(s, hb->vig[first + i]));
    json_object_put(&o, "registros", regs);
    json_value *val = NULL;
    if (es != NULL && day_value(hb, es, n, &val) != HABITS_OK) val = NULL;
    json_object_put(&o, "valor_do_dia", val);
    free(es);
    if (periodo != NULL) json_object_put(&o, "periodo", periodo);
    if (d->tem_meta) {
        es = slice(hb, cal_period_start(d->meta_periodo, date), date, &n);
        const measure_query none = {0};
        json_value *acc = NULL;
        size_t used;
        if (es == NULL ||
            d->tipo->aggregate_bucket(d->params, &none, es, n, &acc, &used) != MEASURE_OK)
            acc = NULL;
        free(es);
        json_value *m = json_new_object();
        json_object_put(&m, "valor", json_new_number(d->meta));
        json_object_put(&m, "periodo", str(period_names[d->meta_periodo]));
        json_object_put(&m, "acumulado", acc);
        json_object_put(&o, "meta", m);
    }
    if (d->perder) json_object_put(&o, "dias_desde_ultima_ocorrencia", days_since(hb, date));
    return o;
}

habits_result habits_today(habits *h, const char *uid, cal_day date, json_value **out) {
    *out = NULL;
    user_state *s;
    habits_result r = begin(h, uid, &s);
    if (r != HABITS_OK) return r;
    r = load_entries(h, s);
    if (r != HABITS_OK) {
        end(h, uid);
        return r;
    }
    json_value *grupos[3] = {json_new_array(), json_new_array(), json_new_array()};
    bool ok = grupos[0] && grupos[1] && grupos[2];
    for (size_t i = 0; ok && i < s->nh; i++) {
        if (s->hs[i].d.arquivado) continue;
        int g;
        json_value *it = today_item(s, &s->hs[i], date, &g);
        if (it == NULL) ok = false;
        else if (g < 0) json_free(it);
        else ok = json_array_append(grupos[g], it) == 0 || (json_free(it), false);
    }
    if (!ok) {
        end(h, uid);
        for (int g = 0; g < 3; g++) json_free(grupos[g]);
        return HABITS_ERR_INTERNAL;
    }
    json_value *o = json_new_object();
    json_object_put(&o, "v", json_new_number(1));
    json_object_put(&o, "data", date_json(date));
    json_object_put(&o, "esperados", grupos[0]);
    json_object_put(&o, "livres", grupos[1]);
    json_object_put(&o, "perder", grupos[2]);
    end(h, uid);
    if (o == NULL) return HABITS_ERR_INTERNAL; /* json_object_put já liberou os grupos */
    *out = o;
    return HABITS_OK;
}
