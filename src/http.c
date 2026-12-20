/*
 * http.c — implementação da parte pura do HTTP/1.x. Contratos em http.h.
 */
#include "http.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

void http_limits_default(http_limits *out) {
    out->max_request_line = HTTP_DEFAULT_MAX_REQUEST_LINE;
    out->max_headers = HTTP_DEFAULT_MAX_HEADERS;
    out->max_header_line = HTTP_DEFAULT_MAX_HEADER_LINE;
    out->max_head = HTTP_DEFAULT_MAX_HEAD;
    out->max_body = HTTP_DEFAULT_MAX_BODY;
}

/* ------------------------------------------------------------------------------------ */
/* Status                                                                                */

static const struct {
    int status;
    const char *reason;
    const char *code;
} status_table[] = {
    {200, "OK", "ok"},
    {201, "Created", "created"},
    {204, "No Content", "no_content"},
    {400, "Bad Request", "bad_request"},
    {401, "Unauthorized", "unauthenticated"},
    {403, "Forbidden", "forbidden"},
    {404, "Not Found", "not_found"},
    {405, "Method Not Allowed", "method_not_allowed"},
    {408, "Request Timeout", "request_timeout"},
    {409, "Conflict", "conflict"},
    {413, "Content Too Large", "payload_too_large"},
    {414, "URI Too Long", "uri_too_long"},
    {415, "Unsupported Media Type", "unsupported_media_type"},
    {422, "Unprocessable Content", "unprocessable"},
    {429, "Too Many Requests", "too_many_attempts"},
    {431, "Request Header Fields Too Large", "header_fields_too_large"},
    {500, "Internal Server Error", "internal_error"},
    {501, "Not Implemented", "not_implemented"},
    {505, "HTTP Version Not Supported", "version_not_supported"},
};

const char *http_reason(int status) {
    for (size_t i = 0; i < sizeof status_table / sizeof status_table[0]; i++)
        if (status_table[i].status == status) return status_table[i].reason;
    return "Unknown";
}

const char *http_error_code(int status) {
    for (size_t i = 0; i < sizeof status_table / sizeof status_table[0]; i++)
        if (status_table[i].status == status) return status_table[i].code;
    return "unknown";
}

size_t http_format_head(char *out, size_t cap, int status, const char *content_type,
                        size_t content_length, const char *extra) {
    if (out == NULL || cap == 0) return 0;
    int n;
    /* Um Cache-Control em extra substitui o padrão no-store (rotas de conteúdo: no-cache). */
    const char *cc = (extra != NULL && strstr(extra, "Cache-Control:") != NULL)
                         ? ""
                         : "Cache-Control: no-store\r\n";
    if (content_type != NULL) {
        n = snprintf(out, cap,
                     "HTTP/1.1 %d %s\r\n"
                     "Content-Type: %s\r\n"
                     "Content-Length: %zu\r\n"
                     "Connection: close\r\n"
                     "X-Content-Type-Options: nosniff\r\n"
                     "%s"
                     "%s\r\n",
                     status, http_reason(status), content_type, content_length, cc,
                     extra ? extra : "");
    } else {
        n = snprintf(out, cap,
                     "HTTP/1.1 %d %s\r\n"
                     "Content-Length: %zu\r\n"
                     "Connection: close\r\n"
                     "X-Content-Type-Options: nosniff\r\n"
                     "%s"
                     "%s\r\n",
                     status, http_reason(status), content_length, cc, extra ? extra : "");
    }
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return 0;
    }
    return (size_t)n;
}

/* ------------------------------------------------------------------------------------ */
/* Parser da cabeça                                                                      */

static size_t find_nl(const char *buf, size_t from, size_t len) {
    const char *p = from < len ? memchr(buf + from, '\n', len - from) : NULL;
    return p ? (size_t)(p - buf) : len;
}

/* Tamanho da linha [from, nl) sem o '\r' final, se houver. */
static size_t line_len_no_cr(const char *buf, size_t from, size_t nl) {
    size_t l = nl - from;
    if (l > 0 && buf[nl - 1] == '\r') l--;
    return l;
}

static bool is_tchar(unsigned char c) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return true;
    return c != '\0' && strchr("!#$%&'*+-.^_`|~", c) != NULL;
}

static unsigned char lower(unsigned char c) {
    return (c >= 'A' && c <= 'Z') ? (unsigned char)(c - 'A' + 'a') : c;
}

static bool name_eq(const char *a, size_t alen, const char *b) {
    size_t blen = strlen(b);
    if (alen != blen) return false;
    for (size_t i = 0; i < alen; i++)
        if (lower((unsigned char)a[i]) != lower((unsigned char)b[i])) return false;
    return true;
}

