/*
 * content.c — leitura, validação e pré-serialização dos JSON de content/. Contratos em content.h;
 * decisões em specs/003-content-quiz-config/research.md (R2, R3, R5, R6, R11, R12).
 */
#include "content.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "config.h"
#include "json.h"

/* ------------------------------------------------------------------------------------ */
/* Tabelas fixas                                                                         */

static const char *const AREA_NAMES[AREA_COUNT] = {"tarefas", "projetos", "habitos_criar",
                                                   "habitos_perder"};
static const char *const DENS_NAMES[DENS_COUNT] = {"compacta", "espacada"};
static const char *const TOKEN_NAMES[CONTENT_TOKEN_COUNT] = {
    "--bg",    "--surface", "--text",  "--muted", "--border", "--accent",   "--cal-0",
    "--cal-1", "--cal-2",   "--cal-3", "--cal-4", "--font-body", "--font-mono"};
#define TOKEN_FONT_BODY 11
#define TOKEN_FONT_MONO 12

const char *area_name(area_id a) {
    return (unsigned)a < AREA_COUNT ? AREA_NAMES[a] : NULL;
}

const char *densidade_name(densidade_id d) {
    return (unsigned)d < DENS_COUNT ? DENS_NAMES[d] : NULL;
}

const char *content_token_name(size_t i) {
    return i < CONTENT_TOKEN_COUNT ? TOKEN_NAMES[i] : NULL;
}

static int name_index(const char *const *names, size_t n, const char *s, size_t len) {
    if (s == NULL) return -1;
    for (size_t i = 0; i < n; i++)
        if (strlen(names[i]) == len && memcmp(names[i], s, len) == 0) return (int)i;
    return -1;
}

int area_from_name(const char *s, size_t len) {
    return name_index(AREA_NAMES, AREA_COUNT, s, len);
}

int densidade_from_name(const char *s, size_t len) {
    return name_index(DENS_NAMES, DENS_COUNT, s, len);
}

/* ------------------------------------------------------------------------------------ */
/* Estrutura                                                                             */

typedef struct {
    const char *id, *texto; /* texto = chave de strings.json */
} c_item;

typedef struct {
    const char *id, *texto;
    const char *tok[CONTENT_TOKEN_COUNT];
} c_theme;

typedef struct {
    const char *id, *texto;
    const char *body, *mono;
} c_font;

typedef struct {
    const char *id, *texto;
    quiz_tipo tipo;
    bool obrig;
    unsigned min, max;
    size_t n_opts;
    c_item opts[CONTENT_OPTIONS_MAX];
} c_question;

enum { DOC_STRINGS, DOC_THEMES, DOC_PRESETS, DOC_QUIZ, DOC_RULES, DOC_COUNT };
static const char *const DOC_FILES[DOC_COUNT] = {"strings.json", "themes.json", "presets.json",
                                                 "quiz.json", "quiz_rules.json"};

struct content {
    json_value *doc[DOC_COUNT]; /* árvores lidas; os ponteiros abaixo são emprestados delas */
    const json_value *textos;
    c_theme themes[CONTENT_THEMES_MAX];
    size_t n_themes;
    c_font fonts[CONTENT_FONTS_MAX];
    size_t n_fonts;
    const char *dens_texto[DENS_COUNT];
    int def_paleta, def_fonte;
    densidade_id def_dens;
    c_item presets[CONTENT_PRESETS_MAX];
    size_t n_presets;
    c_question qs[CONTENT_QUESTIONS_MAX];
    size_t n_qs;
    content_rule *rules;
    size_t n_rules;
    char *json[CONTENT_JSON_COUNT];
    size_t json_len[CONTENT_JSON_COUNT];
};

/* ------------------------------------------------------------------------------------ */
/* Mensagens de erro                                                                     */

typedef struct {
    const char *dir;
    const char *file;
    char *err;
    size_t cap;
} loader;

/* Escreve "<dir>/<arquivo>: [<item>: ]<motivo>" em l->err, define errno e devolve −1. */
static int fail(loader *l, int e, const char *item, const char *fmt, ...) {
    if (l->err != NULL && l->cap > 0) {
        int n = snprintf(l->err, l->cap, "%s/%s: ", l->dir, l->file);
        if (n >= 0 && (size_t)n < l->cap && item != NULL && item[0] != '\0') {
            int m = snprintf(l->err + n, l->cap - (size_t)n, "%s: ", item);
            if (m > 0) n += m;
        }
        if (n >= 0 && (size_t)n < l->cap) {
            va_list ap;
            va_start(ap, fmt);
            vsnprintf(l->err + n, l->cap - (size_t)n, fmt, ap);
            va_end(ap);
        }
    }
    errno = e;
    return -1;
}

/* Cópia imprimível e curta de s[0..len) para citar em mensagens ("?" no lugar do resto). */
static const char *shown(char *buf, size_t cap, const char *s, size_t len) {
    size_t o = 0;
    for (size_t i = 0; i < len && o + 4 < cap; i++) {
        unsigned char b = (unsigned char)s[i];
        buf[o++] = (b >= 0x20 && b < 0x7f && b != '"') ? (char)b : '?';
    }
    if (o + 4 >= cap && o < len) {
        buf[o++] = '.';
        buf[o++] = '.';
        buf[o++] = '.';
    }
    buf[o] = '\0';
    return buf;
}

/* ------------------------------------------------------------------------------------ */
/* Validações genéricas                                                                  */

static bool valid_id(const char *s, size_t len) {
    if (s == NULL || len == 0 || len > CONTENT_ID_MAX) return false;
    for (size_t i = 0; i < len; i++) {
        char ch = s[i];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_')) return false;
    }
    return true;
}

static bool valid_text_key(const char *s, size_t len) {
    if (len == 0 || len > CONTENT_KEY_MAX) return false;
    for (size_t i = 0; i < len; i++) {
        char ch = s[i];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '.'))
            return false;
    }
    return true;
}

