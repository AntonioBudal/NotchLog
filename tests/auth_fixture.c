/*
 * auth_fixture.c — ambiente storage + auth temporário. Contratos em auth_fixture.h.
 */
#include "auth_fixture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fixtures.h"
#include "net_util.h"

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

int af_open_with_content(af_env *env, const auth_config *cfg, const char *content_dir) {
    if (af_open(env, cfg) != 0) return -1;
    char err[512];
    if (content_load(content_dir, &env->c, err, sizeof err) != 0) {
        fprintf(stderr, "af_open_with_content: %s\n", err);
        return -1;
    }
    return 0;
}

bool af_login_cookie(af_env *env, uint16_t port, const char *user, const char *pw,
                     char *cookie_out) {
    (void)env;
    char body[256], buf[512];
    int bl = snprintf(body, sizeof body, "{\"username\":\"%s\",\"password\":\"%s\"}", user, pw);
    int n = snprintf(buf, sizeof buf,
                     "POST /api/auth/login HTTP/1.1\r\nHost: h\r\n"
                     "Content-Type: application/json\r\nContent-Length: %d\r\n\r\n%s",
                     bl, body);
    net_response *r = net_request(port, buf, (size_t)n);
    bool ok = r != NULL && r->status == 200;
    const char *sc = ok ? net_header(r, "Set-Cookie") : NULL;
    ok = false;
    if (sc != NULL) {
        const char *semi = strchr(sc, ';');
        size_t len = semi ? (size_t)(semi - sc) : strlen(sc);
        if (len < 128) {
            memcpy(cookie_out, sc, len);
            cookie_out[len] = '\0';
            ok = true;
        }
    }
    net_response_free(r);
    return ok;
}

void af_close(af_env *env) {
    auth_close(env->a);
    storage_close(env->st);
    content_free(env->c);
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