/* Valida a linha de requisição buf[0..l). Retorna 0 ou o status de erro. */
static int parse_request_line(const char *buf, size_t l, http_request *req) {
    size_t i = 0;
    while (i < l && buf[i] != ' ') {
        if (buf[i] < 'A' || buf[i] > 'Z') return 400;
        i++;
    }
    if (i == 0 || i >= sizeof req->method || i == l) return 400;
    memcpy(req->method, buf, i);
    req->method[i] = '\0';
    i++; /* SP */

    size_t t0 = i;
    while (i < l && buf[i] != ' ') i++;
    if (i == t0 || i == l) return 400;
    req->target = buf + t0;
    req->target_len = i - t0;
    i++; /* SP */

    const char *v = buf + i;
    size_t vlen = l - i;
    if (vlen != 8 || memcmp(v, "HTTP/", 5) != 0 || v[5] < '0' || v[5] > '9' || v[6] != '.' ||
        v[7] < '0' || v[7] > '9')
        return 400;

    /* Alvo: bytes 0x21–0x7E e forma de origem ('*' e forma absoluta → 400). */
    for (size_t k = 0; k < req->target_len; k++) {
        unsigned char c = (unsigned char)req->target[k];
        if (c < 0x21 || c > 0x7e) return 400;
    }
    if (req->target[0] != '/') return 400;

    if (v[5] != '1' || (v[7] != '0' && v[7] != '1')) return 505;
    req->version_minor = v[7] - '0';
    return 0;
}

/* Valida a sintaxe de uma linha de cabeçalho e a guarda em *h. Retorna 0 ou 400. */
static int parse_header_line(const char *line, size_t l, http_header *h) {
    if (l == 0 || line[0] == ' ' || line[0] == '\t') return 400; /* continuação de linha */
    const char *colon = memchr(line, ':', l);
    if (colon == NULL || colon == line) return 400;
    size_t nlen = (size_t)(colon - line);
    for (size_t i = 0; i < nlen; i++)
        if (!is_tchar((unsigned char)line[i])) return 400; /* inclui espaço antes de ':' */

    size_t vs = nlen + 1, ve = l;
    while (vs < ve && (line[vs] == ' ' || line[vs] == '\t')) vs++;
    while (ve > vs && (line[ve - 1] == ' ' || line[ve - 1] == '\t')) ve--;
    for (size_t i = vs; i < ve; i++) {
        unsigned char c = (unsigned char)line[i];
        if (c != '\t' && (c < 0x20 || c == 0x7f)) return 400; /* controle, '\r' isolado */
    }
    h->name = line;
    h->name_len = nlen;
    h->value = line + vs;
    h->value_len = ve - vs;
    return 0;
}

/* Converte um valor de Content-Length. Retorna 0 ou -1 (vazio, não dígito, overflow). */
static int parse_content_length(const char *v, size_t len, size_t *out) {
    if (len == 0) return -1;
    size_t n = 0;
    for (size_t i = 0; i < len; i++) {
        if (v[i] < '0' || v[i] > '9') return -1;
        size_t d = (size_t)(v[i] - '0');
        if (n > (SIZE_MAX - d) / 10) return -1;
        n = n * 10 + d;
    }
    *out = n;
    return 0;
}