static bool ci_contains(const char *s, size_t len, const char *needle) {
    size_t n = strlen(needle);
    for (size_t i = 0; i + n <= len; i++) {
        size_t k = 0;
        while (k < n) {
            char a = s[i + k];
            if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
            if (a != needle[k]) break;
            k++;
        }
        if (k == n) return true;
    }
    return false;
}

/* Allowlist de research R5: 1–128 bytes ASCII de [A-Za-z0-9 #,.%()-_+/"'], aspas de cada tipo
 * balanceadas, sem "/" seguido de "*", "url(", "expression(", "image(". */
static bool token_value_ok(const char *s, size_t len) {
    if (len == 0 || len > CONTENT_TOKEN_VALUE_MAX) return false;
    char quote = 0;
    for (size_t i = 0; i < len; i++) {
        char ch = s[i];
        bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                  (ch >= '0' && ch <= '9') || strchr(" #,.%()-_+/\"'", ch) != NULL;
        if (!ok || ch == '\0') return false;
        if (ch == '"' || ch == '\'') {
            if (quote == 0) quote = ch;
            else if (quote == ch) quote = 0;
        }
    }
    if (quote != 0) return false;
    return !ci_contains(s, len, "/*") && !ci_contains(s, len, "url(") &&
           !ci_contains(s, len, "expression(") && !ci_contains(s, len, "image(");
}

/* Recusa chaves fora de allowed[] no objeto obj. */
static int check_keys(loader *l, const json_value *obj, const char *item,
                      const char *const *allowed, size_t n) {
    for (size_t i = 0; i < json_object_len(obj); i++) {
        size_t klen;
        const char *k = json_object_key_at(obj, i, &klen);
        if (name_index(allowed, n, k, klen) < 0) {
            char b[64];
            return fail(l, EINVAL, item, "chave desconhecida \"%s\"", shown(b, sizeof b, k, klen));
        }
    }
    return 0;
}

static const char *type_label(json_type t) {
    switch (t) {
    case JSON_STRING: return "texto";
    case JSON_ARRAY: return "lista";
    case JSON_OBJECT: return "objeto";
    case JSON_BOOL: return "booleano";
    case JSON_NUMBER: return "número";
    default: return "nulo";
    }
}

/* Membro obrigatório de tipo t; NULL (com erro escrito) se ausente ou de outro tipo. */
static const json_value *need(loader *l, const json_value *obj, const char *item, const char *key,
                              json_type t) {
    const json_value *v = json_object_get(obj, key);
    if (v == NULL) {
        fail(l, EINVAL, item, "falta \"%s\"", key);
        return NULL;
    }
    if (json_type_of(v) != t) {
        fail(l, EINVAL, item, "\"%s\" deve ser %s", key, type_label(t));
        return NULL;
    }
    return v;
}

/* ------------------------------------------------------------------------------------ */
/* Leitura de arquivo                                                                    */

static int read_doc(loader *l, json_value **out, const char *const *root_keys, size_t n_keys) {
    *out = NULL;
    char path[4096];
    int pn = snprintf(path, sizeof path, "%s/%s", l->dir, l->file);
    if (pn < 0 || (size_t)pn >= sizeof path) return fail(l, EINVAL, NULL, "caminho longo demais");
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        if (errno == ENOENT) return fail(l, ENOENT, NULL, "ausente");
        return fail(l, errno == ENOMEM ? ENOMEM : EINVAL, NULL, "não foi possível abrir (%s)",
                    strerror(errno));
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        return fail(l, EINVAL, NULL, "não é um arquivo regular");
    }
    if (st.st_size > (off_t)CONTENT_FILE_MAX) {
        close(fd);
        return fail(l, EFBIG, NULL, "maior que %u KiB", CONTENT_FILE_MAX / 1024u);
    }
    size_t size = (size_t)st.st_size;
    if (size == 0) {
        close(fd);
        return fail(l, EINVAL, NULL, "vazio");
    }
    char *buf = malloc(size);
    if (buf == NULL) {
        close(fd);
        return fail(l, ENOMEM, NULL, "sem memória");
    }
    size_t have = 0;
    while (have < size) {
        ssize_t r = read(fd, buf + have, size - have);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        have += (size_t)r;
    }
    close(fd);
    if (have != size) {
        free(buf);
        return fail(l, EINVAL, NULL, "leitura incompleta");
    }
    json_limits lim = {.max_depth = CONTENT_JSON_DEPTH, .max_size = CONTENT_FILE_MAX};
    json_error je;
    json_value *doc = json_parse(buf, size, &lim, &je);
    free(buf);
    if (doc == NULL) {
        if (je.code == JSON_ERR_NOMEM) return fail(l, ENOMEM, NULL, "sem memória");
        return fail(l, EINVAL, NULL, "JSON inválido na linha %zu, coluna %zu: %s", je.line,
                    je.column, je.message);
    }
    if (json_type_of(doc) != JSON_OBJECT) {
        json_free(doc);
        return fail(l, EINVAL, NULL, "a raiz deve ser um objeto");
    }
    const json_value *v = json_object_get(doc, "v");
    if (v == NULL || json_type_of(v) != JSON_NUMBER) {
        json_free(doc);
        return fail(l, EINVAL, NULL, "falta \"v\": 1");
    }
    if (json_number(v) != 1.0) {
        json_free(doc);
        return fail(l, EINVAL, NULL, "versão não suportada (esperado \"v\": 1)");
    }
    if (check_keys(l, doc, NULL, root_keys, n_keys) != 0) {
        json_free(doc);
        return -1;
    }
    *out = doc;
    return 0;
}

/* ------------------------------------------------------------------------------------ */
/* Consultas                                                                             */

const char *content_text(const content *c, const char *key) {
    if (c == NULL || key == NULL) return NULL;
    return json_string(json_object_get(c->textos, key), NULL);
}

size_t content_theme_count(const content *c) { return c->n_themes; }

const char *content_theme_id(const content *c, size_t i) {
    return i < c->n_themes ? c->themes[i].id : NULL;
}

