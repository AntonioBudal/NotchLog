/*
 * json.c — leitor (descida recursiva limitada) e gerador JSON. Contratos em json.h.
 */
#include "json.h"

#include <assert.h>
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *key;
    size_t key_len;
    json_value *val;
    size_t src_off; /* posição da chave no texto (só para o leitor) */
} json_member;

struct json_value {
    json_type type;
    union {
        bool b;
        double n;
        struct {
            char *s;
            size_t len;
        } str;
        struct {
            json_value **items;
            size_t len, cap;
        } arr;
        struct {
            json_member *items;
            size_t len, cap;
        } obj;
    } u;
};

/* ------------------------------------------------------------------------------------ */
/* UTF-8                                                                                 */

/* Tamanho da sequência UTF-8 válida em s[0..n), ou 0 se inválida/truncada. Estrita: sem
 * overlong, sem substitutos codificados, nada acima de U+10FFFF. */
static size_t utf8_seq(const unsigned char *s, size_t n) {
    unsigned char c = s[0];
    if (c < 0x80) return 1;
    size_t need;
    unsigned char lo = 0x80, hi = 0xbf;
    if (c >= 0xc2 && c <= 0xdf) {
        need = 1;
    } else if (c >= 0xe0 && c <= 0xef) {
        need = 2;
        if (c == 0xe0) lo = 0xa0;
        if (c == 0xed) hi = 0x9f;
    } else if (c >= 0xf0 && c <= 0xf4) {
        need = 3;
        if (c == 0xf0) lo = 0x90;
        if (c == 0xf4) hi = 0x8f;
    } else {
        return 0;
    }
    if (n < need + 1) return 0;
    if (s[1] < lo || s[1] > hi) return 0;
    for (size_t i = 2; i <= need; i++)
        if (s[i] < 0x80 || s[i] > 0xbf) return 0;
    return need + 1;
}

static bool utf8_valid(const char *s, size_t n) {
    const unsigned char *p = (const unsigned char *)s;
    size_t i = 0;
    while (i < n) {
        size_t k = utf8_seq(p + i, n - i);
        if (k == 0) return false;
        i += k;
    }
    return true;
}

/* ------------------------------------------------------------------------------------ */
/* Valores                                                                               */

static json_value *new_value(json_type t) {
    json_value *v = calloc(1, sizeof *v);
    if (v) v->type = t;
    return v;
}

json_value *json_new_null(void) { return new_value(JSON_NULL); }

json_value *json_new_bool(bool b) {
    json_value *v = new_value(JSON_BOOL);
    if (v) v->u.b = b;
    return v;
}

json_value *json_new_number(double n) {
    if (!isfinite(n)) return NULL;
    json_value *v = new_value(JSON_NUMBER);
    if (v) v->u.n = n;
    return v;
}

/* Cria string assumindo a posse de buf (len bytes + NUL). */
static json_value *string_take(char *buf, size_t len) {
    json_value *v = new_value(JSON_STRING);
    if (v == NULL) return NULL;
    v->u.str.s = buf;
    v->u.str.len = len;
    return v;
}

json_value *json_new_string(const char *s, size_t len) {
    if ((s == NULL && len > 0) || !utf8_valid(s, len)) return NULL;
    if (len == SIZE_MAX) return NULL;
    char *buf = malloc(len + 1);
    if (buf == NULL) return NULL;
    if (len) memcpy(buf, s, len);
    buf[len] = '\0';
    json_value *v = string_take(buf, len);
    if (v == NULL) free(buf);
    return v;
}

json_value *json_new_array(void) { return new_value(JSON_ARRAY); }
json_value *json_new_object(void) { return new_value(JSON_OBJECT); }

void json_free(json_value *v) {
    if (v == NULL) return;
    switch (v->type) {
    case JSON_STRING:
        free(v->u.str.s);
        break;
    case JSON_ARRAY:
        for (size_t i = 0; i < v->u.arr.len; i++) json_free(v->u.arr.items[i]);
        free(v->u.arr.items);
        break;
    case JSON_OBJECT:
        for (size_t i = 0; i < v->u.obj.len; i++) {
            free(v->u.obj.items[i].key);
            json_free(v->u.obj.items[i].val);
        }
        free(v->u.obj.items);
        break;
    default:
        break;
    }
    free(v);
}