http_parse_result http_parse_head(const char *buf, size_t len, const http_limits *lim,
                                  http_request *req, int *status) {
    http_limits deflim;
    if (lim == NULL) {
        http_limits_default(&deflim);
        lim = &deflim;
    }
    size_t max_headers = lim->max_headers < HTTP_MAX_HEADERS_CAP ? lim->max_headers
                                                                 : HTTP_MAX_HEADERS_CAP;
    memset(req, 0, sizeof *req);

    /* 1. Linha de requisição. */
    size_t nl = find_nl(buf, 0, len);
    if (nl == len) {
        if (line_len_no_cr(buf, 0, len) > lim->max_request_line) goto e414;
        if (len > lim->max_head) goto e431;
        return HTTP_PARSE_INCOMPLETE;
    }
    size_t rl = line_len_no_cr(buf, 0, nl);
    if (rl > lim->max_request_line) goto e414;
    int st = parse_request_line(buf, rl, req);
    if (st != 0) {
        *status = st;
        return HTTP_PARSE_ERROR;
    }

    /* 2a. Cabeçalhos: limites (431), também sobre dados parciais. */
    size_t pos = nl + 1, count = 0, head_len = 0;
    for (;;) {
        size_t e = find_nl(buf, pos, len);
        if (e == len) {
            size_t l = len - pos;
            if (l > 0 && buf[len - 1] == '\r') l--;
            if (l > lim->max_header_line) goto e431;
            if (l > 0 && count >= max_headers) goto e431;
            if (len > lim->max_head) goto e431;
            return HTTP_PARSE_INCOMPLETE;
        }
        size_t l = line_len_no_cr(buf, pos, e);
        if (l == 0) {
            head_len = e + 1;
            if (head_len > lim->max_head) goto e431;
            break;
        }
        if (l > lim->max_header_line) goto e431;
        if (++count > max_headers) goto e431;
        pos = e + 1;
    }

    /* 2b. Cabeçalhos: sintaxe (400). */
    pos = nl + 1;
    for (size_t k = 0; k < count; k++) {
        size_t e = find_nl(buf, pos, len);
        size_t l = line_len_no_cr(buf, pos, e);
        if (parse_header_line(buf + pos, l, &req->headers[k]) != 0) goto e400;
        pos = e + 1;
    }
    req->header_count = count;
    req->head_len = head_len;

    /* 3. Transfer-Encoding. */
    if (http_header_get(req, "Transfer-Encoding", NULL) != NULL) {
        *status = 501;
        return HTTP_PARSE_ERROR;
    }

    /* 4. Content-Length. */
    for (size_t k = 0; k < count; k++) {
        const http_header *h = &req->headers[k];
        if (!name_eq(h->name, h->name_len, "Content-Length")) continue;
        size_t v;
        if (parse_content_length(h->value, h->value_len, &v) != 0) goto e400;
        if (req->has_content_length && req->content_length != v) goto e400;
        req->has_content_length = true;
        req->content_length = v;
    }
    if (req->has_content_length && req->content_length > lim->max_body) {
        *status = 413;
        return HTTP_PARSE_ERROR;
    }

    /* 5. Host em HTTP/1.1 (exatamente um). */
    if (req->version_minor == 1) {
        size_t hosts = 0;
        for (size_t k = 0; k < count; k++)
            if (name_eq(req->headers[k].name, req->headers[k].name_len, "Host")) hosts++;
        if (hosts != 1) goto e400;
    }
    return HTTP_PARSE_OK;

e400:
    *status = 400;
    return HTTP_PARSE_ERROR;
e414:
    *status = 414;
    return HTTP_PARSE_ERROR;
e431:
    *status = 431;
    return HTTP_PARSE_ERROR;
}

