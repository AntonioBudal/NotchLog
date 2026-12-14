/*
 * test_cli_user_add.c — subcomando user-add chamado in-process com streams em memória
 * (suite cli_user_add; contrato em specs/002-storage-auth/contracts/cli.md).
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "auth_fixture.h"
#include "cli.h"
#include "fixtures.h"
#include "harness.h"

typedef struct {
    int code;
    char *out, *err; /* free */
} run_result;

/* Executa user-add com os argumentos (terminados em NULL) e a entrada in[0..len).
 * in == NULL → entrada vazia (/dev/null). */
static run_result run(const char *in, size_t len, const char *const *args) {
    char *argv[16];
    int argc = 0;
    argv[argc++] = (char *)"user-add";
    for (; args[argc - 1] != NULL && argc < 15; argc++) argv[argc] = (char *)args[argc - 1];
    argv[argc] = NULL;

    run_result r = {0};
    size_t ol = 0, el = 0;
    FILE *out = open_memstream(&r.out, &ol), *err = open_memstream(&r.err, &el);
    FILE *fin = in != NULL ? fmemopen((void *)in, len, "r") : fopen("/dev/null", "r");
    auth_config cfg;
    auth_config_default(&cfg);
    cfg.kdf_blocks = 8;
    cfg.kdf_passes = 1;
    r.code = cli_user_add(argc, argv, fin, out, err, false, &cfg);
    fclose(fin);
    fclose(out);
    fclose(err);
    return r;
}

static void free_run(run_result *r) {
    free(r->out);
    free(r->err);
}

static char *read_index(const char *dir) {
    char p[256];
    snprintf(p, sizeof p, "%s/users.json", dir);
    return fx_read_file(p, NULL);
}

/* Caso que deve falhar com saída 1 sem alterar users.json. */
static void expect_fail_1(const char *dir, const char *in, size_t len, const char *name) {
    char *before = read_index(dir);
    const char *args[] = {"--data-dir", dir, name, NULL};
    run_result r = run(in, len, args);
    CHECK_INT_EQ(r.code, 1);
    CHECK(r.out != NULL && r.out[0] == '\0');
    CHECK(r.err != NULL && strncmp(r.err, "notchlog: ", 10) == 0);
    char *after = read_index(dir);
    CHECK_STR_EQ(after, before);
    free(before);
    free(after);
    free_run(&r);
}