int content_theme_find(const content *c, const char *id, size_t len) {
    for (size_t i = 0; id != NULL && i < c->n_themes; i++)
        if (strlen(c->themes[i].id) == len && memcmp(c->themes[i].id, id, len) == 0) return (int)i;
    return -1;
}

size_t content_font_count(const content *c) { return c->n_fonts; }

const char *content_font_id(const content *c, size_t i) {
    return i < c->n_fonts ? c->fonts[i].id : NULL;
}

int content_font_find(const content *c, const char *id, size_t len) {
    for (size_t i = 0; id != NULL && i < c->n_fonts; i++)
        if (strlen(c->fonts[i].id) == len && memcmp(c->fonts[i].id, id, len) == 0) return (int)i;
    return -1;
}

void content_defaults(const content *c, int *paleta, int *fonte, densidade_id *dens) {
    if (paleta) *paleta = c->def_paleta;
    if (fonte) *fonte = c->def_fonte;
    if (dens) *dens = c->def_dens;
}

size_t content_question_count(const content *c) { return c->n_qs; }

const char *content_question_id(const content *c, size_t q) {
    return q < c->n_qs ? c->qs[q].id : NULL;
}

quiz_tipo content_question_type(const content *c, size_t q) {
    return q < c->n_qs ? c->qs[q].tipo : QUIZ_UNICA;
}

bool content_question_required(const content *c, size_t q) {
    return q < c->n_qs && c->qs[q].obrig;
}

void content_question_limits(const content *c, size_t q, unsigned *min, unsigned *max) {
    unsigned mn = 0, mx = 0;
    if (q < c->n_qs) {
        mn = c->qs[q].min;
        mx = c->qs[q].max;
    }
    if (min) *min = mn;
    if (max) *max = mx;
}

size_t content_option_count(const content *c, size_t q) {
    return q < c->n_qs ? c->qs[q].n_opts : 0;
}

const char *content_option_id(const content *c, size_t q, size_t o) {
    return q < c->n_qs && o < c->qs[q].n_opts ? c->qs[q].opts[o].id : NULL;
}

int content_question_find(const content *c, const char *id, size_t len) {
    for (size_t i = 0; id != NULL && i < c->n_qs; i++)
        if (strlen(c->qs[i].id) == len && memcmp(c->qs[i].id, id, len) == 0) return (int)i;
    return -1;
}

int content_option_find(const content *c, size_t q, const char *id, size_t len) {
    if (q >= c->n_qs || id == NULL) return -1;
    const c_question *qq = &c->qs[q];
    for (size_t i = 0; i < qq->n_opts; i++)
        if (strlen(qq->opts[i].id) == len && memcmp(qq->opts[i].id, id, len) == 0) return (int)i;
    return -1;
}

size_t content_rule_count(const content *c) { return c->n_rules; }

const content_rule *content_rule_at(const content *c, size_t i) {
    return i < c->n_rules ? &c->rules[i] : NULL;
}

const char *content_json(const content *c, content_json_kind k, size_t *len) {
    if ((unsigned)k >= CONTENT_JSON_COUNT) {
        if (len) *len = 0;
        return NULL;
    }
    if (len) *len = c->json_len[k];
    return c->json[k];
}

/* ------------------------------------------------------------------------------------ */
/* Carregamento por arquivo                                                              */

/* Referência de texto: string existente em strings.json. */
static int text_ref(loader *l, const content *c, const json_value *obj, const char *item,
                    const char **out) {
    const json_value *v = need(l, obj, item, "texto", JSON_STRING);
    if (v == NULL) return -1;
    size_t len;
    const char *k = json_string(v, &len);
    if (strlen(k) != len || content_text(c, k) == NULL) {
        char b[80];
        return fail(l, EINVAL, item, "texto desconhecido \"%s\"", shown(b, sizeof b, k, len));
    }
    *out = k;
    return 0;
}

/* Membro "id" no formato [a-z0-9_]{1,32}. */
static int item_id(loader *l, const json_value *obj, const char *item, const char **out) {
    const json_value *v = need(l, obj, item, "id", JSON_STRING);
    if (v == NULL) return -1;
    size_t len;
    const char *s = json_string(v, &len);
    if (!valid_id(s, len) || strlen(s) != len) {
        char b[64];
        return fail(l, EINVAL, item, "id inválido \"%s\"", shown(b, sizeof b, s, len));
    }
    *out = s;
    return 0;
}

static int load_strings(loader *l, content *c) {
    static const char *const keys[] = {"v", "textos"};
    if (read_doc(l, &c->doc[DOC_STRINGS], keys, 2) != 0) return -1;
    const json_value *t = need(l, c->doc[DOC_STRINGS], NULL, "textos", JSON_OBJECT);
    if (t == NULL) return -1;
    size_t n = json_object_len(t);
    if (n > CONTENT_STRINGS_MAX)
        return fail(l, EINVAL, "textos", "mais de %d entradas", CONTENT_STRINGS_MAX);
    for (size_t i = 0; i < n; i++) {
        size_t klen, vlen;
        const char *k = json_object_key_at(t, i, &klen);
        const json_value *v = json_object_value_at(t, i);
        char b[80], item[96];
        snprintf(item, sizeof item, "texto \"%s\"", shown(b, sizeof b, k, klen));
        if (!valid_text_key(k, klen)) return fail(l, EINVAL, item, "chave inválida");
        if (json_type_of(v) != JSON_STRING) return fail(l, EINVAL, item, "valor deve ser texto");
        const char *s = json_string(v, &vlen);
        if (vlen == 0 || vlen > CONTENT_TEXT_MAX || strlen(s) != vlen)
            return fail(l, EINVAL, item, "tamanho inválido (1–%d bytes)", CONTENT_TEXT_MAX);
    }
    c->textos = t;
    return 0;
}

