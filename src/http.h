/*
 * http.h — parte pura do HTTP/1.x do Notchlog: parser da cabeça da requisição, limites,
 * decodificação e validação de caminho, tabela de MIME, frases de status e formatação da
 * cabeça de resposta.
 *
 * Nenhuma função deste módulo faz I/O, aloca memória ou guarda estado global; todas são
 * reentrantes e podem ser chamadas de qualquer thread.
 *
 * Convenções: ponteiros devolvidos são "emprestados" — apontam para dentro do buffer do
 * chamador ou para strings estáticas — e nunca devem ser liberados.
 */
#ifndef NOTCHLOG_HTTP_H
#define NOTCHLOG_HTTP_H

#include <stdbool.h>
#include <stddef.h>

/* Limites da requisição. Um valor exatamente no limite é aceito; um byte/item acima, não. */
typedef struct {
    size_t max_request_line; /* bytes da linha de requisição, sem o CRLF → 414 (padrão 8192) */
    size_t max_headers;      /* número de cabeçalhos → 431 (padrão 64; teto HTTP_MAX_HEADERS_CAP) */
    size_t max_header_line;  /* bytes de "nome: valor", sem o CRLF → 431 (padrão 8192) */
    size_t max_head;         /* linha + cabeçalhos + linha vazia → 431 (padrão 16384) */
    size_t max_body;         /* Content-Length máximo → 413 (padrão 1048576) */
} http_limits;

#define HTTP_DEFAULT_MAX_REQUEST_LINE 8192u
#define HTTP_DEFAULT_MAX_HEADERS 64u
#define HTTP_DEFAULT_MAX_HEADER_LINE 8192u
#define HTTP_DEFAULT_MAX_HEAD 16384u
#define HTTP_DEFAULT_MAX_BODY (1024u * 1024u)

/* Tamanho do array de cabeçalhos em http_request; max_headers maior é tratado como este. */
#define HTTP_MAX_HEADERS_CAP 64

/* Preenche *out com os padrões acima. */
void http_limits_default(http_limits *out);

/* Um cabeçalho: ponteiros emprestados do buffer da requisição, SEM terminador NUL. */
typedef struct {
    const char *name;
    size_t name_len;
    const char *value; /* sem espaços/tabs nas pontas */
    size_t value_len;
} http_header;

/* Resultado de http_parse_head. Os ponteiros apontam para dentro de `buf`, que precisa
 * continuar vivo (e inalterado) enquanto este struct for usado. */
typedef struct {
    char method[16];        /* A–Z, 1–15 chars, terminado em NUL (cópia) */
    const char *target;     /* alvo bruto, bytes 0x21–0x7E, começa com '/' (sem NUL) */
    size_t target_len;
    int version_minor;      /* 0 para HTTP/1.0, 1 para HTTP/1.1 */
    http_header headers[HTTP_MAX_HEADERS_CAP];
    size_t header_count;
    bool has_content_length;
    size_t content_length;  /* válido só se has_content_length */
    size_t head_len;        /* bytes da cabeça, incluindo a linha vazia; o corpo começa aqui */
} http_request;

typedef enum {
    HTTP_PARSE_OK = 0,
    HTTP_PARSE_INCOMPLETE = 1,
    HTTP_PARSE_ERROR = -1
} http_parse_result;

/*
 * Analisa a cabeça (linha de requisição + cabeçalhos) em buf[0..len).
 * - `lim` NULL → padrões.
 * - Função pura e sem estado: reprocessa o buffer inteiro a cada chamada, então pode ser
 *   chamada de novo com o buffer maior depois de cada recv.
 * Retorna:
 * - HTTP_PARSE_OK: *req preenchido (ponteiros emprestados de buf).
 * - HTTP_PARSE_INCOMPLETE: falta o fim da cabeça (linha vazia). Os limites já foram checados
 *   sobre os dados parciais, então um buffer de max_head + 1 bytes nunca fica cheio aqui.
 * - HTTP_PARSE_ERROR: *status ∈ {400, 413, 414, 431, 501, 505}. A precedência segue a
 *   ordem: linha (414, 400, 505) → cabeçalhos (431, depois 400) → Transfer-Encoding (501)
 *   → Content-Length (400, 413) → Host ausente em HTTP/1.1 (400).
 * `req` e `status` não podem ser NULL. O conteúdo de *req só é válido com OK.
 */