json_type json_type_of(const json_value *v) { return v->type; }

bool json_bool(const json_value *v) {
    assert(v && v->type == JSON_BOOL);
    return v && v->type == JSON_BOOL ? v->u.b : false;
}

double json_number(const json_value *v) {
    assert(v && v->type == JSON_NUMBER);
    return v && v->type == JSON_NUMBER ? v->u.n : 0.0;
}

const char *json_string(const json_value *v, size_t *len) {
    if (v == NULL || v->type != JSON_STRING) return NULL;
    if (len) *len = v->u.str.len;
    return v->u.str.s;
}

size_t json_array_len(const json_value *v) {
    return v && v->type == JSON_ARRAY ? v->u.arr.len : 0;
}

json_value *json_array_get(const json_value *v, size_t i) {
    if (v == NULL || v->type != JSON_ARRAY || i >= v->u.arr.len) return NULL;
    return v->u.arr.items[i];
}

size_t json_object_len(const json_value *v) {
    return v && v->type == JSON_OBJECT ? v->u.obj.len : 0;
}

const char *json_object_key_at(const json_value *v, size_t i, size_t *len) {
    if (v == NULL || v->type != JSON_OBJECT || i >= v->u.obj.len) return NULL;
    if (len) *len = v->u.obj.items[i].key_len;
    return v->u.obj.items[i].key;
}

json_value *json_object_value_at(const json_value *v, size_t i) {
    if (v == NULL || v->type != JSON_OBJECT || i >= v->u.obj.len) return NULL;
    return v->u.obj.items[i].val;
}

json_value *json_object_get(const json_value *v, const char *key) {
    if (v == NULL || v->type != JSON_OBJECT || key == NULL) return NULL;
    size_t kl = strlen(key);
    for (size_t i = 0; i < v->u.obj.len; i++) {
        const json_member *m = &v->u.obj.items[i];
        if (m->key_len == kl && memcmp(m->key, key, kl) == 0) return m->val;
    }
    return NULL;
}

static int arr_push(json_value *arr, json_value *item) {
    if (arr->u.arr.len == arr->u.arr.cap) {
        size_t nc = arr->u.arr.cap ? arr->u.arr.cap * 2 : 4;
        if (nc > SIZE_MAX / sizeof(json_value *)) return -1;
        json_value **ni = realloc(arr->u.arr.items, nc * sizeof *ni);
        if (ni == NULL) return -1;
        arr->u.arr.items = ni;
        arr->u.arr.cap = nc;
    }
    arr->u.arr.items[arr->u.arr.len++] = item;
    return 0;
}

/* Acrescenta membro assumindo a posse de key (key_len + NUL) e val, sem checar duplicata. */
static int obj_push(json_value *obj, char *key, size_t key_len, json_value *val, size_t off) {
    if (obj->u.obj.len == obj->u.obj.cap) {
        size_t nc = obj->u.obj.cap ? obj->u.obj.cap * 2 : 4;
        if (nc > SIZE_MAX / sizeof(json_member)) return -1;
        json_member *ni = realloc(obj->u.obj.items, nc * sizeof *ni);
        if (ni == NULL) return -1;
        obj->u.obj.items = ni;
        obj->u.obj.cap = nc;
    }
    json_member *m = &obj->u.obj.items[obj->u.obj.len++];
    m->key = key;
    m->key_len = key_len;
    m->val = val;
    m->src_off = off;
    return 0;
}

int json_array_append(json_value *arr, json_value *item) {
    if (arr == NULL || item == NULL || arr == item || arr->type != JSON_ARRAY) return -1;
    return arr_push(arr, item);
}

