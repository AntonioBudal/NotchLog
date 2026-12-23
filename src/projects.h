/*
 * projects.h — domínio de projetos e tarefas: cadastro (projetos.json), tarefas como log de
 * eventos (tarefas.log), histórico de escopo e tarefas do dia. Não conhece HTTP, sessões nem
 * hábitos: recebe o id do usuário já autenticado e devolve corpos de resposta prontos.
 *
 * Estado: projetos e tarefas de cada usuário são lidos do disco na primeira operação que precisa
 * deles e ficam em memória até projects_close. Toda gravação vai primeiro ao disco; se ela falhar, o
 * estado é descartado e relido na operação seguinte, de modo que a memória nunca diverge do disco.
 * Arquivos danificados nunca são reescritos: a operação falha, com aviso (arquivo, linha e motivo,
 * nunca o conteúdo) em storage_log().
 *
 * Posse de memória: `body` é emprestado e nunca retido. `*out` é do chamador (json_free),
 * independente do estado, e fica NULL em qualquer erro. Salvo em projects_today, é o corpo completo
 * da resposta, com "v":1.
 *
 * Threads e locks: todas as funções podem ser chamadas em paralelo. Exceto projects_exists_locked,
 * cada uma toma e solta storage_user_lock(uid); o chamador NÃO pode segurá-lo. Há um mutex próprio,
 * `projects_reg`, que protege só a lista de estados e é sempre folha. Ordem:
 *   index (auth) → registro de usuários (storage) → user[id] → projects_reg.
 */
#ifndef NOTCHLOG_PROJECTS_H
#define NOTCHLOG_PROJECTS_H

#include <stdbool.h>
#include <stdint.h>

#include "calendar_math.h"
#include "json.h"
#include "scope.h"
#include "storage.h"

typedef struct projects projects; /* opaco */

/* Relógio em ms Unix, UTC. Pode ser chamado sob o lock do usuário; seguro entre threads. */
typedef int64_t (*projects_clock)(void *ctx);

#define PROJECTS_MAX 1024 /* projetos por usuário, de qualquer status */
#define TASKS_MAX 10000   /* tarefas por usuário, de qualquer status */

/* Um resultado por código de contracts/http-projects.md. */
typedef enum {
    PROJECTS_OK,
    /* 400 */
    PROJECTS_ERR_INVALID_BODY,
    PROJECTS_ERR_INVALID_NAME,
    PROJECTS_ERR_INVALID_SCOPE,
    PROJECTS_ERR_INVALID_TITLE,
    PROJECTS_ERR_INVALID_STATUS,
    PROJECTS_ERR_INVALID_PROJECT,
    PROJECTS_ERR_INVALID_DATE,
    PROJECTS_ERR_INVALID_DEADLINE,
    PROJECTS_ERR_INVALID_RANGE,
    PROJECTS_ERR_INVALID_QUERY,
    /* 404 */
    PROJECTS_ERR_PROJECT_NOT_FOUND,
    PROJECTS_ERR_TASK_NOT_FOUND,
    /* 409 */
    PROJECTS_ERR_LIMIT_REACHED,
    /* 500 */
    PROJECTS_ERR_PROJECTS_UNREADABLE,
    PROJECTS_ERR_TASKS_UNREADABLE,
    PROJECTS_ERR_INTERNAL
} projects_result;

/* Campo com problema ("titulo"); "" = sem detalhe. Só é preenchido em erros de validação do
 * corpo. */
typedef struct {
    char campo[64];
} projects_error;

/* Cria o módulo sobre st, que não é copiado e deve viver até projects_close. Não toca no disco.
 * clock NULL = CLOCK_REALTIME. 0 e *out (posse do chamador → projects_close), ou −1 com errno. */
int projects_open(storage *st, projects_clock clock, void *ctx, projects **out);

/* Libera tudo. NULL é ignorado. Nenhuma outra thread pode estar usando p. */
void projects_close(projects *p);

/* Código do contrato HTTP ("task_not_found"; "ok" para PROJECTS_OK) e status (200, 400, 404, 409
 * ou 500). Strings estáticas; valor desconhecido → "internal" e 500. */