/* Tokens de tema (want = todos os 13) ou de fonte (só --font-body/--font-mono). */
static int load_tokens(loader *l, const json_value *obj, const char *item, bool font,
                       const char **tok) {
    const json_value *t = need(l, obj, item, "tokens", JSON_OBJECT);
    if (t == NULL) return -1;
    char b[64];
    for (size_t i = 0; i < json_object_len(t); i++) {
        size_t klen;
        const char *k = json_object_key_at(t, i, &klen);
        int idx = name_index(TOKEN_NAMES, CONTENT_TOKEN_COUNT, k, klen);
        if (idx < 0 || (font && idx != TOKEN_FONT_BODY && idx != TOKEN_FONT_MONO))
            return fail(l, EINVAL, item, "token não permitido \"%s\"", shown(b, sizeof b, k, klen));
        const json_value *v = json_object_value_at(t, i);
        size_t vlen;
        const char *s = json_type_of(v) == JSON_STRING ? json_string(v, &vlen) : NULL;
        if (s == NULL || !token_value_ok(s, vlen))
            return fail(l, EINVAL, item, "valor inválido em \"%s\"", TOKEN_NAMES[idx]);
        tok[idx] = s;
    }
    for (size_t i = 0; i < CONTENT_TOKEN_COUNT; i++) {
        if (font && i != TOKEN_FONT_BODY && i != TOKEN_FONT_MONO) continue;
        if (tok[i] == NULL) return fail(l, EINVAL, item, "token faltante \"%s\"", TOKEN_NAMES[i]);
    }
    return 0;
}

static int load_themes(loader *l, content *c) {
    static const char *const keys[] = {"v", "temas", "fontes", "densidades", "padrao"};
    static const char *const item_keys[] = {"id", "texto", "tokens"};
    if (read_doc(l, &c->doc[DOC_THEMES], keys, 5) != 0) return -1;
    const json_value *doc = c->doc[DOC_THEMES];
    char item[96];

    const json_value *temas = need(l, doc, NULL, "temas", JSON_ARRAY);
    if (temas == NULL) return -1;
    size_t n = json_array_len(temas);
    if (n == 0 || n > CONTENT_THEMES_MAX)
        return fail(l, EINVAL, "temas", "quantidade inválida (1–%d)", CONTENT_THEMES_MAX);
    for (size_t i = 0; i < n; i++) {
        const json_value *t = json_array_get(temas, i);
        snprintf(item, sizeof item, "tema %zu", i);
        if (json_type_of(t) != JSON_OBJECT) return fail(l, EINVAL, item, "deve ser objeto");
        c_theme *th = &c->themes[i];
        if (item_id(l, t, item, &th->id) != 0) return -1;
        snprintf(item, sizeof item, "tema \"%s\"", th->id);
        if (check_keys(l, t, item, item_keys, 3) != 0) return -1;
        if (content_theme_find(c, th->id, strlen(th->id)) >= 0)
            return fail(l, EINVAL, item, "id duplicado");
        if (text_ref(l, c, t, item, &th->texto) != 0) return -1;
        if (load_tokens(l, t, item, false, th->tok) != 0) return -1;
        c->n_themes = i + 1;
    }

    const json_value *fontes = need(l, doc, NULL, "fontes", JSON_ARRAY);
    if (fontes == NULL) return -1;
    n = json_array_len(fontes);
    if (n == 0 || n > CONTENT_FONTS_MAX)
        return fail(l, EINVAL, "fontes", "quantidade inválida (1–%d)", CONTENT_FONTS_MAX);
    for (size_t i = 0; i < n; i++) {
        const json_value *f = json_array_get(fontes, i);
        snprintf(item, sizeof item, "fonte %zu", i);
        if (json_type_of(f) != JSON_OBJECT) return fail(l, EINVAL, item, "deve ser objeto");
        c_font *fo = &c->fonts[i];
        if (item_id(l, f, item, &fo->id) != 0) return -1;
        snprintf(item, sizeof item, "fonte \"%s\"", fo->id);
        if (check_keys(l, f, item, item_keys, 3) != 0) return -1;
        if (content_font_find(c, fo->id, strlen(fo->id)) >= 0)
            return fail(l, EINVAL, item, "id duplicado");
        if (text_ref(l, c, f, item, &fo->texto) != 0) return -1;
        const char *tok[CONTENT_TOKEN_COUNT] = {0};
        if (load_tokens(l, f, item, true, tok) != 0) return -1;
        fo->body = tok[TOKEN_FONT_BODY];
        fo->mono = tok[TOKEN_FONT_MONO];
        c->n_fonts = i + 1;
    }

    const json_value *dens = need(l, doc, NULL, "densidades", JSON_OBJECT);
    if (dens == NULL) return -1;
    if (check_keys(l, dens, "densidades", DENS_NAMES, DENS_COUNT) != 0) return -1;
    for (size_t d = 0; d < DENS_COUNT; d++) {
        const json_value *v = json_object_get(dens, DENS_NAMES[d]);
        if (v == NULL) return fail(l, EINVAL, "densidades", "falta \"%s\"", DENS_NAMES[d]);
        size_t len;
        const char *k = json_string(v, &len);
        char b[80];
        if (k == NULL || strlen(k) != len || content_text(c, k) == NULL)
            return fail(l, EINVAL, "densidades", "texto desconhecido \"%s\"",
                        k ? shown(b, sizeof b, k, len) : "");
        c->dens_texto[d] = k;
    }

    static const char *const pkeys[] = {"paleta", "fonte", "densidade"};
    const json_value *p = need(l, doc, NULL, "padrao", JSON_OBJECT);
    if (p == NULL || check_keys(l, p, "padrao", pkeys, 3) != 0) return -1;
    const json_value *pv[3];
    for (size_t i = 0; i < 3; i++)
        if ((pv[i] = need(l, p, "padrao", pkeys[i], JSON_STRING)) == NULL) return -1;
    size_t len;
    const char *s = json_string(pv[0], &len);
    char b[64];
    if ((c->def_paleta = content_theme_find(c, s, len)) < 0)
        return fail(l, EINVAL, "padrao", "paleta desconhecida \"%s\"", shown(b, sizeof b, s, len));
    s = json_string(pv[1], &len);
    if ((c->def_fonte = content_font_find(c, s, len)) < 0)
        return fail(l, EINVAL, "padrao", "fonte desconhecida \"%s\"", shown(b, sizeof b, s, len));
    s = json_string(pv[2], &len);
    int d = densidade_from_name(s, len);
    if (d < 0)
        return fail(l, EINVAL, "padrao", "densidade desconhecida \"%s\"",
                    shown(b, sizeof b, s, len));
    c->def_dens = (densidade_id)d;
    return 0;
}