int json_object_set(json_value *obj, const char *key, size_t key_len, json_value *val) {
    if (obj == NULL || val == NULL || obj == val || obj->type != JSON_OBJECT) return -1;
    if ((key == NULL && key_len > 0) || !utf8_valid(key, key_len) || key_len == SIZE_MAX)
        return -1;
    for (size_t i = 0; i < obj->u.obj.len; i++) {
        const json_member *m = &obj->u.obj.items[i];
        if (m->key_len == key_len && memcmp(m->key, key, key_len) == 0) return -1;
    }
    char *k = malloc(key_len + 1);
    if (k == NULL) return -1;
    if (key_len) memcpy(k, key, key_len);
    k[key_len] = '\0';
    if (obj_push(obj, k, key_len, val, 0) != 0) {
        free(k);
        return -1;
    }
    return 0;
}

void json_object_put(json_value **obj, const char *key, json_value *val) {
    if (*obj != NULL && val != NULL && json_object_set(*obj, key, strlen(key), val) == 0) return;
    json_free(val);
    json_free(*obj);
    *obj = NULL;
}

void json_array_put(json_value **arr, json_value *val) {
    if (*arr != NULL && val != NULL && json_array_append(*arr, val) == 0) return;
    json_free(val);
    json_free(*arr);
    *arr = NULL;
}

json_value *json_clone(const json_value *v) {
    if (v == NULL) return NULL;
    json_value *c;
    switch (v->type) {
    case JSON_STRING: {
        char *s = malloc(v->u.str.len + 1);
        if (s == NULL) return NULL;
        memcpy(s, v->u.str.s, v->u.str.len + 1); /* inclui o NUL extra */
        c = string_take(s, v->u.str.len);
        if (c == NULL) free(s);
        return c;
    }
    case JSON_ARRAY:
        c = new_value(JSON_ARRAY);
        for (size_t i = 0; c != NULL && i < v->u.arr.len; i++)
            json_array_put(&c, json_clone(v->u.arr.items[i]));
        return c;
    case JSON_OBJECT:
        c = new_value(JSON_OBJECT);
        for (size_t i = 0; c != NULL && i < v->u.obj.len; i++) {
            const json_member *m = &v->u.obj.items[i];
            /* As chaves da origem já são únicas e válidas: copia sem checar de novo. */
            char *k = malloc(m->key_len + 1);
            json_value *val = json_clone(m->val);
            if (k != NULL) memcpy(k, m->key, m->key_len + 1);
            if (k == NULL || val == NULL || obj_push(c, k, m->key_len, val, 0) != 0) {
                free(k);
                json_free(val);
                json_free(c);
                return NULL;
            }
        }
        return c;
    default: /* nulo, booleano e número não têm memória própria */
        c = new_value(v->type);
        if (c != NULL) c->u = v->u;
        return c;
    }
}

/* ------------------------------------------------------------------------------------ */
/* Leitor                                                                                */

typedef struct {
    const char *t;
    size_t len, pos;
    size_t max_depth;
    json_error *err;
    bool failed;
} parser;

static void fail(parser *p, json_err_code code, size_t off, const char *msg) {
    if (p->failed) return;
    p->failed = true;
    if (p->err == NULL) return;
    json_error *e = p->err;
    e->code = code;
    e->offset = off;
    size_t line = 1, col = 1;
    for (size_t i = 0; i < off && i < p->len; i++) {
        if (p->t[i] == '\n') {
            line++;
            col = 1;
        } else {
            col++;
        }
    }
    e->line = line;
    e->column = col;
    snprintf(e->message, sizeof e->message, "%s", msg);
}

static void skip_ws(parser *p) {
    while (p->pos < p->len) {
        char c = p->t[p->pos];
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r') break;
        p->pos++;
    }
}

static json_value *parse_value(parser *p, size_t depth);

/* Buffer de bytes que cresce por dobra. */
typedef struct {
    char *b;
    size_t len, cap;
} sbuf;

static bool sb_put(sbuf *sb, const void *d, size_t n) {
    if (sb->cap - sb->len < n + 1) {
        size_t nc = sb->cap ? sb->cap : 16;
        while (nc - sb->len < n + 1) {
            if (nc > SIZE_MAX / 2) return false;
            nc *= 2;
        }
        char *nb = realloc(sb->b, nc);
        if (nb == NULL) return false;
        sb->b = nb;
        sb->cap = nc;
    }
    memcpy(sb->b + sb->len, d, n);
    sb->len += n;
    sb->b[sb->len] = '\0';
    return true;
}

