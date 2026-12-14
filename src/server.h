/*
 * server.h — servidor HTTP/1.1 local do Notchlog.
 *
 * Uma thread aceitadora coloca as conexões numa fila limitada (64 fds) e um pool fixo de
 * 4–8 workers atende cada conexão inteira com I/O bloqueante: lê a cabeça (e o corpo, se
 * houver) com prazo, roteia, responde e fecha (`Connection: close`).
 *
 * Rotas: GET /api/health; outros /api/... → 404; /vendor/<arquivo> → vendor_root;
 * qualquer outro caminho → web_root (`/` → index.html). Estáticos só por GET/HEAD e sempre
 * confinados às raízes (realpath + verificação de prefixo). Erros têm corpo
 * {"error":"<código>","v":1}.
 *
 * Threads: o único estado compartilhado é a fila de conexões, protegida internamente.
 * server_start e server_stop devem ser chamadas pela mesma thread de controle.
 */
#ifndef NOTCHLOG_SERVER_H
#define NOTCHLOG_SERVER_H

#include <stdint.h>
#include <stdio.h>

#include "http.h"

typedef struct {
    const char *bind_addr;   /* IPv4 ou IPv6 literal (inet_pton); padrão "127.0.0.1" */
    uint16_t port;           /* 0–65535; 0 = porta efêmera (ver server_port); padrão 8080 */
    unsigned threads;        /* tamanho do pool, 4–8; padrão 4 */
    const char *web_root;    /* diretório servido em "/"; padrão "web" */
    const char *vendor_root; /* diretório servido em "/vendor/"; padrão "third_party/vue" */
    int read_timeout_ms;     /* timeout de cada recv/send, > 0; padrão 5000 */
    int request_deadline_ms; /* prazo total para receber a requisição, ≥ read_timeout_ms;
                                padrão 10000 */
    http_limits limits;      /* limites do parser; padrão http_limits_default */
    FILE *log;               /* uma linha por requisição; NULL = sem log; padrão stderr.
                                server_start também escreve ali a etapa que falhou. */
} server_config;

typedef struct server server; /* opaco */

/* Preenche *cfg com os padrões acima. */
void server_config_default(server_config *cfg);

/*
 * Valida a config, resolve as raízes com realpath, cria o socket (SO_REUSEADDR, backlog 128)
 * e sobe a aceitadora e as workers. As strings de cfg são copiadas; cfg pode ser descartada
 * depois. O FILE *log NÃO é copiado: precisa continuar válido até server_stop.
 * Retorna 0 e coloca em *out um servidor de posse do chamador (liberar com server_stop), ou
 * −1 com errno descrevendo a causa (EINVAL para config inválida) e nada alocado.
 */
int server_start(const server_config *cfg, server **out);

/* Porta efetivamente vinculada (útil com port = 0). */
uint16_t server_port(const server *s);

/*
 * Bloqueante: para de aceitar, interrompe leituras de conexões ainda sem requisição completa
 * (shutdown de leitura), deixa as respostas em curso terminarem, fecha os fds ainda na fila,
 * faz join de todas as threads e libera s. NULL é ignorado. Não pode ser chamada de dentro de
 * uma worker.
 */
void server_stop(server *s);

#endif
