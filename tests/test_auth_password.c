/*
 * test_auth_password.c — normalização de nomes, limites de senha, hash/verify Argon2i em
 * formato PHC e rejeição de PHC adulterado (suite auth_password).
 */
#include <stdio.h>
#include <string.h>

#include "auth_fixture.h"
#include "harness.h"

static int norm(const char *in, char out[AUTH_USERNAME_MAX + 1]) {
    return auth_normalize_username(in, strlen(in), out);
}

static int verify(const char *phc, const char *pw) {
    return auth_verify_password(phc, (const uint8_t *)pw, strlen(pw));
}

/* true se phc segue $argon2i$v=19$m=<m>,t=<t>,p=1$<22 b64>$<43 b64>. */
static bool phc_shape(const char *phc, unsigned m, unsigned t) {
    char prefix[64];
    int n = snprintf(prefix, sizeof prefix, "$argon2i$v=19$m=%u,t=%u,p=1$", m, t);
    if (strncmp(phc, prefix, (size_t)n) != 0) return false;
    const char *salt = phc + n;
    const char *d = strchr(salt, '$');
    if (d == NULL || d - salt != 22) return false;
    if (strlen(d + 1) != 43) return false;
    for (const char *p = salt; *p; p++)
        if (*p != '$' && strchr("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/",
                                *p) == NULL)
            return false;
    return true;
}

SUITE(auth_password) {
    char out[AUTH_USERNAME_MAX + 1];
    CHECK_INT_EQ(norm("Ana", out), 0);
    CHECK_STR_EQ(out, "ana");
    CHECK_INT_EQ(norm("abc", out), 0);
    CHECK_INT_EQ(norm("a_b-C9", out), 0);
    CHECK_STR_EQ(out, "a_b-c9");
    CHECK_INT_EQ(norm("abcdefghijklmnopqrstuvwxyz012345", out), 0); /* 32 */
    CHECK_INT_EQ(norm("abcdefghijklmnopqrstuvwxyz0123456", out), -1); /* 33 */
    CHECK_INT_EQ(norm("ab", out), -1);
    CHECK_INT_EQ(norm("", out), -1);
    CHECK_INT_EQ(norm("ana maria", out), -1);
    CHECK_INT_EQ(norm("joão", out), -1);
    CHECK_INT_EQ(norm("ana.b", out), -1);
    CHECK_INT_EQ(norm("ana@b", out), -1);
    CHECK_INT_EQ(auth_normalize_username("ana\0x", 5, out), -1);

    CHECK(!auth_password_len_ok(7));
    CHECK(auth_password_len_ok(8));
    CHECK(auth_password_len_ok(1024));
    CHECK(!auth_password_len_ok(1025));
    CHECK(!auth_password_len_ok(0));

    af_env env;
    CHECK_INT_EQ(af_open(&env, NULL), 0);
    if (env.a == NULL) {
        af_close(&env);
        return;
    }
    char h1[AUTH_PHC_MAX], h2[AUTH_PHC_MAX];
    const char *pw = "senha-de-teste-1";
    CHECK_INT_EQ(auth_hash_password(env.a, (const uint8_t *)pw, strlen(pw), h1), 0);
    CHECK_INT_EQ(auth_hash_password(env.a, (const uint8_t *)pw, strlen(pw), h2), 0);
    CHECK(phc_shape(h1, 8, 1));
    CHECK(strcmp(h1, h2) != 0); /* sal diferente */
    CHECK_INT_EQ(verify(h1, pw), 1);
    CHECK_INT_EQ(verify(h2, pw), 1);
    CHECK_INT_EQ(verify(h1, "senha-de-teste-2"), 0);
    CHECK_INT_EQ(verify(h1, "Senha-de-teste-1"), 0);
    CHECK_INT_EQ(verify(h1, "senha-de-teste-1 "), 0);

    const char *utf = "ção-😀-senha";
    char hu[AUTH_PHC_MAX];
    CHECK_INT_EQ(auth_hash_password(env.a, (const uint8_t *)utf, strlen(utf), hu), 0);
    CHECK_INT_EQ(verify(hu, utf), 1);
    CHECK_INT_EQ(verify(hu, "çao-😀-senha"), 0);
    CHECK_INT_EQ(verify(hu, "ção-😁-senha"), 0);

    /* PHC adulterado → −1. Monta a partir do PHC válido trocando partes. */
    const char *salt_start = strchr(h1 + 1, '$');          /* $v=19 */
    salt_start = strchr(salt_start + 1, '$');               /* $m=... */
    salt_start = strchr(salt_start + 1, '$') + 1;           /* sal */
    const char *hash_start = strchr(salt_start, '$') + 1;   /* hash */
    char salt[64], hash[64];
    snprintf(salt, sizeof salt, "%.*s", (int)(hash_start - 1 - salt_start), salt_start);
    snprintf(hash, sizeof hash, "%s", hash_start);

    char bad[256];
    const struct {
        const char *fmt;
        const char *a;
        const char *b;
    } cases[] = {
        {"$argon2id$v=19$m=8,t=1,p=1$%s$%s", salt, hash},
        {"$argon2i$v=18$m=8,t=1,p=1$%s$%s", salt, hash},
        {"$argon2i$v=19$m=262145,t=1,p=1$%s$%s", salt, hash},
        {"$argon2i$v=19$m=7,t=1,p=1$%s$%s", salt, hash},
        {"$argon2i$v=19$m=8,t=0,p=1$%s$%s", salt, hash},
        {"$argon2i$v=19$m=8,t=11,p=1$%s$%s", salt, hash},
        {"$argon2i$v=19$m=8,t=1,p=2$%s$%s", salt, hash},
        {"$argon2i$v=19$m=08,t=1,p=1$%s$%s", salt, hash},
        {"$argon2i$v=19$m=8,t=1,p=1$%s$%s", "AAAAAAAAAA", hash},   /* 7 bytes */
        {"$argon2i$v=19$m=8,t=1,p=1$%s$%s",
         "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA",
         hash}, /* 65 bytes */
        {"$argon2i$v=19$m=8,t=1,p=1$%s$%s", salt,
         "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"}, /* 31 bytes */
        {"$argon2i$v=19$m=8,t=1,p=1$%s$%s", salt, "!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!"},
        {"$argon2i$v=19$m=8,t=1,p=1$%s$%s=", salt, hash},
        {"$argon2i$v=19$m=8,t=1$%s$%s", salt, hash},
        {"$argon2i$v=19$m=8,t=1,p=1$%s%s", salt, ""},
        {"%s%s", "", ""},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        snprintf(bad, sizeof bad, cases[i].fmt, cases[i].a, cases[i].b);
        int r = verify(bad, pw);
        if (r != -1) fprintf(stderr, "  caso %zu: %s\n", i, bad);
        CHECK_INT_EQ(r, -1);
    }
    CHECK_INT_EQ(auth_verify_password(NULL, (const uint8_t *)pw, strlen(pw)), -1);
    af_close(&env);

    /* Um caso com os parâmetros reais. */
    auth_config real;
    auth_config_default(&real);
    CHECK_INT_EQ(real.kdf_blocks, 65536);
    CHECK_INT_EQ(real.kdf_passes, 3);
    CHECK_INT_EQ(af_open(&env, &real), 0);
    if (env.a != NULL) {
        char hr[AUTH_PHC_MAX];
        CHECK_INT_EQ(auth_hash_password(env.a, (const uint8_t *)pw, strlen(pw), hr), 0);
        CHECK(phc_shape(hr, 65536, 3));
        CHECK_INT_EQ(verify(hr, pw), 1);
    }
    af_close(&env);
}