static int hex4(const char *s) {
    int v = 0;
    for (int i = 0; i < 4; i++) {
        char c = s[i];
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return -1;
        v = v * 16 + d;
    }
    return v;
}

static size_t utf8_encode(unsigned cp, char *out) {
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xc0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3f));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xe0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3f));
        out[2] = (char)(0x80 | (cp & 0x3f));
        return 3;
    }
    out[0] = (char)(0xf0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3f));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3f));
    out[3] = (char)(0x80 | (cp & 0x3f));
    return 4;
}

/* Lê uma string a partir da aspa em p->pos. Sucesso: buffer (posse do chamador) e *out_len.
 * Falha: NULL e erro registrado. */
static char *parse_string_raw(parser *p, size_t *out_len) {
    sbuf sb = {0};
    if (!sb_put(&sb, "", 0)) goto nomem;
    p->pos++; /* aspa inicial */
    for (;;) {
        if (p->pos >= p->len) {
            fail(p, JSON_ERR_UNEXPECTED_END, p->len, "string não fechada");
            goto bad;
        }
        /* Copia de uma vez o trecho ASCII comum. */
        size_t start = p->pos;
        while (p->pos < p->len) {
            unsigned char c = (unsigned char)p->t[p->pos];
            if (c == '"' || c == '\\' || c < 0x20 || c >= 0x80) break;
            p->pos++;
        }
        if (p->pos > start && !sb_put(&sb, p->t + start, p->pos - start)) goto nomem;
        if (p->pos >= p->len) continue;

        unsigned char c = (unsigned char)p->t[p->pos];
        if (c == '"') {
            p->pos++;
            *out_len = sb.len;
            return sb.b;
        }
        if (c < 0x20) {
            fail(p, JSON_ERR_CONTROL_CHAR, p->pos, "caractere de controle cru dentro de string");
            goto bad;
        }
        if (c >= 0x80) {
            size_t k = utf8_seq((const unsigned char *)p->t + p->pos, p->len - p->pos);
            if (k == 0) {
                fail(p, JSON_ERR_BAD_UTF8, p->pos, "UTF-8 inválido dentro de string");
                goto bad;
            }
            if (!sb_put(&sb, p->t + p->pos, k)) goto nomem;
            p->pos += k;
            continue;
        }
        /* Escape. */
        size_t esc = p->pos;
        if (p->pos + 1 >= p->len) {
            fail(p, JSON_ERR_UNEXPECTED_END, p->len, "escape incompleto no fim do documento");
            goto bad;
        }
        char e = p->t[p->pos + 1];
        char out;
        switch (e) {
        case '"': out = '"'; break;
        case '\\': out = '\\'; break;
        case '/': out = '/'; break;
        case 'b': out = '\b'; break;
        case 'f': out = '\f'; break;
        case 'n': out = '\n'; break;
        case 'r': out = '\r'; break;
        case 't': out = '\t'; break;
        case 'u': out = 0; break;
        default:
            fail(p, JSON_ERR_BAD_ESCAPE, esc, "escape inválido");
            goto bad;
        }
        if (e != 'u') {
            if (!sb_put(&sb, &out, 1)) goto nomem;
            p->pos += 2;
            continue;
        }
        if (p->len - p->pos < 6 || hex4(p->t + p->pos + 2) < 0) {
            fail(p, JSON_ERR_BAD_ESCAPE, esc, "\\u precisa de 4 dígitos hexadecimais");
            goto bad;
        }
        unsigned cp = (unsigned)hex4(p->t + p->pos + 2);
        p->pos += 6;
        if (cp >= 0xdc00 && cp <= 0xdfff) {
            fail(p, JSON_ERR_BAD_SURROGATE, esc, "substituto baixo sem substituto alto");
            goto bad;
        }
        if (cp >= 0xd800 && cp <= 0xdbff) {
            int lo = -1;
            if (p->len - p->pos >= 6 && p->t[p->pos] == '\\' && p->t[p->pos + 1] == 'u')
                lo = hex4(p->t + p->pos + 2);
            if (lo < 0xdc00 || lo > 0xdfff) {
                fail(p, JSON_ERR_BAD_SURROGATE, esc, "substituto alto sem substituto baixo");
                goto bad;
            }
            cp = 0x10000 + ((cp - 0xd800) << 10) + ((unsigned)lo - 0xdc00);
            p->pos += 6;
        }
        char u8[4];
        size_t n = utf8_encode(cp, u8);
        if (!sb_put(&sb, u8, n)) goto nomem;
    }
nomem:
    fail(p, JSON_ERR_NOMEM, p->pos, "sem memória");
bad:
    free(sb.b);
    return NULL;
}