static int load_presets(loader *l, content *c) {
    static const char *const keys[] = {"v", "presets"};
    static const char *const item_keys[] = {"id", "texto"};
    if (read_doc(l, &c->doc[DOC_PRESETS], keys, 2) != 0) return -1;
    const json_value *ps = need(l, c->doc[DOC_PRESETS], NULL, "presets", JSON_ARRAY);
    if (ps == NULL) return -1;
    size_t n = json_array_len(ps);
    if (n > CONTENT_PRESETS_MAX)
        return fail(l, EINVAL, "presets", "mais de %d presets", CONTENT_PRESETS_MAX);
    char item[96];
    for (size_t i = 0; i < n; i++) {
        const json_value *p = json_array_get(ps, i);
        snprintf(item, sizeof item, "preset %zu", i);
        if (json_type_of(p) != JSON_OBJECT) return fail(l, EINVAL, item, "deve ser objeto");
        c_item *it = &c->presets[i];
        if (item_id(l, p, item, &it->id) != 0) return -1;
        snprintf(item, sizeof item, "preset \"%s\"", it->id);
        if (check_keys(l, p, item, item_keys, 2) != 0) return -1;
        if (text_ref(l, c, p, item, &it->texto) != 0) return -1;
        if (strcmp(it->id, "personalizado") != 0)
            return fail(l, EINVAL, item, "a v1 aceita só o preset \"personalizado\"");
        c->n_presets = i + 1;
    }
    if (c->n_presets != 1)
        return fail(l, EINVAL, "presets", "a v1 exige exatamente o preset \"personalizado\"");
    return 0;
}

/* Inteiro não negativo ≤ 16 em obj[key]. */
static int small_uint(loader *l, const json_value *obj, const char *item, const char *key,
                      unsigned *out) {
    const json_value *v = need(l, obj, item, key, JSON_NUMBER);
    if (v == NULL) return -1;
    double d = json_number(v);
    if (d < 0 || d > CONTENT_OPTIONS_MAX || d != (double)(unsigned)d)
        return fail(l, EINVAL, item, "\"%s\" deve ser inteiro entre 0 e %d", key,
                    CONTENT_OPTIONS_MAX);
    *out = (unsigned)d;
    return 0;
}

static int load_quiz(loader *l, content *c) {
    static const char *const keys[] = {"v", "perguntas"};
    static const char *const q_keys[] = {"id", "tipo", "obrigatoria", "min", "max", "texto",
                                         "opcoes"};
    static const char *const o_keys[] = {"id", "texto"};
    if (read_doc(l, &c->doc[DOC_QUIZ], keys, 2) != 0) return -1;
    const json_value *qs = need(l, c->doc[DOC_QUIZ], NULL, "perguntas", JSON_ARRAY);
    if (qs == NULL) return -1;
    size_t n = json_array_len(qs);
    if (n == 0 || n > CONTENT_QUESTIONS_MAX)
        return fail(l, EINVAL, "perguntas", "quantidade inválida (1–%d)", CONTENT_QUESTIONS_MAX);
    char item[96], b[64];
    for (size_t i = 0; i < n; i++) {
        const json_value *q = json_array_get(qs, i);
        snprintf(item, sizeof item, "pergunta %zu", i);
        if (json_type_of(q) != JSON_OBJECT) return fail(l, EINVAL, item, "deve ser objeto");
        c_question *qq = &c->qs[i];
        if (item_id(l, q, item, &qq->id) != 0) return -1;
        snprintf(item, sizeof item, "pergunta \"%s\"", qq->id);
        if (check_keys(l, q, item, q_keys, 7) != 0) return -1;
        if (content_question_find(c, qq->id, strlen(qq->id)) >= 0)
            return fail(l, EINVAL, item, "id duplicado");

        const json_value *tipo = need(l, q, item, "tipo", JSON_STRING);
        if (tipo == NULL) return -1;
        size_t tlen;
        const char *ts = json_string(tipo, &tlen);
        if (tlen == 5 && memcmp(ts, "unica", 5) == 0) qq->tipo = QUIZ_UNICA;
        else if (tlen == 8 && memcmp(ts, "multipla", 8) == 0) qq->tipo = QUIZ_MULTIPLA;
        else return fail(l, EINVAL, item, "tipo inválido \"%s\"", shown(b, sizeof b, ts, tlen));

        const json_value *ob = need(l, q, item, "obrigatoria", JSON_BOOL);
        if (ob == NULL) return -1;
        qq->obrig = json_bool(ob);
        if (text_ref(l, c, q, item, &qq->texto) != 0) return -1;

        const json_value *opts = need(l, q, item, "opcoes", JSON_ARRAY);
        if (opts == NULL) return -1;
        size_t no = json_array_len(opts);
        if (no < 2 || no > CONTENT_OPTIONS_MAX)
            return fail(l, EINVAL, item, "quantidade de opções inválida (2–%d)",
                        CONTENT_OPTIONS_MAX);
        qq->n_opts = 0;
        for (size_t k = 0; k < no; k++) {
            const json_value *o = json_array_get(opts, k);
            char oitem[160];
            snprintf(oitem, sizeof oitem, "pergunta \"%s\" opção %zu", qq->id, k);
            if (json_type_of(o) != JSON_OBJECT) return fail(l, EINVAL, oitem, "deve ser objeto");
            c_item *it = &qq->opts[k];
            if (item_id(l, o, oitem, &it->id) != 0) return -1;
            snprintf(oitem, sizeof oitem, "pergunta \"%s\" opção \"%s\"", qq->id, it->id);
            if (check_keys(l, o, oitem, o_keys, 2) != 0) return -1;
            for (size_t j = 0; j < k; j++)
                if (strcmp(qq->opts[j].id, it->id) == 0)
                    return fail(l, EINVAL, oitem, "opção duplicada");
            if (text_ref(l, c, o, oitem, &it->texto) != 0) return -1;
            qq->n_opts = k + 1;
        }

        bool has_min = json_object_get(q, "min") != NULL;
        bool has_max = json_object_get(q, "max") != NULL;
        if (qq->tipo == QUIZ_UNICA) {
            if (has_min || has_max)
                return fail(l, EINVAL, item, "\"min\"/\"max\" só valem em perguntas \"multipla\"");
            qq->min = qq->obrig ? 1 : 0;
            qq->max = 1;
        } else {
            if (small_uint(l, q, item, "min", &qq->min) != 0) return -1;
            if (small_uint(l, q, item, "max", &qq->max) != 0) return -1;
            if (qq->max < 1) return fail(l, EINVAL, item, "\"max\" deve ser ao menos 1");
            if (qq->min > qq->max) return fail(l, EINVAL, item, "\"min\" maior que \"max\"");
            if (qq->max > qq->n_opts)
                return fail(l, EINVAL, item, "\"max\" maior que o número de opções");
            if (qq->obrig && qq->min < 1)
                return fail(l, EINVAL, item, "pergunta obrigatória exige \"min\" ao menos 1");
        }
        c->n_qs = i + 1;
    }
    return 0;
}

