/*
 * json.h — leitor e gerador JSON (RFC 8259) estritos e limitados do Notchlog.
 *
 * Leitor: aceita exatamente um valor JSON (com espaços em volta), rejeita UTF-8 inválido,
 * BOM, controles crus em strings, substitutos isolados, chaves duplicadas, números fora da
 * gramática e números que estouram para infinito. Impõe profundidade máxima e tamanho
 * máximo. Todo erro informa código, mensagem em português e posição (byte, linha, coluna).
 *
 * Gerador: saída compacta, terminada em NUL, com ida e volta garantida
 * (json_parse(json_serialize(v)) é equivalente a v).
 *
 * Posse de memória:
 * - A árvore inteira pertence à raiz: json_free(raiz) libera tudo.
 * - Acessores devolvem ponteiros emprestados, válidos enquanto a raiz existir.
 * - json_array_append/json_object_set transferem a posse do item só em caso de sucesso.
 * - json_serialize devolve um buffer que o chamador libera com free().
 *
 * Threads: sem estado global; todas as funções são reentrantes. Uma mesma árvore não pode
 * ser modificada por uma thread enquanto outra a lê.
 */
#ifndef NOTCHLOG_JSON_H
#define NOTCHLOG_JSON_H

#include <stdbool.h>
#include <stddef.h>

typedef enum { JSON_NULL, JSON_BOOL, JSON_NUMBER, JSON_STRING, JSON_ARRAY, JSON_OBJECT } json_type;

typedef struct json_value json_value; /* opaco */

/* Limites do leitor. Campo 0 → padrão. max_depth acima de JSON_MAX_DEPTH_CAP é reduzido a
 * esse teto (a descida é recursiva e a pilha precisa ficar limitada). */
typedef struct {
    size_t max_depth; /* níveis de array/objeto aninhados; o raiz conta como 1 */
    size_t max_size;  /* bytes do documento */
} json_limits;

#define JSON_DEFAULT_MAX_DEPTH 32
#define JSON_DEFAULT_MAX_SIZE (1024u * 1024u)
#define JSON_MAX_DEPTH_CAP 512

typedef enum {
    JSON_OK = 0,
    JSON_ERR_SYNTAX,         /* token inesperado, vírgula sobrando, BOM, literal inválido */
    JSON_ERR_UNEXPECTED_END, /* documento acabou no meio de um valor (ou vazio) */
    JSON_ERR_TRAILING,       /* sobrou conteúdo depois do valor */
    JSON_ERR_BAD_ESCAPE,     /* escape desconhecido ou \u com menos de 4 dígitos hex */
    JSON_ERR_BAD_SURROGATE,  /* substituto UTF-16 isolado ou fora de ordem */
    JSON_ERR_CONTROL_CHAR,   /* byte < 0x20 cru dentro de string */
    JSON_ERR_BAD_UTF8,       /* UTF-8 inválido dentro de string */
    JSON_ERR_NUMBER,         /* número fora da gramática */
    JSON_ERR_NUMBER_RANGE,   /* número que vira infinito */
    JSON_ERR_DUP_KEY,        /* chave repetida no mesmo objeto */
    JSON_ERR_DEPTH,          /* aninhamento acima de max_depth */
    JSON_ERR_SIZE,           /* documento acima de max_size */
    JSON_ERR_NOMEM           /* falha de alocação */
} json_err_code;

typedef struct {
    json_err_code code;
    size_t offset; /* byte (desde 0) do primeiro byte problemático; len se acabou antes */
    size_t line;   /* desde 1 */
    size_t column; /* desde 1, em bytes */
    char message[96];
} json_error;

/*
 * Lê text[0..len) (não precisa terminar em NUL; não é retido). lim NULL → padrões.
 * Sucesso: árvore de posse do chamador (json_free) e err->code = JSON_OK (se err != NULL).
 * Falha: NULL e *err preenchido (se err != NULL). Nada vaza em nenhum caso.
 */
json_value *json_parse(const char *text, size_t len, const json_limits *lim, json_error *err);

/* Libera v e todos os descendentes. NULL é ignorado. Não chame em um nó que pertence a
 * outro (só na raiz ou em nós ainda soltos). */
void json_free(json_value *v);

/* Tipo do valor (v não pode ser NULL). */
json_type json_type_of(const json_value *v);

/* Definidos só para o tipo correspondente (assert em debug; em release, false/0). */
bool json_bool(const json_value *v);
double json_number(const json_value *v);

/* Bytes da string (emprestados, terminados em NUL extra; podem conter '\0' interno).
 * len pode ser NULL. Tipo errado → NULL. */
const char *json_string(const json_value *v, size_t *len);

/* Arrays: tamanho (0 se não for array) e item i (emprestado; fora da faixa → NULL). */
size_t json_array_len(const json_value *v);
json_value *json_array_get(const json_value *v, size_t i);

/* Objetos, em ordem de inserção: tamanho, chave i (emprestada, NUL extra; len pode ser NULL)
 * e valor i (emprestado). Fora da faixa ou tipo errado → NULL / 0. */
size_t json_object_len(const json_value *v);
const char *json_object_key_at(const json_value *v, size_t i, size_t *len);
json_value *json_object_value_at(const json_value *v, size_t i);

/* Busca linear pela chave (terminada em NUL). Emprestado; NULL se ausente. */
json_value *json_object_get(const json_value *v, const char *key);

/* Construtores: posse do chamador; NULL em falta de memória.
 * json_new_number exige valor finito (NaN/Inf → NULL).
 * json_new_string copia s[0..len) e exige UTF-8 válido (inválido → NULL). */
json_value *json_new_null(void);
json_value *json_new_bool(bool b);
json_value *json_new_number(double n);
json_value *json_new_string(const char *s, size_t len);
json_value *json_new_array(void);
json_value *json_new_object(void);

/* Acrescenta item ao fim do array. 0: arr assume a posse de item. −1 (arr não é array, item
 * NULL ou igual a arr, falta de memória): a posse continua com o chamador. */
int json_array_append(json_value *arr, json_value *item);

/* Acrescenta (key, val) ao objeto, copiando a chave. 0: obj assume a posse de val.
 * −1 (chave já existente, chave com UTF-8 inválido, tipo errado, falta de memória): a posse
 * de val continua com o chamador. */
int json_object_set(json_value *obj, const char *key, size_t key_len, json_value *val);

/* Montagem encadeada: acrescentam val ao objeto ou array apontado e SEMPRE consomem val. Se val ou
 * o destino for NULL, ou se a inserção falhar, tudo é liberado e o destino passa a NULL. Assim uma sequência
 * de chamadas só precisa de uma verificação de NULL no fim. key é terminada em NUL. */
void json_object_put(json_value **obj, const char *key, json_value *val);
void json_array_put(json_value **arr, json_value *val);

/* Cópia profunda, independente de v (strings com '\0' interno inclusive). Posse do chamador;
 * NULL se v for NULL ou faltar memória. */
json_value *json_clone(const json_value *v);

/* Serializa em JSON compacto. Retorna buffer terminado em NUL (posse do chamador: free) e o
 * tamanho em *out_len (se não for NULL), ou NULL se houver NaN/Inf, profundidade > 32 ou falta de
 * memória. Inteiros até 2^53 saem sem expoente; os demais números, com a menor precisão (15, 16
 * ou 17 dígitos) que relê exatamente o mesmo valor: 0.1 sai como 0.1. */
char *json_serialize(const json_value *v, size_t *out_len);

/* Nome estático do código (ex.: "JSON_ERR_DEPTH"); código desconhecido → "JSON_ERR_?". */
const char *json_err_name(json_err_code c);

#endif