static json_value *parse_number(parser *p) {
    size_t start = p->pos, i = p->pos;
    const char *t = p->t;
    if (i < p->len && t[i] == '-') i++;
    if (i >= p->len || t[i] < '0' || t[i] > '9') {
        fail(p, JSON_ERR_NUMBER, i, "número sem dígitos");
        return NULL;
    }
    if (t[i] == '0') {
        i++;
        if (i < p->len && t[i] >= '0' && t[i] <= '9') {
            fail(p, JSON_ERR_NUMBER, i, "zero à esquerda em número");
            return NULL;
        }
    } else {
        while (i < p->len && t[i] >= '0' && t[i] <= '9') i++;
    }
    if (i < p->len && t[i] == '.') {
        i++;
        if (i >= p->len || t[i] < '0' || t[i] > '9') {
            fail(p, JSON_ERR_NUMBER, i, "número sem dígitos depois do ponto");
            return NULL;
        }
        while (i < p->len && t[i] >= '0' && t[i] <= '9') i++;
    }
    if (i < p->len && (t[i] == 'e' || t[i] == 'E')) {
        i++;
        if (i < p->len && (t[i] == '+' || t[i] == '-')) i++;
        if (i >= p->len || t[i] < '0' || t[i] > '9') {
            fail(p, JSON_ERR_NUMBER, i, "expoente sem dígitos");
            return NULL;
        }
        while (i < p->len && t[i] >= '0' && t[i] <= '9') i++;
    }
    size_t n = i - start;
    char small[64];
    char *buf = n < sizeof small ? small : malloc(n + 1);
    if (buf == NULL) {
        fail(p, JSON_ERR_NOMEM, start, "sem memória");
        return NULL;
    }
    memcpy(buf, t + start, n);
    buf[n] = '\0';
    errno = 0;
    double d = strtod(buf, NULL);
    int er = errno;
    if (buf != small) free(buf);
    if (er == ERANGE && isinf(d)) {
        fail(p, JSON_ERR_NUMBER_RANGE, start, "número grande demais");
        return NULL;
    }
    json_value *v = new_value(JSON_NUMBER);
    if (v == NULL) {
        fail(p, JSON_ERR_NOMEM, start, "sem memória");
        return NULL;
    }
    v->u.n = d;
    p->pos = i;
    return v;
}

static json_value *parse_literal(parser *p, const char *word, json_type type, bool b) {
    size_t wl = strlen(word);
    size_t avail = p->len - p->pos;
    size_t k = 0;
    while (k < wl && k < avail && p->t[p->pos + k] == word[k]) k++;
    if (k < wl) {
        if (k == avail)
            fail(p, JSON_ERR_UNEXPECTED_END, p->len, "literal incompleto no fim do documento");
        else
            fail(p, JSON_ERR_SYNTAX, p->pos, "literal inválido");
        return NULL;
    }
    json_value *v = new_value(type);
    if (v == NULL) {
        fail(p, JSON_ERR_NOMEM, p->pos, "sem memória");
        return NULL;
    }
    if (type == JSON_BOOL) v->u.b = b;
    p->pos += wl;
    return v;
}

static int cmp_members(const void *a, const void *b) {
    const json_member *x = *(json_member *const *)a, *y = *(json_member *const *)b;
    if (x->key_len != y->key_len) return x->key_len < y->key_len ? -1 : 1;
    int c = memcmp(x->key, y->key, x->key_len);
    if (c != 0) return c;
    return x->src_off < y->src_off ? -1 : (x->src_off > y->src_off ? 1 : 0);
}