/* Converte o valor de uma atribuição conforme o campo. */
static int rule_value(loader *l, const content *c, const char *item, config_field f,
                      const json_value *v, content_rule_set *out) {
    const char *fname = config_field_name(f);
    char b[64];
    size_t len = 0;
    const char *s = json_type_of(v) == JSON_STRING ? json_string(v, &len) : NULL;
    switch (f) {
    case CF_ORDEM_AREAS: {
        if (json_type_of(v) != JSON_ARRAY || json_array_len(v) != AREA_COUNT)
            return fail(l, EINVAL, item, "\"%s\" deve listar as 4 áreas", fname);
        bool seen[AREA_COUNT] = {false};
        for (size_t i = 0; i < AREA_COUNT; i++) {
            const json_value *e = json_array_get(v, i);
            size_t el = 0;
            const char *es = json_type_of(e) == JSON_STRING ? json_string(e, &el) : NULL;
            int a = area_from_name(es, el);
            if (a < 0 || seen[a])
                return fail(l, EINVAL, item, "\"%s\" deve listar as 4 áreas sem repetir", fname);
            seen[a] = true;
            out->ordem[i] = (area_id)a;
        }
        out->valor = 0;
        return 0;
    }
    case CF_VISIVEL_TAREFAS:
    case CF_VISIVEL_PROJETOS:
    case CF_VISIVEL_HAB_CRIAR:
    case CF_VISIVEL_HAB_PERDER:
        if (json_type_of(v) != JSON_BOOL)
            return fail(l, EINVAL, item, "\"%s\" deve ser booleano", fname);
        out->valor = json_bool(v) ? 1 : 0;
        return 0;
    case CF_VIS_TAREFAS:
    case CF_VIS_PROJETOS:
    case CF_VIS_HAB_CRIAR:
    case CF_VIS_HAB_PERDER: {
        area_id a = (area_id)(f - CF_VIS_TAREFAS);
        int vw = view_from_name(s, len);
        if (s == NULL) return fail(l, EINVAL, item, "\"%s\" deve ser texto", fname);
        if (vw < 0 || !config_view_allowed(a, (view_id)vw))
            return fail(l, EINVAL, item, "visualização \"%s\" fora do catálogo de \"%s\"",
                        shown(b, sizeof b, s, len), area_name(a));
        out->valor = vw;
        return 0;
    }
    case CF_PALETA:
        if (s == NULL) return fail(l, EINVAL, item, "\"%s\" deve ser texto", fname);
        if ((out->valor = content_theme_find(c, s, len)) < 0)
            return fail(l, EINVAL, item, "paleta desconhecida \"%s\"", shown(b, sizeof b, s, len));
        return 0;
    case CF_FONTE:
        if (s == NULL) return fail(l, EINVAL, item, "\"%s\" deve ser texto", fname);
        if ((out->valor = content_font_find(c, s, len)) < 0)
            return fail(l, EINVAL, item, "fonte desconhecida \"%s\"", shown(b, sizeof b, s, len));
        return 0;
    case CF_DENSIDADE:
        if (s == NULL) return fail(l, EINVAL, item, "\"%s\" deve ser texto", fname);
        if ((out->valor = densidade_from_name(s, len)) < 0)
            return fail(l, EINVAL, item, "densidade desconhecida \"%s\"",
                        shown(b, sizeof b, s, len));
        return 0;
    default: return fail(l, EINVAL, item, "campo inválido");
    }
}

