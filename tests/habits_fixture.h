/*
 * habits_fixture.h — ambiente de testes de hábitos: storage (com log em memória) + auth barato +
 * projects + habits numa pasta de dados temporária em tmp/, relógio falso ajustável, atalhos a partir de
 * texto JSON, comparação de respostas antes e depois de habits_test_forget (FR-020),
 * manipulação direta de habitos.json/registros.log e, opcionalmente, o servidor real com duas
 * contas (ana e bia) já logadas.
 *
 * Posse: hf_open preenche um hf_env do chamador; hf_close libera tudo e apaga a pasta. Strings
 * devolvidas por hf_text, hf_snapshot e hf_read são do chamador (free); hf_log_since é emprestada
 * e vale até a próxima escrita no log.
 *
 * Threads: só a thread principal usa estas funções, exceto hf_req, que é reentrante. O relógio
 * é atômico: pode ser lido pelas workers do servidor, mas só deve mudar entre requisições.
 */
#ifndef NOTCHLOG_TESTS_HABITS_FIXTURE_H
#define NOTCHLOG_TESTS_HABITS_FIXTURE_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "auth_fixture.h"
#include "fixtures.h"
#include "habits.h"
#include "net_util.h"
#include "server.h"

#define HF_PW "senha-de-teste-1"

typedef struct {
    af_env env;              /* storage (env.st) e auth (env.a) */
    projects *p;
    habits *h;
    _Atomic int64_t now_ms;  /* relógio falso; começa em 2026-12-20T12:00:00Z */
    FILE *log;               /* log do storage, em memória */
    char *logbuf;
    size_t loglen;
    /* Só depois de hf_serve: */
    fixture fx;
    server *srv;
    uint16_t port;
    char ana[STORAGE_ID_LEN + 1], bia[STORAGE_ID_LEN + 1];
    char ana_cookie[128], bia_cookie[128];
} hf_env;

/* Abre storage + auth + projects + habits. 0 ou −1 (mensagem em stderr). */
int hf_open(hf_env *e);

/* Cria as contas ana e bia, sobe o servidor (porta efêmera, cfg.habits = e->h e cfg.projects =
 * e->p) e faz login das duas. 0 ou −1. */
int hf_serve(hf_env *e);

/* Para o servidor (se houver), fecha tudo e apaga a pasta. */
void hf_close(hf_env *e);

/* Usuário só no storage (sem conta): ID novo e pasta criada. 0 ou −1. */
int hf_new_user(hf_env *e, char uid[STORAGE_ID_LEN + 1]);

/* Relógio: ms Unix ou "AAAA-MM-DD" (meio-dia UTC). */
void hf_set_ms(hf_env *e, int64_t ms);
void hf_set_day(hf_env *e, const char *date);

/* Dia "AAAA-MM-DD" → cal_day; data inválida aborta o processo (erro do próprio teste). */
cal_day hf_day(const char *date);

/* Atalhos de texto: json_parse do texto (aborta se inválido) e json_serialize (free). */
json_value *hf_parse(const char *text);
char *hf_text(const json_value *v);

/* Operações a partir de texto JSON. O ID criado vai para id_out (pode ser NULL); com e_out != NULL,
 * o campo do erro é copiado para lá. A resposta é descartada. */
habits_result hf_create(hf_env *e, const char *uid, const char *body,
                        char id_out[STORAGE_ID_LEN + 1]);
habits_result hf_update(hf_env *e, const char *uid, const char *hid, const char *body,
                        habits_error *e_out);
habits_result hf_add(hf_env *e, const char *uid, const char *hid, const char *body,
                     char id_out[STORAGE_ID_LEN + 1]);
habits_result hf_entry_put(hf_env *e, const char *uid, const char *eid, const char *body);

/* Texto com as respostas de todas as leituras do usuário: lista, registros de cada hábito,
 * Hoje (hoje e ontem), calendário e séries semanal e mensal dos últimos 366 dias. NULL se
 * alguma leitura falhar. */
char *hf_snapshot(hf_env *e, const char *uid);

/* true se hf_snapshot é igual antes e depois de habits_test_forget (FR-020); em diferença,
 * imprime os dois textos (truncados) em stderr. */
bool hf_same_after_forget(hf_env *e, const char *uid);

/* Log do storage: posição atual e texto escrito depois dela. */
size_t hf_log_mark(hf_env *e);
const char *hf_log_since(hf_env *e, size_t mark);

/* Arquivos do usuário (name = "habitos.json" ou "registros.log"). */
void hf_path(const hf_env *e, const char *uid, const char *name, char *out, size_t cap);
char *hf_read(const hf_env *e, const char *uid, const char *name, size_t *len);
int hf_write(const hf_env *e, const char *uid, const char *name, const void *bytes, size_t len);
int hf_append(const hf_env *e, const char *uid, const char *name, const char *text);
/* Trunca o arquivo para len bytes. 0 ou −1. */
int hf_truncate(const hf_env *e, const char *uid, const char *name, size_t len);

/* Requisição HTTP ao servidor (Content-Length automático em POST/PUT ou com corpo). ctype, body e
 * cookie podem ser NULL. Reentrante. */
net_response *hf_req(uint16_t port, const char *method, const char *target, const char *ctype,
                     const char *body, const char *cookie);

/* Corpo da resposta como JSON (NULL se não houver ou se for inválido). Posse do chamador. */
json_value *hf_body(const net_response *r);

#endif