/* Detecta chave duplicada; registra o erro na segunda ocorrência mais cedo. Retorna 0/-1. */
static int check_dups(parser *p, json_value *obj) {
    size_t n = obj->u.obj.len;
    if (n < 2) return 0;
    json_member **idx = malloc(n * sizeof *idx);
    if (idx == NULL) {
        fail(p, JSON_ERR_NOMEM, p->pos, "sem memória");
        return -1;
    }
    for (size_t i = 0; i < n; i++) idx[i] = &obj->u.obj.items[i];
    qsort(idx, n, sizeof *idx, cmp_members);
    size_t best = SIZE_MAX;
    for (size_t i = 1; i < n; i++) {
        if (idx[i]->key_len == idx[i - 1]->key_len &&
            memcmp(idx[i]->key, idx[i - 1]->key, idx[i]->key_len) == 0 &&
            idx[i]->src_off < best)
            best = idx[i]->src_off;
    }
    free(idx);
    if (best != SIZE_MAX) {
        fail(p, JSON_ERR_DUP_KEY, best, "chave duplicada no objeto");
        return -1;
    }
    return 0;
}

static json_value *parse_array(parser *p, size_t depth) {
    json_value *arr = new_value(JSON_ARRAY);
    if (arr == NULL) {
        fail(p, JSON_ERR_NOMEM, p->pos, "sem memória");
        return NULL;
    }
    p->pos++; /* [ */
    skip_ws(p);
    if (p->pos < p->len && p->t[p->pos] == ']') {
        p->pos++;
        return arr;
    }
    for (;;) {
        skip_ws(p);
        if (p->pos < p->len && p->t[p->pos] == ']') {
            fail(p, JSON_ERR_SYNTAX, p->pos, "vírgula sobrando antes de ']'");
            goto bad;
        }
        json_value *item = parse_value(p, depth);
        if (item == NULL) goto bad;
        if (arr_push(arr, item) != 0) {
            json_free(item);
            fail(p, JSON_ERR_NOMEM, p->pos, "sem memória");
            goto bad;
        }
        skip_ws(p);
        if (p->pos >= p->len) {
            fail(p, JSON_ERR_UNEXPECTED_END, p->len, "array não fechado");
            goto bad;
        }
        char c = p->t[p->pos];
        if (c == ',') {
            p->pos++;
            continue;
        }
        if (c == ']') {
            p->pos++;
            return arr;
        }
        fail(p, JSON_ERR_SYNTAX, p->pos, "esperava ',' ou ']' no array");
        goto bad;
    }
bad:
    json_free(arr);
    return NULL;
}

static json_value *parse_object(parser *p, size_t depth) {
    json_value *obj = new_value(JSON_OBJECT);
    if (obj == NULL) {
        fail(p, JSON_ERR_NOMEM, p->pos, "sem memória");
        return NULL;
    }
    p->pos++; /* { */
    skip_ws(p);
    if (p->pos < p->len && p->t[p->pos] == '}') {
        p->pos++;
        return obj;
    }
    for (;;) {
        skip_ws(p);
        if (p->pos >= p->len) {
            fail(p, JSON_ERR_UNEXPECTED_END, p->len, "objeto não fechado");
            goto bad;
        }
        char c = p->t[p->pos];
        if (c == '}') {
            fail(p, JSON_ERR_SYNTAX, p->pos, "vírgula sobrando antes de '}'");
            goto bad;
        }
        if (c != '"') {
            fail(p, JSON_ERR_SYNTAX, p->pos, "esperava chave entre aspas duplas");
            goto bad;
        }
        size_t koff = p->pos, klen;
        char *key = parse_string_raw(p, &klen);
        if (key == NULL) goto bad;
        skip_ws(p);
        if (p->pos >= p->len || p->t[p->pos] != ':') {
            free(key);
            if (p->pos >= p->len)
                fail(p, JSON_ERR_UNEXPECTED_END, p->len, "objeto não fechado");
            else
                fail(p, JSON_ERR_SYNTAX, p->pos, "esperava ':' depois da chave");
            goto bad;
        }
        p->pos++;
        json_value *val = parse_value(p, depth);
        if (val == NULL) {
            free(key);
            goto bad;
        }
        if (obj_push(obj, key, klen, val, koff) != 0) {
            free(key);
            json_free(val);
            fail(p, JSON_ERR_NOMEM, p->pos, "sem memória");
            goto bad;
        }
        skip_ws(p);
        if (p->pos >= p->len) {
            fail(p, JSON_ERR_UNEXPECTED_END, p->len, "objeto não fechado");
            goto bad;
        }
        c = p->t[p->pos];
        if (c == ',') {
            p->pos++;
            continue;
        }
        if (c == '}') {
            p->pos++;
            if (check_dups(p, obj) != 0) goto bad;
            return obj;
        }
        fail(p, JSON_ERR_SYNTAX, p->pos, "esperava ',' ou '}' no objeto");
        goto bad;
    }
bad:
    json_free(obj);
    return NULL;
}

