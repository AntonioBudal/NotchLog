/*
 * auth_fixture.h — storage + auth numa pasta de dados temporária em tmp/, com Argon2i barato
 * (8 KiB, 1 passada) e relógio falso controlável.
 *
 * Posse: af_open preenche um af_env do chamador; af_close libera tudo e apaga a pasta.
 * Uso só pela thread principal (o relógio falso é lido pelas threads do servidor, mas só é
 * alterado pela principal enquanto nenhuma requisição está em curso).
 */
#ifndef NOTCHLOG_TESTS_AUTH_FIXTURE_H
#define NOTCHLOG_TESTS_AUTH_FIXTURE_H

#include <stdatomic.h>
#include <stdbool.h>

#include <stdint.h>

#include "auth.h"
#include "content.h"
#include "storage.h"

typedef struct {
    char *base;   /* tmp/data-XXXXXX */
    char dir[128];/* base + "/d" (a pasta de dados) */
    storage *st;
    auth *a;
    content *c;   /* só com af_open_with_content; liberado em af_close */
    _Atomic double now_ms; /* relógio falso, usado se fake_clock */
} af_env;

/* Config com KDF barato. fake_clock: usa env->now_ms (começa em 1e6). */
void af_config(auth_config *cfg, af_env *env, bool fake_clock);

/* Abre storage + auth com cfg (NULL = af_config(..., false)). 0 ou −1. */
int af_open(af_env *env, const auth_config *cfg);

/* Fecha auth/storage (se abertos) e reabre o auth com cfg (o storage continua). 0 ou −1. */
int af_reopen_auth(af_env *env, const auth_config *cfg);

/* Como af_open e, além disso, carrega content_dir em env->c. 0 ou −1 (mensagem em stderr). */
int af_open_with_content(af_env *env, const auth_config *cfg, const char *content_dir);

/* Faz POST /api/auth/login em 127.0.0.1:port e copia "notchlog_session=<token>" para
 * cookie_out (precisa de ≥ 128 bytes). true se 200 com cookie. Reentrante. */
bool af_login_cookie(af_env *env, uint16_t port, const char *user, const char *pw,
                     char *cookie_out);

void af_close(af_env *env);

/* Avança o relógio falso. */
void af_advance(af_env *env, double ms);

/* Cria uma conta via auth_create_user(via_cli=true). Devolve o resultado. */
auth_result af_add_user(af_env *env, const char *name, const char *password, auth_user *out);

#endif
