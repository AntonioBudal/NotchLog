/*
 * auth_fixture.c — ambiente storage + auth temporário. Contratos em auth_fixture.h.
 */
#include "auth_fixture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fixtures.h"

static double fake_clock(void *ctx) {
    af_env *env = ctx;
    return atomic_load(&env->now_ms);
}

void af_config(auth_config *cfg, af_env *env, bool fake) {
    auth_config_default(cfg);
    cfg->kdf_blocks = 8;
    cfg->kdf_passes = 1;
    if (fake) {
        atomic_store(&env->now_ms, 1e6);
        cfg->clock = fake_clock;
        cfg->clock_ctx = env;
    }
}

int af_open(af_env *env, const auth_config *cfg) {
    memset(env, 0, sizeof *env);
    env->base = fx_data_dir_new();
    if (env->base == NULL) return -1;
    snprintf(env->dir, sizeof env->dir, "%s/d", env->base);
    char err[256];
    if (storage_open(env->dir, NULL, &env->st, NULL, err, sizeof err) != 0) {
        fprintf(stderr, "af_open: %s\n", err);
        return -1;
    }
    auth_config def;
    if (cfg == NULL) {
        af_config(&def, env, false);
        cfg = &def;
    }
    if (auth_open(cfg, env->st, &env->a, err, sizeof err) != 0) {
        fprintf(stderr, "af_open: %s\n", err);
        return -1;
    }
    return 0;
}

int af_reopen_auth(af_env *env, const auth_config *cfg) {
    auth_close(env->a);
    env->a = NULL;
    auth_config def;
    if (cfg == NULL) {
        af_config(&def, env, false);
        cfg = &def;
    }
    char err[256];
    if (auth_open(cfg, env->st, &env->a, err, sizeof err) != 0) {
        fprintf(stderr, "af_reopen_auth: %s\n", err);
        return -1;
    }
    return 0;
}

void af_close(af_env *env) {
    auth_close(env->a);
    storage_close(env->st);
    if (env->base != NULL) fx_rm_tree(env->base);
    free(env->base);
    memset(env, 0, sizeof *env);
}

void af_advance(af_env *env, double ms) {
    atomic_store(&env->now_ms, atomic_load(&env->now_ms) + ms);
}

auth_result af_add_user(af_env *env, const char *name, const char *password, auth_user *out) {
    return auth_create_user(env->a, name, strlen(name), (const uint8_t *)password,
                            strlen(password), true, out);
}