/* depth = número de arrays/objetos que já envolvem este valor. */
static json_value *parse_value(parser *p, size_t depth) {
    skip_ws(p);
    if (p->pos >= p->len) {
        fail(p, JSON_ERR_UNEXPECTED_END, p->len, "esperava um valor");
        return NULL;
    }
    char c = p->t[p->pos];
    switch (c) {
    case '{':
    case '[':
        if (depth + 1 > p->max_depth) {
            fail(p, JSON_ERR_DEPTH, p->pos, "aninhamento profundo demais");
            return NULL;
        }
        return c == '{' ? parse_object(p, depth + 1) : parse_array(p, depth + 1);
    case '"': {
        size_t off = p->pos, n;
        char *s = parse_string_raw(p, &n);
        if (s == NULL) return NULL;
        json_value *v = string_take(s, n);
        if (v == NULL) {
            free(s);
            fail(p, JSON_ERR_NOMEM, off, "sem memória");
        }
        return v;
    }
    case 't':
        return parse_literal(p, "true", JSON_BOOL, true);
    case 'f':
        return parse_literal(p, "false", JSON_BOOL, false);
    case 'n':
        return parse_literal(p, "null", JSON_NULL, false);
    default:
        if (c == '-' || (c >= '0' && c <= '9')) return parse_number(p);
        fail(p, JSON_ERR_SYNTAX, p->pos, "caractere inesperado");
        return NULL;
    }
}

json_value *json_parse(const char *text, size_t len, const json_limits *lim, json_error *err) {
    size_t max_depth = lim && lim->max_depth ? lim->max_depth : JSON_DEFAULT_MAX_DEPTH;
    size_t max_size = lim && lim->max_size ? lim->max_size : JSON_DEFAULT_MAX_SIZE;
    if (max_depth > JSON_MAX_DEPTH_CAP) max_depth = JSON_MAX_DEPTH_CAP;
    parser p = {.t = text, .len = len, .pos = 0, .max_depth = max_depth, .err = err};
    if (err) {
        memset(err, 0, sizeof *err);
        err->line = err->column = 1;
    }
    if (text == NULL && len > 0) {
        fail(&p, JSON_ERR_SYNTAX, 0, "texto nulo");
        return NULL;
    }
    if (len > max_size) {
        fail(&p, JSON_ERR_SIZE, max_size, "documento maior que o limite");
        return NULL;
    }
    if (len >= 3 && memcmp(text, "\xef\xbb\xbf", 3) == 0) {
        fail(&p, JSON_ERR_SYNTAX, 0, "BOM UTF-8 não é permitido");
        return NULL;
    }
    json_value *v = parse_value(&p, 0);
    if (v == NULL) return NULL;
    skip_ws(&p);
    if (p.pos < p.len) {
        fail(&p, JSON_ERR_TRAILING, p.pos, "conteúdo sobrando depois do valor");
        json_free(v);
        return NULL;
    }
    return v;
}

/* ------------------------------------------------------------------------------------ */
/* Gerador                                                                               */