const char *http_header_get(const http_request *req, const char *name, size_t *len) {
    for (size_t k = 0; k < req->header_count; k++) {
        const http_header *h = &req->headers[k];
        if (name_eq(h->name, h->name_len, name)) {
            if (len) *len = h->value_len;
            return h->value;
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------------------------ */
/* Cookies e Content-Type                                                                */

static bool is_ows(char c) { return c == ' ' || c == '\t'; }

size_t http_cookie_get(const http_request *req, const char *name, char *out, size_t cap) {
    size_t nlen = strlen(name), count = 0;
    if (out != NULL && cap > 0) out[0] = '\0';
    for (size_t k = 0; k < req->header_count; k++) {
        const http_header *h = &req->headers[k];
        if (!name_eq(h->name, h->name_len, "Cookie")) continue;
        size_t i = 0;
        while (i < h->value_len) {
            size_t end = i;
            while (end < h->value_len && h->value[end] != ';') end++;
            size_t a = i, b = end;
            while (a < b && is_ows(h->value[a])) a++;
            while (b > a && is_ows(h->value[b - 1])) b--;
            const char *eq = memchr(h->value + a, '=', b - a);
            if (eq != NULL && (size_t)(eq - (h->value + a)) == nlen &&
                memcmp(h->value + a, name, nlen) == 0) {
                count++;
                const char *v = eq + 1;
                size_t vlen = (size_t)((h->value + b) - v);
                if (out != NULL && cap > 0) {
                    if (vlen < cap) {
                        memcpy(out, v, vlen);
                        out[vlen] = '\0';
                    } else {
                        out[0] = '\0';
                    }
                }
            }
            i = end + 1;
        }
    }
    return count;
}

bool http_is_json_content_type(const http_request *req) {
    size_t len;
    const char *v = http_header_get(req, "Content-Type", &len);
    if (v == NULL) return false;
    size_t end = 0;
    while (end < len && v[end] != ';') end++;
    size_t a = 0, b = end;
    while (a < b && is_ows(v[a])) a++;
    while (b > a && is_ows(v[b - 1])) b--;
    return name_eq(v + a, b - a, "application/json");
}

/* ------------------------------------------------------------------------------------ */
/* Caminho                                                                               */

static int hexval(unsigned char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int http_decode_path(const char *target, size_t target_len, char *out, size_t out_cap) {
    if (target == NULL || out == NULL || out_cap == 0) return 400;
    if (target_len == 0 || target[0] != '/') return 400;

    size_t end = 0;
    while (end < target_len && target[end] != '?' && target[end] != '#') end++;

    size_t o = 0;
    for (size_t i = 0; i < end; i++) {
        unsigned char c = (unsigned char)target[i];
        if (c == '%') {
            if (i + 2 >= end) return 400; /* precisa de dois dígitos antes de ?/# */
            int hi = hexval((unsigned char)target[i + 1]);
            int lo = hexval((unsigned char)target[i + 2]);
            if (hi < 0 || lo < 0) return 400;
            c = (unsigned char)(hi * 16 + lo);
            i += 2;
        }
        if (c < 0x20 || c == 0x7f || c == '\\') return 400;
        if (o + 1 >= out_cap) return 400;
        out[o++] = (char)c;
    }
    out[o] = '\0';

    /* Nenhum segmento pode ser "..". */
    size_t s = 0;
    while (s < o) {
        size_t e = s;
        while (e < o && out[e] != '/') e++;
        if (e - s == 2 && out[s] == '.' && out[s + 1] == '.') return 400;
        s = e + 1;
    }
    return 0;
}

/* ------------------------------------------------------------------------------------ */
/* Query                                                                                 */

/* Próximo byte decodificado de s[*i..end), avançando *i. −1 se malformado ou de controle. */
static int query_byte(const char *s, size_t *i, size_t end) {
    int c = (unsigned char)s[(*i)++];
    if (c == '+') return ' ';
    if (c == '%') {
        if (end - *i < 2) return -1;
        int hi = hexval((unsigned char)s[*i]), lo = hexval((unsigned char)s[*i + 1]);
        if (hi < 0 || lo < 0) return -1;
        c = hi * 16 + lo;
        *i += 2;
    }
    return c < 0x20 || c == 0x7f ? -1 : c;
}

int http_query_get(const char *target, size_t target_len, const char *name, char *out,
                   size_t cap) {
    if (target == NULL || name == NULL || out == NULL || cap == 0) return -1;
    out[0] = '\0';
    const char *hash = memchr(target, '#', target_len);
    size_t len = hash != NULL ? (size_t)(hash - target) : target_len;
    const char *q = memchr(target, '?', len);
    if (q == NULL) return 0;

    int count = 0;
    size_t pos = (size_t)(q - target) + 1;
    while (pos < len) {
        size_t end = pos;
        while (end < len && target[end] != '&') end++;
        size_t eq = pos;
        while (eq < end && target[eq] != '=') eq++;

        size_t i = pos, k = 0;
        bool same = true;
        while (same && i < eq) {
            int c = query_byte(target, &i, eq);
            same = c >= 0 && name[k] != '\0' && c == (unsigned char)name[k];
            if (same) k++;
        }
        if (same && name[k] == '\0') {
            count++;
            size_t o = 0;
            for (i = eq < end ? eq + 1 : end; i < end;) {
                int c = query_byte(target, &i, end);
                if (c < 0) return -1;
                if (count > 1) continue; /* só a primeira é copiada */
                if (o + 1 >= cap) return -1;
                out[o++] = (char)c;
            }
            if (count == 1) out[o] = '\0';
        }
        pos = end + 1;
    }
    return count;
}

/* ------------------------------------------------------------------------------------ */
/* MIME                                                                                  */

static const struct {
    const char *ext;
    const char *type;
} mime_table[] = {
    {"html", "text/html; charset=utf-8"},
    {"css", "text/css; charset=utf-8"},
    {"js", "text/javascript; charset=utf-8"},
    {"svg", "image/svg+xml"},
    {"json", "application/json"},
};

const char *http_mime_for_path(const char *path) {
    const char *def = "application/octet-stream";
    if (path == NULL) return def;
    const char *slash = strrchr(path, '/');
    const char *base = slash ? slash + 1 : path;
    const char *dot = strrchr(base, '.');
    if (dot == NULL || dot[1] == '\0') return def;
    const char *ext = dot + 1;
    for (size_t i = 0; i < sizeof mime_table / sizeof mime_table[0]; i++)
        if (name_eq(ext, strlen(ext), mime_table[i].ext)) return mime_table[i].type;
    return def;
}