static int load_rules(loader *l, content *c) {
    static const char *const keys[] = {"v", "regras"};
    static const char *const r_keys[] = {"se", "definir"};
    static const char *const s_keys[] = {"pergunta", "opcao"};
    if (read_doc(l, &c->doc[DOC_RULES], keys, 2) != 0) return -1;
    const json_value *rs = need(l, c->doc[DOC_RULES], NULL, "regras", JSON_ARRAY);
    if (rs == NULL) return -1;
    size_t n = json_array_len(rs);
    if (n > CONTENT_RULES_MAX)
        return fail(l, EINVAL, "regras", "mais de %d regras", CONTENT_RULES_MAX);
    if (n > 0) {
        c->rules = calloc(n, sizeof *c->rules);
        if (c->rules == NULL) return fail(l, ENOMEM, NULL, "sem memória");
    }
    char item[48], b[64], b2[64];
    for (size_t i = 0; i < n; i++) {
        const json_value *r = json_array_get(rs, i);
        content_rule *cr = &c->rules[i];
        snprintf(item, sizeof item, "regra %zu", i);
        if (json_type_of(r) != JSON_OBJECT) return fail(l, EINVAL, item, "deve ser objeto");
        if (check_keys(l, r, item, r_keys, 2) != 0) return -1;

        const json_value *se = need(l, r, item, "se", JSON_ARRAY);
        if (se == NULL) return -1;
        if (json_array_len(se) > CONTENT_RULE_CONDS_MAX)
            return fail(l, EINVAL, item, "mais de %d condições", CONTENT_RULE_CONDS_MAX);
        for (size_t k = 0; k < json_array_len(se); k++) {
            const json_value *cond = json_array_get(se, k);
            if (json_type_of(cond) != JSON_OBJECT)
                return fail(l, EINVAL, item, "condição %zu deve ser objeto", k);
            if (check_keys(l, cond, item, s_keys, 2) != 0) return -1;
            const json_value *pq = need(l, cond, item, "pergunta", JSON_STRING);
            const json_value *po = pq ? need(l, cond, item, "opcao", JSON_STRING) : NULL;
            if (po == NULL) return -1;
            size_t ql, ol;
            const char *qs = json_string(pq, &ql), *os = json_string(po, &ol);
            int q = content_question_find(c, qs, ql);
            if (q < 0)
                return fail(l, EINVAL, item, "pergunta desconhecida \"%s\"",
                            shown(b, sizeof b, qs, ql));
            int o = content_option_find(c, (size_t)q, os, ol);
            if (o < 0)
                return fail(l, EINVAL, item, "opção desconhecida \"%s\" na pergunta \"%s\"",
                            shown(b, sizeof b, os, ol), shown(b2, sizeof b2, qs, ql));
            cr->se[k].q = (uint8_t)q;
            cr->se[k].o = (uint8_t)o;
            cr->n_se = k + 1;
        }

        const json_value *def = need(l, r, item, "definir", JSON_OBJECT);
        if (def == NULL) return -1;
        size_t nd = json_object_len(def);
        if (nd == 0) return fail(l, EINVAL, item, "\"definir\" vazio");
        if (nd > CONTENT_RULE_SETS_MAX)
            return fail(l, EINVAL, item, "mais de %d atribuições", CONTENT_RULE_SETS_MAX);
        for (size_t k = 0; k < nd; k++) {
            size_t klen;
            const char *key = json_object_key_at(def, k, &klen);
            int f = config_field_from_name(key, klen);
            if (f < 0)
                return fail(l, EINVAL, item, "campo desconhecido \"%s\"",
                            shown(b, sizeof b, key, klen));
            cr->definir[k].campo = f;
            if (rule_value(l, c, item, (config_field)f, json_object_value_at(def, k),
                           &cr->definir[k]) != 0)
                return -1;
            cr->n_definir = k + 1;
        }
        c->n_rules = i + 1;
    }
    return 0;
}

/* ------------------------------------------------------------------------------------ */
/* Pré-serialização                                                                      */

static json_value *jstr(const char *s) { return s ? json_new_string(s, strlen(s)) : NULL; }

/* Acrescentam v (que pode ser NULL); em falha liberam v. */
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

/* put só se ok; senão libera v. Devolve o novo estado. */
static bool put_if(json_value *o, bool ok, const char *k, json_value *v) {
    if (!ok) {
        json_free(v);
        return false;
    }
    return put(o, k, v);
}

/* Libera o e devolve NULL se ok for falso (padrão dos construtores abaixo). */
static json_value *done(json_value *o, bool ok) {
    if (!ok) {
        json_free(o);
        return NULL;
    }
    return o;
}

static json_value *item_json(const content *c, const char *id, const char *texto) {
    json_value *o = json_new_object();
    bool ok = put(o, "id", jstr(id)) && put(o, "texto", jstr(content_text(c, texto)));
    return done(o, ok);
}

static json_value *build_temas(const content *c) {
    json_value *a = json_new_array();
    bool ok = a != NULL;
    for (size_t i = 0; ok && i < c->n_themes; i++) {
        const c_theme *t = &c->themes[i];
        json_value *o = json_new_object(), *tk = json_new_object();
        bool k = o != NULL && tk != NULL;
        for (size_t j = 0; k && j < CONTENT_TOKEN_COUNT; j++) k = put(tk, TOKEN_NAMES[j], jstr(t->tok[j]));
        k = k && put(o, "id", jstr(t->id)) && put(o, "texto", jstr(content_text(c, t->texto)));
        k = put_if(o, k, "tokens", tk);
        ok = push(a, done(o, k));
    }
    return done(a, ok);
}

static json_value *build_fontes(const content *c) {
    json_value *a = json_new_array();
    bool ok = a != NULL;
    for (size_t i = 0; ok && i < c->n_fonts; i++) {
        const c_font *f = &c->fonts[i];
        json_value *o = json_new_object(), *tk = json_new_object();
        bool k = o != NULL && tk != NULL && put(tk, "--font-body", jstr(f->body)) &&
                 put(tk, "--font-mono", jstr(f->mono));
        k = k && put(o, "id", jstr(f->id)) && put(o, "texto", jstr(content_text(c, f->texto)));
        k = put_if(o, k, "tokens", tk);
        ok = push(a, done(o, k));
    }
    return done(a, ok);
}

static json_value *build_densidades(const content *c) {
    json_value *a = json_new_array();
    bool ok = a != NULL;
    for (size_t d = 0; ok && d < DENS_COUNT; d++)
        ok = push(a, item_json(c, DENS_NAMES[d], c->dens_texto[d]));
    return done(a, ok);
}

static json_value *build_padrao(const content *c) {
    json_value *o = json_new_object();
    bool ok = put(o, "paleta", jstr(c->themes[c->def_paleta].id)) &&
              put(o, "fonte", jstr(c->fonts[c->def_fonte].id)) &&
              put(o, "densidade", jstr(DENS_NAMES[c->def_dens]));
    return done(o, ok);
}