SUITE(cli_user_add) {
    char *base = fx_data_dir_new();
    CHECK(base != NULL);
    if (base == NULL) return;
    char dir[128];
    snprintf(dir, sizeof dir, "%s/d", base);
    static const char PW[] = "senha-de-teste-1\n";

    /* Sucesso: Ana → ana. */
    {
        const char *args[] = {"--data-dir", dir, "Ana", NULL};
        run_result r = run(PW, strlen(PW), args);
        CHECK_INT_EQ(r.code, 0);
        CHECK(r.out != NULL && strncmp(r.out, "usuário 'ana' criado (id ", 26) == 0);
        if (r.out != NULL && strlen(r.out) == 26 + 16 + 2) {
            char id[17];
            memcpy(id, r.out + 26, 16);
            id[16] = '\0';
            CHECK(storage_valid_id(id));
            CHECK_STR_EQ(r.out + 42, ")\n");
            char *idx = read_index(dir);
            CHECK(idx != NULL && strstr(idx, id) != NULL && strstr(idx, "\"ana\"") != NULL);
            free(idx);
        } else {
            CHECK(!"saída com formato inesperado");
        }
        CHECK_STR_EQ(r.err, "");
        free_run(&r);
    }

    /* Senha com \r\n final aceita igual a \n: login com a senha sem o \r. */
    {
        static const char CRLF[] = "outra-senha-boa\r\n";
        const char *args[] = {"--data-dir", dir, "bia", NULL};
        run_result r = run(CRLF, strlen(CRLF), args);
        CHECK_INT_EQ(r.code, 0);
        free_run(&r);
        /* Sem \n final também é aceito. */
        const char *args2[] = {"--data-dir", dir, "caio", NULL};
        r = run("sem-fim-de-linha", 16, args2);
        CHECK_INT_EQ(r.code, 0);
        free_run(&r);

        af_env env;
        memset(&env, 0, sizeof env);
        CHECK_INT_EQ(storage_open(dir, NULL, &env.st, NULL, NULL, 0), 0);
        auth_config cfg;
        af_config(&cfg, &env, false);
        CHECK_INT_EQ(auth_open(&cfg, env.st, &env.a, NULL, 0), 0);
        if (env.a != NULL) {
            char tok[AUTH_TOKEN_HEX_LEN + 1];
            CHECK_INT_EQ(auth_login(env.a, "bia", 3, (const uint8_t *)"outra-senha-boa", 15,
                                    NULL, tok, NULL),
                         AUTH_OK);
            CHECK_INT_EQ(auth_login(env.a, "caio", 4, (const uint8_t *)"sem-fim-de-linha", 16,
                                    NULL, tok, NULL),
                         AUTH_OK);
            CHECK_INT_EQ(auth_login(env.a, "ana", 3, (const uint8_t *)"senha-de-teste-1", 16,
                                    NULL, tok, NULL),
                         AUTH_OK);
        }
        auth_close(env.a);
        storage_close(env.st);
    }

    /* Repetido → 1 e índice igual. */
    expect_fail_1(dir, PW, strlen(PW), "ANA");
    {
        const char *args[] = {"--data-dir", dir, "ana", NULL};
        run_result r = run(PW, strlen(PW), args);
        CHECK(r.err != NULL && strstr(r.err, "usuário 'ana' já existe") != NULL);
        free_run(&r);
    }

    /* Nome inválido → 1 sem ler a entrada. */
    {
        char *before = read_index(dir);
        FILE *fin = fmemopen((void *)PW, strlen(PW), "r");
        char *o = NULL, *e = NULL;
        size_t ol, el;
        FILE *out = open_memstream(&o, &ol), *err = open_memstream(&e, &el);
        char *argv[] = {(char *)"user-add", (char *)"--data-dir", dir, (char *)"a b", NULL};
        auth_config cfg;
        auth_config_default(&cfg);
        cfg.kdf_blocks = 8;
        cfg.kdf_passes = 1;
        CHECK_INT_EQ(cli_user_add(4, argv, fin, out, err, false, &cfg), 1);
        CHECK_INT_EQ(ftell(fin), 0); /* nada foi lido */
        fclose(fin);
        fclose(out);
        fclose(err);
        CHECK(e != NULL && strstr(e, "nome de usuário inválido") != NULL);
        free(o);
        free(e);
        char *after = read_index(dir);
        CHECK_STR_EQ(after, before);
        free(before);
        free(after);
    }
    expect_fail_1(dir, PW, strlen(PW), "ab");
    expect_fail_1(dir, PW, strlen(PW), "joão");

    /* Senhas inválidas. */
    expect_fail_1(dir, "1234567\n", 8, "dani");                     /* 7 bytes */
    {
        char *big = malloc(1027);
        memset(big, 'x', 1025);
        big[1025] = '\n';
        expect_fail_1(dir, big, 1026, "dani");                      /* 1025 bytes */
        memset(big, 'y', 1024);
        big[1024] = '\n';
        const char *args[] = {"--data-dir", dir, "edu", NULL};      /* 1024 bytes: aceito */
        run_result r = run(big, 1025, args);
        CHECK_INT_EQ(r.code, 0);
        free_run(&r);
        free(big);
    }
    expect_fail_1(dir, "\n", 1, "dani");                            /* vazia */
    expect_fail_1(dir, NULL, 0, "dani");                            /* entrada vazia */
    expect_fail_1(dir, "senha\0com-nulo\n", 15, "dani");           /* byte nulo */

    /* Uso incorreto → 2. */
    {
        const char *a1[] = {NULL};
        run_result r = run(PW, strlen(PW), a1);
        CHECK_INT_EQ(r.code, 2);
        CHECK(r.err != NULL && strstr(r.err, "uso: notchlog user-add") != NULL);
        free_run(&r);
        const char *a2[] = {"--data-dir", dir, "--forca", "fabi", NULL};
        r = run(PW, strlen(PW), a2);
        CHECK_INT_EQ(r.code, 2);
        free_run(&r);
        const char *a3[] = {"--data-dir", dir, "fabi", "extra", NULL};
        r = run(PW, strlen(PW), a3);
        CHECK_INT_EQ(r.code, 2);
        free_run(&r);
        const char *a4[] = {"fabi", "--data-dir", NULL};
        r = run(PW, strlen(PW), a4);
        CHECK_INT_EQ(r.code, 2);
        free_run(&r);
    }

    /* --data-dir respeitado: outra pasta, conta independente. */
    {
        char dir2[160];
        snprintf(dir2, sizeof dir2, "%s/outra", base);
        const char *args[] = {"ana", "--data-dir", dir2, NULL};
        run_result r = run(PW, strlen(PW), args);
        CHECK_INT_EQ(r.code, 0);
        free_run(&r);
        char *idx = read_index(dir2);
        CHECK(idx != NULL && strstr(idx, "\"ana\"") != NULL && strstr(idx, "\"bia\"") == NULL);
        free(idx);
    }

    /* Pasta em uso por outro processo. */
    {
        int up[2], down[2];
        CHECK_INT_EQ(pipe(up), 0);
        CHECK_INT_EQ(pipe(down), 0);
        fflush(NULL);
        pid_t child = fork();
        if (child == 0) {
            close(up[0]);
            close(down[1]);
            storage *st = NULL;
            char c = storage_open(dir, NULL, &st, NULL, NULL, 0) == 0 ? 'k' : 'f';
            (void)!write(up[1], &c, 1);
            (void)!read(down[0], &c, 1); /* espera o pai terminar */
            _exit(0);
        }
        close(up[1]);
        close(down[0]);
        char c = 0;
        CHECK_INT_EQ(read(up[0], &c, 1), 1);
        CHECK_INT_EQ(c, 'k');
        const char *args[] = {"--data-dir", dir, "gabi", NULL};
        run_result r = run(PW, strlen(PW), args);
        CHECK_INT_EQ(r.code, 1);
        char want[96];
        snprintf(want, sizeof want, "em uso pelo processo %ld; pare o servidor", (long)child);
        CHECK(r.err != NULL && strstr(r.err, want) != NULL);
        if (r.err && !strstr(r.err, want)) fprintf(stderr, "  stderr: %s\n", r.err);
        free_run(&r);
        (void)!write(down[1], "x", 1);
        int status = 0;
        waitpid(child, &status, 0);
        close(up[0]);
        close(down[1]);
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    }

    /* Nenhum arquivo contém as senhas (SC-007). */
    CHECK(!fx_tree_contains(base, "senha-de-teste-1", 16));
    CHECK(!fx_tree_contains(base, "outra-senha-boa", 15));
    CHECK(!fx_tree_contains(base, "sem-fim-de-linha", 16));

    fx_rm_tree(base);
    free(base);
}
