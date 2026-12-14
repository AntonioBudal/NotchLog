/*
 * net_util.h — cliente TCP mínimo para os testes ponta a ponta.
 *
 * Posse: net_request/net_read_response devolvem um net_response alocado, liberado por
 * net_response_free. Ponteiros de cabeçalho/corpo são emprestados da resposta.
 * Todas as funções são reentrantes (podem ser usadas por várias threads clientes).
 */
#ifndef NOTCHLOG_TESTS_NET_UTIL_H
#define NOTCHLOG_TESTS_NET_UTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NET_MAX_HEADERS 64

typedef struct {
    char *raw;        /* todos os bytes recebidos (+ NUL extra) */
    size_t raw_len;
    bool eof;         /* o servidor fechou a conexão (EOF) antes do timeout */
    double elapsed_ms;/* do início da leitura até EOF/timeout */
    int status;       /* 0 se a linha de status não pôde ser lida */
    size_t header_count;
    char *hnames[NET_MAX_HEADERS]; /* terminados em NUL (cópia interna) */
    char *hvalues[NET_MAX_HEADERS];
    const char *body; /* dentro de raw; body_len bytes */
    size_t body_len;
    char *head_copy;  /* interno */
} net_response;

/* Conecta em 127.0.0.1:port. Retorna o fd ou −1. */
int net_connect(uint16_t port);

/* Envia todos os bytes (MSG_NOSIGNAL). 0 ou −1. */
int net_send_all(int fd, const void *buf, size_t n);

/* Envia byte a byte com delay_ms entre bytes. 0 ou −1. */
int net_send_slow(int fd, const void *buf, size_t n, int delay_ms);

/* Lê até EOF ou timeout_ms e separa status/cabeçalhos/corpo. Nunca devolve NULL, salvo
 * falta de memória. Não fecha fd. */
net_response *net_read_response(int fd, int timeout_ms);

/* Conecta, envia req[0..len), lê a resposta (timeout 5 s) e fecha. NULL se não conectar. */
net_response *net_request(uint16_t port, const char *req, size_t len);

/* Atalho: net_request com strlen(req). */
net_response *net_request_str(uint16_t port, const char *req);

/* Valor do cabeçalho (sem diferenciar maiúsculas de minúsculas) ou NULL. Emprestado. */
const char *net_header(const net_response *r, const char *name);

/* true se o corpo contém a substring needle. */
bool net_body_contains(const net_response *r, const char *needle);

void net_response_free(net_response *r);

/* Dorme ms milissegundos. */
void net_sleep_ms(int ms);

/* Relógio monotônico em ms. */
double net_now_ms(void);

#endif
