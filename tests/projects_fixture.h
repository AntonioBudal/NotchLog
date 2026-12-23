/*
 * projects_fixture.h — atalhos de projetos e tarefas sobre hf_env (habits_fixture.h): criar e
 * alterar a partir de texto JSON, semear projetos.json e comparar as respostas antes e depois de
 * projects_test_forget (SC-002).
 *
 * Posse: strings devolvidas são do chamador (free). Só a thread principal usa estas funções.
 */
#ifndef NOTCHLOG_TESTS_PROJECTS_FIXTURE_H
#define NOTCHLOG_TESTS_PROJECTS_FIXTURE_H

#include "habits_fixture.h"
#include "projects.h"

/* Criam ou alteram a partir de texto JSON. O ID criado vai para id_out (pode ser NULL; "" em erro);
 * com campo_out != NULL, o campo do erro é copiado para lá. A resposta é descartada, e em erro
 * precisa ser NULL (senão aborta). */
projects_result pf_project(hf_env *e, const char *uid, const char *body,
                           char id_out[STORAGE_ID_LEN + 1], projects_error *e_out);
projects_result pf_project_put(hf_env *e, const char *uid, const char *pid, const char *body,
                               projects_error *e_out);

projects_result pf_task(hf_env *e, const char *uid, const char *body,
                        char id_out[STORAGE_ID_LEN + 1], projects_error *e_out);
projects_result pf_task_put(hf_env *e, const char *uid, const char *tid, const char *body,
                            projects_error *e_out);

/* Corpo de tarefa. pid e prev NULL viram null; status NULL omite a chave (POST). Aponta para um de 8
 * buffers rotativos: vale até a oitava chamada seguinte. */
const char *pf_task_body(const char *titulo, const char *pid, const char *prev, const char *status,
                         const char *data);

/* Cria uma tarefa aberta "T" com data_evento = data; aborta se falhar. */
void pf_new_task(hf_env *e, const char *uid, const char *pid, const char *prev, const char *data,
                 char id_out[STORAGE_ID_LEN + 1]);

/* Linha de tarefas.log (com '\n') em buf. pid, concl, desc e prev NULL viram null. */
void pf_event(char *buf, size_t cap, const char *evento, const char *momento, const char *tid,
              const char *titulo, const char *pid, const char *status, const char *criada,
              const char *data, const char *concl, const char *desc, const char *prev);

/* Linhas ('\n') de tarefas.log; 0 se não existe. */
size_t pf_log_lines(const hf_env *e, const char *uid);

/* Projeto "P" ativo de 2026-12-01 a 2026-12-31. */
void pf_new_project(hf_env *e, const char *uid, char id_out[STORAGE_ID_LEN + 1]);

/* Respostas em texto (free); em erro, o código do erro. */
char *pf_list_text(hf_env *e, const char *uid);
char *pf_get_text(hf_env *e, const char *uid, const char *pid);
char *pf_tasks_text(hf_env *e, const char *uid, const tasks_filter *f);
/* Grupo "tarefas" de Hoje (array) e histórico de escopo. */
char *pf_today_text(hf_env *e, const char *uid, const char *date);
char *pf_history_text(hf_env *e, const char *uid, const char *pid, const char *date);
/* Uma tarefa de tasks_list, só ela, em texto; NULL se não estiver na lista. */
char *pf_task_text(hf_env *e, const char *uid, const char *tid);

/* Texto com as respostas de todas as leituras do usuário: projetos, detalhe e histórico de cada um,
 * tarefas e Hoje, em mais de uma data. */
char *pf_snapshot(hf_env *e, const char *uid);

/* true se pf_snapshot é igual antes e depois de projects_test_forget; em diferença, imprime os
 * dois textos (truncados) em stderr. */
bool pf_same_after_forget(hf_env *e, const char *uid);

/* true se o arquivo do usuário tem exatamente estes bytes. */
bool pf_file_is(const hf_env *e, const char *uid, const char *name, const char *bytes, size_t len);

/* Grava projetos.json com projetos ativos de IDs 1..n (16 hex) e escopo de escopo_len letras. */
int pf_seed_projects(hf_env *e, const char *uid, size_t n, size_t escopo_len);

#endif
