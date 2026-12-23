/*
 * habits.h — domínio de hábitos: cadastro (habitos.json), registros (registros.log), regras de
 * edição e travamento, calendário, série e resumo do dia. Não conhece HTTP nem sessões: recebe o
 * id do usuário já autenticado e devolve corpos de resposta prontos.
 *
 * Estado: o de cada usuário é lido do disco na primeira operação e fica em memória até
 * habits_close. Toda gravação vai primeiro ao disco; se ela falhar, o estado é descartado e
 * relido na operação seguinte, de modo que a memória nunca diverge do disco. Arquivos danificados
 * nunca são reescritos: a operação falha, com aviso (arquivo, linha e motivo) em storage_log().
 *
 * Posse de memória: `body` é emprestado e nunca retido. `*out` é o corpo completo da resposta, com
 * "v":1, de posse do chamador (json_free), e fica NULL em qualquer erro.
 *
 * Threads e locks: todas as funções podem ser chamadas em paralelo. Cada uma toma e solta
 * storage_user_lock(uid); o chamador NÃO pode segurá-lo. Há um mutex próprio, `habits_reg`, que
 * protege só a lista de estados e é sempre folha, nunca tomado junto do de projects.h. Ordem:
 *   index (auth) → registro de usuários (storage) → user[id] → {habits_reg | projects_reg}.
 * `*out` é independente do estado: pode ser serializado e enviado sem lock.
 */
#ifndef NOTCHLOG_HABITS_H
#define NOTCHLOG_HABITS_H

#include <stdint.h>

#include "calendar_math.h"
#include "json.h"
#include "measures.h"
#include "projects.h"
#include "storage.h"

typedef struct habits habits; /* opaco */

/* Relógio em ms Unix, UTC. Chamado sob o lock do usuário; precisa ser seguro entre threads. */
typedef int64_t (*habits_clock)(void *ctx);

#define HABITS_MAX 1024             /* hábitos por usuário, com arquivados */
#define HABITS_CALENDAR_DAYS_MAX 366 /* contando as pontas */
#define HABITS_SERIES_DAYS_MAX 3660

/* Um resultado por código de contracts/http-habits.md. */
typedef enum {
    HABITS_OK,
    /* 400 */
    HABITS_ERR_INVALID_BODY,
    HABITS_ERR_INVALID_NAME,
    HABITS_ERR_INVALID_DIRECTION,
    HABITS_ERR_INVALID_MEASURE,
    HABITS_ERR_INVALID_PARAMS,
    HABITS_ERR_INVALID_FREQUENCY,
    HABITS_ERR_INVALID_GOAL,
    HABITS_ERR_INVALID_PROJECT,
    HABITS_ERR_INVALID_PRESET,
    HABITS_ERR_INVALID_VALUE,
    HABITS_ERR_INVALID_NOTE,
    HABITS_ERR_INVALID_DATE,
    HABITS_ERR_INVALID_RANGE,
    HABITS_ERR_INVALID_QUERY,
    HABITS_ERR_INVALID_FIELD,
    /* 404 */
    HABITS_ERR_HABIT_NOT_FOUND,
    HABITS_ERR_ENTRY_NOT_FOUND,
    /* 409 */
    HABITS_ERR_HABIT_LOCKED,
    HABITS_ERR_HABIT_ARCHIVED,
    HABITS_ERR_HABIT_CHANGE_NOT_ALLOWED,
    HABITS_ERR_ENTRY_DELETED,
    HABITS_ERR_LIMIT_REACHED,
    /* 500 */
    HABITS_ERR_HABITS_UNREADABLE,
    HABITS_ERR_ENTRIES_UNREADABLE,
    HABITS_ERR_PROJECTS_UNREADABLE, /* projetos.json, ao validar projeto_id */
    HABITS_ERR_INTERNAL
} habits_result;

/* Caminho do campo com problema ("parametros.unidade"); "" = sem detalhe. Só é preenchido em
 * erros de validação do corpo e em HABITS_ERR_HABIT_LOCKED. */
typedef struct {
    char campo[128];
} habits_error;

/* Cria o módulo sobre st e p (que valida projeto_id), obrigatórios: NULL → EINVAL. Não são copiados
 * e devem viver até habits_close. Não toca no disco. clock NULL = CLOCK_REALTIME. 0 e *out (posse do
 * chamador → habits_close), ou −1 com errno. */
int habits_open(storage *st, projects *p, habits_clock clock, void *ctx, habits **out);

/* Libera tudo. NULL é ignorado. Nenhuma outra thread pode estar usando h. */
void habits_close(habits *h);

