/*
 * server.h — servidor HTTP/1.1 local do Notchlog.
 *
 * Uma thread aceitadora coloca as conexões numa fila limitada (64 fds) e um pool fixo de
 * 4–8 workers atende cada conexão inteira com I/O bloqueante: lê a cabeça (e o corpo, se
 * houver) com prazo, roteia, responde e fecha (`Connection: close`).
 *
 * Rotas /api/ (tabela de rotas em server.c; contratos em specs/002-storage-auth/contracts/
 * http-auth.md e specs/003-content-quiz-config/contracts/http-content-quiz-config.md):
 *   GET /api/health;
 *   com cfg.auth: POST /api/auth/{register,login,logout} e GET /api/auth/me;
 *   com cfg.content (públicas, Cache-Control: no-cache): GET /api/content,
 *     /api/content/themes, /api/content/strings, /api/content/presets;
 *   com cfg.content + cfg.auth + cfg.storage (sessão): GET /api/quiz, POST /api/quiz/preview,
 *     POST /api/quiz/submit, GET e PUT /api/config;
 *   com cfg.auth + cfg.habits (sessão; specs/004-habits-measures/contracts/http-habits.md):
 *     GET/POST /api/habits, GET/PUT /api/habits/:id, POST /api/habits/:id/archive,
 *     GET/POST /api/habits/:id/entries, GET /api/habits/:id/calendar e /series e
 *     PUT/DELETE /api/entries/:id (DELETE → 204 sem corpo);
 *   com cfg.auth + cfg.habits + cfg.projects (sessão; specs/005-projects-tasks/contracts/
 *     http-projects.md): GET/POST /api/projects, GET/PUT /api/projects/:id,
 *     GET /api/projects/:id/history, GET/POST /api/tasks, PUT /api/tasks/:id e GET /api/today.
 * `:id` casa um segmento inteiro do caminho; fora de 16 hex minúsculos → 404 habit_not_found,
 * entry_not_found, project_not_found ou task_not_found, depois da sessão e antes do corpo e da query.
 * Rotas cujo contexto não está configurado não existem (404). Ordem de verificação: rota inexistente → 404; método não
 * permitido → 405 com Allow; POST/PUT/PATCH/DELETE sem Content-Type application/json → 415;
 * rota autenticada sem sessão válida → 401; corpo inválido → 400. O usuário de rotas
 * autenticadas vem SÓ do cookie de sessão, nunca do corpo, da query ou de cabeçalhos.
 * /vendor/<arquivo> → vendor_root; qualquer outro caminho → web_root (`/` → index.html).
 * Estáticos só por GET/HEAD e sempre confinados às raízes (realpath + verificação de
 * prefixo). Erros têm corpo {"error":"<código>","v":1}. Senhas, tokens e corpos nunca vão
 * para o log (uma linha por requisição: data, método, alvo, status, bytes, tempo).
 *
 * Threads: o estado compartilhado do servidor é a fila de conexões, protegida internamente;
 * auth e storage têm os próprios locks (ver auth.h e storage.h). O conteúdo é imutável e lido
 * sem lock. As rotas de quiz/config pegam só storage_user_lock(id da sessão) — folha da ordem
 * de locks — e validam o corpo antes de pegá-lo. As rotas de hábitos, projetos e tarefas não pegam
 * lock algum: habits.c e projects.c tomam storage_user_lock por operação, e a resposta é serializada
 * e enviada sem lock. Hoje e o detalhe do projeto juntam uma operação de cada módulo: cada parte é
 * consistente em si, mas podem refletir instantes diferentes.
 * server_start e server_stop devem ser chamadas pela mesma thread de controle.
 */
#ifndef NOTCHLOG_SERVER_H
#define NOTCHLOG_SERVER_H

#include <stdint.h>
#include <stdio.h>

#include "auth.h"
#include "content.h"
#include "habits.h"
#include "http.h"
#include "projects.h"
#include "storage.h"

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
    auth *auth;              /* contas e sessões; NULL (padrão) = sem rotas /api/auth/... (404).
                                Não é copiado: deve viver até server_stop. */
    storage *storage;        /* dados dos usuários; NULL (padrão) permitido. Usado pelas rotas
                                que gravam em users/<id>/ (rotas de teste da 002 e features de
                                domínio). Não é copiado: deve viver até server_stop. */
    const content *content;  /* conteúdo carregado no boot; NULL (padrão) = sem rotas
                                /api/content*, /api/quiz* e /api/config (404). Não é copiado:
                                deve viver até server_stop. */
    habits *habits;          /* hábitos e registros; NULL (padrão) = sem rotas /api/habits*,
                                /api/entries/:id e /api/today (404). Exige cfg.auth. Não é copiado:
                                deve viver até server_stop. */
    projects *projects;      /* projetos e tarefas; NULL (padrão) = sem rotas /api/projects*,
                                /api/tasks* e /api/today (404). Exige cfg.auth e cfg.habits. Não é
                                copiado: deve viver até server_stop. */
} server_config;

typedef struct server server; /* opaco */

/* Preenche *cfg com os padrões acima. */
void server_config_default(server_config *cfg);

/*
 * Valida a config, resolve as raízes com realpath, cria o socket (SO_REUSEADDR, backlog 128)
 * e sobe a aceitadora e as workers. As strings de cfg são copiadas; cfg pode ser descartada
 * depois. FILE *log, auth, storage, content, habits e projects NÃO são copiados:
 * precisam continuar válidos até server_stop.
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