const char *projects_result_code(projects_result r);
int projects_result_status(projects_result r);

/* ------------------------------------------------------------------------------------ */
/* Projetos. pid malformado → PROJECT_NOT_FOUND, sem acesso a disco. e pode ser NULL.     */

/* {"v":1,"projetos":[…]}, de todos os status, em ordem de criação. Não cria arquivos. */
projects_result projects_list(projects *p, const char *uid, json_value **out);

/* {"v":1,"projeto":{…},"tarefas":{"concluidas","total"}}, com as contagens atuais. Os hábitos
 * vinculados são acrescentados por server.c. */
projects_result projects_get(projects *p, const char *uid, const char *pid, json_value **out);

/* Cria um projeto `ativo` (`id`, `status` e `concluido_em` no corpo são ignorados). */
projects_result projects_create(projects *p, const char *uid, const json_value *body,
                                json_value **out, projects_error *e);

/* Substitui nome, escopo, início, prazo e status, todos obrigatórios. `concluido_em` é gerado ao
 * entrar em `concluido`, preservado enquanto o status não muda e anulado ao sair. Não altera
 * tarefas. */
projects_result projects_update(projects *p, const char *uid, const char *pid,
                                const json_value *body, json_value **out, projects_error *e);

/* Histórico de escopo até `date`, inclusive, e posição entre início e prazo, em dias com sinal. */
projects_result projects_history(projects *p, const char *uid, const char *pid, cal_day date,
                                 json_value **out);

/* ------------------------------------------------------------------------------------ */
/* Tarefas. tid malformado → TASK_NOT_FOUND, sem acesso a disco.                          */

typedef struct {
    const char *projeto_id;    /* NULL = sem filtro */
    bool avulsas;              /* só tarefas sem projeto; exclusivo com projeto_id */
    const task_status *status; /* NULL = todos */
} tasks_filter;

/* {"v":1,"tarefas":[…]} em ordem de criação. f NULL = todas. f->projeto_id de projeto inexistente →
 * PROJECT_NOT_FOUND; junto de avulsas → INVALID_QUERY. */
projects_result tasks_list(projects *p, const char *uid, const tasks_filter *f, json_value **out);

/* Cria uma tarefa `aberta`: `titulo` e `data_evento` obrigatórios, `projeto_id` e `data_prevista`
 * opcionais. Só retorna PROJECTS_OK depois do fsync. */
projects_result tasks_create(projects *p, const char *uid, const json_value *body,
                             json_value **out, projects_error *e);

/* Substitui titulo, projeto_id, data_prevista e status; os quatro e data_evento são obrigatórios.
 * Sem mudança nos quatro: devolve a tarefa atual e nada grava. Senão grava um único evento. Numa
 * transição (status ou projeto muda), data_evento anterior à da última → INVALID_DATE. */
projects_result tasks_update(projects *p, const char *uid, const char *tid,
                             const json_value *body, json_value **out, projects_error *e);

/* Só a lista do grupo "tarefas" de Hoje (array, não um corpo completo): tarefas abertas, avulsas ou
 * de projeto ativo, com data_prevista ≤ date, por data prevista e criação, com dias_atraso. */
projects_result projects_today(projects *p, const char *uid, cal_day date, json_value **out);

/* ------------------------------------------------------------------------------------ */

/* Diz em *existe se pid é um projeto do usuário, de qualquer status. Exige storage_user_lock(uid)
 * JÁ SEGURO pelo chamador, que assim valida e grava numa operação só. Só lê projetos.json.
 * PROJECTS_OK, PROJECTS_ERR_PROJECTS_UNREADABLE ou PROJECTS_ERR_INTERNAL. */
projects_result projects_exists_locked(projects *p, const char *uid, const char *pid,
                                       bool *existe);

#ifdef NOTCHLOG_TEST_HOOKS
/* Descarta o estado em memória do usuário: a próxima operação relê o disco. */
void projects_test_forget(projects *p, const char *uid);
#endif

#endif