static json_value *build_visualizacoes(void) {
    json_value *o = json_new_object();
    bool ok = o != NULL;
    for (size_t a = 0; ok && a < AREA_COUNT; a++) {
        json_value *arr = json_new_array();
        bool k = arr != NULL;
        for (size_t v = 0; k && v < VIEW_COUNT; v++)
            if (config_view_allowed((area_id)a, (view_id)v)) k = push(arr, jstr(view_name((view_id)v)));
        ok = put(o, AREA_NAMES[a], done(arr, k));
    }
    return done(o, ok);
}

static json_value *build_textos(const content *c) {
    json_value *o = json_new_object();
    bool ok = o != NULL;
    for (size_t i = 0; ok && i < json_object_len(c->textos); i++) {
        size_t klen, vlen;
        const char *k = json_object_key_at(c->textos, i, &klen);
        const char *v = json_string(json_object_value_at(c->textos, i), &vlen);
        json_value *s = json_new_string(v, vlen);
        ok = s != NULL && json_object_set(o, k, klen, s) == 0;
        if (!ok) json_free(s);
    }
    return done(o, ok);
}

static json_value *build_presets(const content *c) {
    json_value *a = json_new_array();
    bool ok = a != NULL;
    for (size_t i = 0; ok && i < c->n_presets; i++)
        ok = push(a, item_json(c, c->presets[i].id, c->presets[i].texto));
    return done(a, ok);
}

static json_value *build_perguntas(const content *c) {
    json_value *a = json_new_array();
    bool ok = a != NULL;
    for (size_t i = 0; ok && i < c->n_qs; i++) {
        const c_question *q = &c->qs[i];
        json_value *o = json_new_object(), *opts = json_new_array();
        bool k = o != NULL && opts != NULL;
        for (size_t j = 0; k && j < q->n_opts; j++)
            k = push(opts, item_json(c, q->opts[j].id, q->opts[j].texto));
        k = k && put(o, "id", jstr(q->id)) &&
            put(o, "tipo", jstr(q->tipo == QUIZ_UNICA ? "unica" : "multipla")) &&
            put(o, "obrigatoria", json_new_bool(q->obrig));
        if (k && q->tipo == QUIZ_MULTIPLA)
            k = put(o, "min", json_new_number(q->min)) && put(o, "max", json_new_number(q->max));
        k = k && put(o, "texto", jstr(content_text(c, q->texto)));
        k = put_if(o, k, "opcoes", opts);
        ok = push(a, done(o, k));
    }
    return done(a, ok);
}

typedef json_value *(*section_fn)(const content *c);

static json_value *build_visualizacoes_c(const content *c) {
    (void)c;
    return build_visualizacoes();
}

/* Monta {"v":1, <seções>} e serializa em c->json[k]. As seções são geradas pelos mesmos
 * construtores em todas as respostas, então coincidem byte a byte com a agregada. */
static int serialize_kind(content *c, content_json_kind k, const char *const *names,
                          const section_fn *fns, size_t n) {
    json_value *o = json_new_object();
    bool ok = put(o, "v", json_new_number(1));
    for (size_t i = 0; ok && i < n; i++) ok = put(o, names[i], fns[i](c));
    if (!ok) {
        json_free(o);
        return -1;
    }
    c->json[k] = json_serialize(o, &c->json_len[k]);
    json_free(o);
    return c->json[k] != NULL ? 0 : -1;
}

static int prebuild(content *c) {
    static const char *const all_n[] = {"temas", "fontes", "densidades", "padrao",
                                        "visualizacoes", "textos", "presets"};
    static const section_fn all_f[] = {build_temas, build_fontes, build_densidades,
                                       build_padrao, build_visualizacoes_c, build_textos,
                                       build_presets};
    static const char *const strings_n[] = {"textos"};
    static const section_fn strings_f[] = {build_textos};
    static const char *const presets_n[] = {"presets"};
    static const section_fn presets_f[] = {build_presets};
    static const char *const quiz_n[] = {"perguntas"};
    static const section_fn quiz_f[] = {build_perguntas};
    if (serialize_kind(c, CONTENT_JSON_ALL, all_n, all_f, 7) != 0 ||
        serialize_kind(c, CONTENT_JSON_THEMES, all_n, all_f, 5) != 0 ||
        serialize_kind(c, CONTENT_JSON_STRINGS, strings_n, strings_f, 1) != 0 ||
        serialize_kind(c, CONTENT_JSON_PRESETS, presets_n, presets_f, 1) != 0 ||
        serialize_kind(c, CONTENT_JSON_QUIZ, quiz_n, quiz_f, 1) != 0) {
        errno = ENOMEM;
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------------------------ */
/* Ciclo de vida                                                                         */

void content_free(content *c) {
    if (c == NULL) return;
    for (size_t i = 0; i < DOC_COUNT; i++) json_free(c->doc[i]);
    for (size_t i = 0; i < CONTENT_JSON_COUNT; i++) free(c->json[i]);
    free(c->rules);
    free(c);
}

int content_load(const char *dir, content **out, char *err, size_t errcap) {
    if (out != NULL) *out = NULL;
    if (err != NULL && errcap > 0) err[0] = '\0';
    if (dir == NULL || out == NULL) {
        errno = EINVAL;
        return -1;
    }
    content *c = calloc(1, sizeof *c);
    if (c == NULL) {
        if (err != NULL && errcap > 0) snprintf(err, errcap, "%s: sem memória", dir);
        errno = ENOMEM;
        return -1;
    }
    typedef int (*load_fn)(loader *, content *);
    static const load_fn steps[DOC_COUNT] = {load_strings, load_themes, load_presets, load_quiz,
                                             load_rules};
    loader l = {.dir = dir, .err = err, .cap = errcap};
    for (size_t i = 0; i < DOC_COUNT; i++) {
        l.file = DOC_FILES[i];
        if (steps[i](&l, c) != 0) {
            int e = errno;
            content_free(c);
            errno = e;
            return -1;
        }
    }
    if (prebuild(c) != 0) {
        l.file = "content";
        fail(&l, ENOMEM, NULL, "sem memória ao montar as respostas");
        content_free(c);
        errno = ENOMEM;
        return -1;
    }
    *out = c;
    return 0;
}