static bool put_string(sbuf *sb, const char *s, size_t n) {
    if (!sb_put(sb, "\"", 1)) return false;
    size_t start = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c >= 0x20 && c != '"' && c != '\\') continue;
        if (i > start && !sb_put(sb, s + start, i - start)) return false;
        char esc[8];
        size_t el = 2;
        esc[0] = '\\';
        switch (c) {
        case '"': esc[1] = '"'; break;
        case '\\': esc[1] = '\\'; break;
        case '\b': esc[1] = 'b'; break;
        case '\f': esc[1] = 'f'; break;
        case '\n': esc[1] = 'n'; break;
        case '\r': esc[1] = 'r'; break;
        case '\t': esc[1] = 't'; break;
        default:
            snprintf(esc, sizeof esc, "\\u%04x", c);
            el = 6;
        }
        if (!sb_put(sb, esc, el)) return false;
        start = i + 1;
    }
    if (n > start && !sb_put(sb, s + start, n - start)) return false;
    return sb_put(sb, "\"", 1);
}

static bool put_number(sbuf *sb, double d) {
    if (!isfinite(d)) return false;
    char tmp[40];
    double a = d < 0 ? -d : d;
    if (a <= 9007199254740992.0 && d == (double)(long long)d) {
        snprintf(tmp, sizeof tmp, "%.0f", d);
    } else {
        /* A menor precisão que relê o mesmo número; 17 dígitos sempre bastam. */
        for (int prec = 15; prec <= 17; prec++) {
            snprintf(tmp, sizeof tmp, "%.*g", prec, d);
            if (prec == 17 || strtod(tmp, NULL) == d) break;
        }
    }
    return sb_put(sb, tmp, strlen(tmp));
}

static bool put_value(sbuf *sb, const json_value *v, size_t depth) {
    switch (v->type) {
    case JSON_NULL:
        return sb_put(sb, "null", 4);
    case JSON_BOOL:
        return v->u.b ? sb_put(sb, "true", 4) : sb_put(sb, "false", 5);
    case JSON_NUMBER:
        return put_number(sb, v->u.n);
    case JSON_STRING:
        return put_string(sb, v->u.str.s, v->u.str.len);
    case JSON_ARRAY:
        if (depth + 1 > JSON_DEFAULT_MAX_DEPTH || !sb_put(sb, "[", 1)) return false;
        for (size_t i = 0; i < v->u.arr.len; i++) {
            if (i && !sb_put(sb, ",", 1)) return false;
            if (!put_value(sb, v->u.arr.items[i], depth + 1)) return false;
        }
        return sb_put(sb, "]", 1);
    case JSON_OBJECT:
        if (depth + 1 > JSON_DEFAULT_MAX_DEPTH || !sb_put(sb, "{", 1)) return false;
        for (size_t i = 0; i < v->u.obj.len; i++) {
            const json_member *m = &v->u.obj.items[i];
            if (i && !sb_put(sb, ",", 1)) return false;
            if (!put_string(sb, m->key, m->key_len) || !sb_put(sb, ":", 1)) return false;
            if (!put_value(sb, m->val, depth + 1)) return false;
        }
        return sb_put(sb, "}", 1);
    }
    return false;
}

char *json_serialize(const json_value *v, size_t *out_len) {
    if (v == NULL) return NULL;
    sbuf sb = {0};
    if (!put_value(&sb, v, 0)) {
        free(sb.b);
        return NULL;
    }
    if (out_len) *out_len = sb.len;
    return sb.b;
}

const char *json_err_name(json_err_code c) {
    static const char *const names[] = {
        "JSON_OK",           "JSON_ERR_SYNTAX",       "JSON_ERR_UNEXPECTED_END",
        "JSON_ERR_TRAILING", "JSON_ERR_BAD_ESCAPE",   "JSON_ERR_BAD_SURROGATE",
        "JSON_ERR_CONTROL_CHAR", "JSON_ERR_BAD_UTF8", "JSON_ERR_NUMBER",
        "JSON_ERR_NUMBER_RANGE", "JSON_ERR_DUP_KEY",  "JSON_ERR_DEPTH",
        "JSON_ERR_SIZE",     "JSON_ERR_NOMEM",
    };
    if ((unsigned)c < sizeof names / sizeof names[0]) return names[c];
    return "JSON_ERR_?";
}
