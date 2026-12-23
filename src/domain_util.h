/*
 * domain_util.h — auxiliares pequenos comuns aos domínios (habits, projects): montagem e leitura
 * de JSON, IDs, datas, texto com quebras de linha e relógio real. Não conhece disco nem HTTP.
 *
 * Posse de memória: funções que devolvem `json_value *` criam um valor novo, do chamador
 * (json_free), ou NULL se faltar memória, salvo du_opt, que devolve um ponteiro emprestado do
 * objeto. Entradas são emprestadas, exceto `val` de du_wrap, que é sempre consumido.
 *
 * Threads: sem estado; todas as funções são reentrantes.
 */
#ifndef NOTCHLOG_DOMAIN_UTIL_H
#define NOTCHLOG_DOMAIN_UTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "calendar_math.h"
#include "json.h"
#include "storage.h"

/* String JSON a partir de texto UTF-8 terminado em NUL. */
json_value *du_str(const char *s);

/* Valor da chave, com null tratado como ausente (NULL). Emprestado de o. */
const json_value *du_opt(const json_value *o, const char *key);

/* true se v é uma string igual a s. v NULL ou de outro tipo → false. */
bool du_is_text(const json_value *v, const char *s);

/* Copia para out um ID de 16 hex minúsculos (com NUL); false, com out intacto, se v não for um. */
bool du_get_id(const json_value *v, char out[STORAGE_ID_LEN + 1]);

/* ID válido (16 hex) como número: chave de dispersão sem colisões entre IDs. */
uint64_t du_id_key(const char *id);

/* Data como string "YYYY-MM-DD". */
json_value *du_date_json(cal_day d);

/* {"v":1,"<key>":val}; val é consumido. NULL se val for NULL ou faltar memória. */
json_value *du_wrap(const char *key, json_value *val);

/* Copia o texto de `in`, aparado de espaço, \t, \n e \r nas pontas, se tiver min..max pontos de
 * código e nenhum caractere de controle além de \t, \n e \r. NULL se inválido ou sem memória
 * (*nomem distingue os dois). */
json_value *du_multiline(const json_value *in, size_t min, size_t max, bool *nomem);

/* CLOCK_REALTIME em ms Unix. ctx é ignorado (assinatura dos relógios dos domínios). */
int64_t du_real_clock(void *ctx);

#endif