http_parse_result http_parse_head(const char *buf, size_t len, const http_limits *lim,
                                  http_request *req, int *status);

/*
 * Busca um cabeçalho pelo nome (terminado em NUL), sem diferenciar maiúsculas de
 * minúsculas. Devolve o primeiro valor (emprestado, sem NUL) e seu tamanho em *len (se len
 * não for NULL), ou NULL se ausente.
 */
const char *http_header_get(const http_request *req, const char *name, size_t *len);

/*
 * Procura o cookie `name` (terminado em NUL, comparação exata) em TODOS os cabeçalhos Cookie
 * da requisição: cada cabeçalho é separado por ';', os pares são aparados de espaços/tabs e
 * pares sem '=' são ignorados.
 * Copia o valor da última ocorrência para out (terminado em NUL) se couber em cap; se não
 * couber, out recebe "" (com cap > 0). out pode ser NULL com cap 0 para só contar.
 * Retorna o número de ocorrências do nome (0, 1, 2…). Só o caso "1 ocorrência com valor que
 * coube" é utilizável como sessão; o chamador decide o resto.
 */
size_t http_cookie_get(const http_request *req, const char *name, char *out, size_t cap);

/*
 * true se existe cabeçalho Content-Type e o seu tipo de mídia (a parte antes de ';',
 * aparada de espaços/tabs, sem diferenciar maiúsculas) é exatamente application/json.
 * Considera só o primeiro Content-Type.
 */
bool http_is_json_content_type(const http_request *req);

/*
 * Converte o alvo bruto em caminho decodificado: descarta `?…` e `#…`, decodifica `%XX` e
 * grava em out (terminado em NUL).
 * Retorna 0 em sucesso ou 400 quando: o alvo é vazio ou não começa com '/'; há `%` malformado;
 * aparece byte nulo, de controle (< 0x20 ou 0x7F) ou `\` (literal ou %5c); algum segmento é
 * `..` depois de decodificar; ou out_cap não comporta o resultado mais o NUL.
 * Em erro, o conteúdo de out é indefinido.
 */
int http_decode_path(const char *target, size_t target_len, char *out, size_t out_cap);

/*
 * Procura o parâmetro `name` (terminado em NUL, comparação exata depois de decodificar) na query
 * do alvo bruto, isto é, entre o primeiro '?' e o '#' ou o fim. Decodifica %XX e '+' (espaço).
 * Copia o valor da primeira ocorrência para out (terminado em NUL); parâmetro sem '=' vale "".
 * Retorna o número de ocorrências (0, com out = "", se ausente) ou −1 se alguma ocorrência de
 * `name` tiver '%' malformado, byte de controle (< 0x20 ou 0x7F) ou se o primeiro valor não
 * couber em cap. Outros parâmetros, mesmo malformados, são ignorados.
 */
int http_query_get(const char *target, size_t target_len, const char *name, char *out,
                   size_t cap);

/*
 * Content-Type pela extensão do último segmento de `path` (terminado em NUL), sem diferenciar
 * maiúsculas de minúsculas: .html, .css, .js, .svg, .json; demais → application/octet-stream.
 * Devolve string estática.
 */
const char *http_mime_for_path(const char *path);

/* Frase padrão do status ("Not Found") e código JSON de erro ("not_found"). Estáticas.
 * Status desconhecido → "Unknown" e "unknown". */
const char *http_reason(int status);
const char *http_error_code(int status);

/*
 * Escreve em out a linha de status `HTTP/1.1 <status> <frase>` e os cabeçalhos
 * Content-Type (omitido se content_type for NULL), Content-Length, Connection: close,
 * X-Content-Type-Options: nosniff e Cache-Control: no-store, seguidos de `extra` (cabeçalhos
 * prontos, cada um terminado em CRLF, ou NULL) e da linha vazia. Se `extra` trouxer o próprio
 * "Cache-Control:", o no-store padrão é omitido (ex.: no-cache das rotas de conteúdo).
 * Retorna o número de bytes escritos (sem NUL; out é terminado em NUL), ou 0 se não couber
 * em cap.
 */
size_t http_format_head(char *out, size_t cap, int status, const char *content_type,
                        size_t content_length, const char *extra);

#endif