/* Código do contrato HTTP ("habit_locked"; "ok" para HABITS_OK) e status (200, 400, 404, 409 ou
 * 500). Strings estáticas; valor desconhecido → "internal" e 500. */
const char *habits_result_code(habits_result r);
int habits_result_status(habits_result r);

/* ------------------------------------------------------------------------------------ */
/* Hábitos. hid malformado → HABIT_NOT_FOUND, sem acesso a disco.                        */

/* {"v":1,"habitos":[…]}, com arquivados, em ordem de criação. Não cria arquivos. */
habits_result habits_list(habits *h, const char *uid, json_value **out);

/* Array (não um corpo completo) com os hábitos vinculados a pid, com arquivados, em ordem de criação.
 * Não verifica se o projeto existe: pid desconhecido ou malformado → array vazio. */
habits_result habits_linked(habits *h, const char *uid, const char *pid, json_value **out);

/* {"v":1,"habito":{…}}. */
habits_result habits_get(habits *h, const char *uid, const char *hid, json_value **out);

/* Cria um hábito com a definição em body (`id` e `arquivado` são ignorados). e pode ser NULL.
 * Aqui e em habits_update, `projeto_id` precisa ser de projeto existente do usuário, em qualquer
 * status (INVALID_PROJECT); a verificação e a gravação são uma operação só. Hábitos já gravados com
 * projeto inexistente continuam legíveis. */
habits_result habits_create(habits *h, const char *uid, const json_value *body, json_value **out,
                            habits_error *e);

/* Substitui a definição inteira; `arquivado` é obrigatório. Depois do primeiro registro, mesmo
 * excluído, mudar direção, tipo ou parâmetros travados → HABIT_LOCKED. */
habits_result habits_update(habits *h, const char *uid, const char *hid, const json_value *body,
                            json_value **out, habits_error *e);

/* Arquiva (idempotente). */
habits_result habits_archive(habits *h, const char *uid, const char *hid, json_value **out);

/* ------------------------------------------------------------------------------------ */
/* Registros                                                                             */

/* {"v":1,"registros":[…]}: do mais recente ao mais antigo por data e, em empate, pela ordem
 * inversa de criação. from/to NULL = sem limite; from > to → INVALID_RANGE. */
habits_result habits_entries(habits *h, const char *uid, const char *hid, const cal_day *from,
                             const cal_day *to, json_value **out);

/* body: {"data","valor"[,"nota"]}. Só retorna HABITS_OK depois do fsync. */
habits_result habits_entry_add(habits *h, const char *uid, const char *hid,
                               const json_value *body, json_value **out, habits_error *e);

/* Substitui data, valor e nota, preservando id, hábito e momento do registro. `habito_id` no
 * corpo é opcional; diferente do original → HABIT_CHANGE_NOT_ALLOWED. */
habits_result habits_entry_update(habits *h, const char *uid, const char *eid,
                                  const json_value *body, json_value **out, habits_error *e);

/* Exclui. ENTRY_NOT_FOUND se nunca existiu; ENTRY_DELETED se já foi excluído. */
habits_result habits_entry_delete(habits *h, const char *uid, const char *eid);

/* ------------------------------------------------------------------------------------ */
/* Leituras agregadas (formatos em contracts/http-habits.md)                             */

/* Valor de cada dia com registro em [from, to]. ref é a data de referência de
 * dias_desde_ultima_ocorrencia (só em hábitos a perder). from > to ou mais de
 * HABITS_CALENDAR_DAYS_MAX dias → INVALID_RANGE. */
habits_result habits_calendar(habits *h, const char *uid, const char *hid, cal_day from,
                              cal_day to, cal_day ref, json_value **out);

/* Um ponto por período (CAL_WEEK ou CAL_MONTH) que toca [from, to]; só entram registros dentro do
 * intervalo. q pode ser NULL; q->contar_dias é ignorado (decidido pela direção do hábito).
 * Mais de HABITS_SERIES_DAYS_MAX dias ou from > to → INVALID_RANGE. */
habits_result habits_series(habits *h, const char *uid, const char *hid, cal_period bucket,
                            cal_day from, cal_day to, const measure_query *q, json_value **out);

/* Hábitos não arquivados de um dia, em `esperados`, `livres` e `perder`. */
habits_result habits_today(habits *h, const char *uid, cal_day date, json_value **out);

#ifdef NOTCHLOG_TEST_HOOKS
/* Descarta o estado em memória do usuário: a próxima operação relê o disco. */
void habits_test_forget(habits *h, const char *uid);
#endif

#endif
