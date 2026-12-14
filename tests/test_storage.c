/*
 * test_storage.c — núcleo do storage (suite storage_core: aleatoriedade, IDs, abertura,
 * trava, documentos, pastas e mutex de usuário) e atomicidade das gravações
 * (suite storage_atomic, SC-002).
 */
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "fixtures.h"
#include "harness.h"
#include "storage.h"

/* Abre um storage novo em <tmp>/d. *base recebe a pasta temporária (free + fx_rm_tree). */
static storage *open_fresh(char **base, FILE *log) {
    *base = fx_data_dir_new();
    if (*base == NULL) return NULL;
    char dir[128];
    snprintf(dir, sizeof dir, "%s/d", *base);
    storage *st = NULL;
    char err[256];
    if (storage_open(dir, log, &st, NULL, err, sizeof err) != 0) {
        fprintf(stderr, "storage_open: %s\n", err);
        return NULL;
    }
    return st;
}

static void close_fresh(storage *st, char *base) {
    storage_close(st);
    if (base != NULL) fx_rm_tree(base);
    free(base);
}

static json_value *parse(const char *s) { return json_parse(s, strlen(s), NULL, NULL); }

/* Serializa v (para comparar documentos). Posse do chamador. */
static char *ser(const json_value *v) { return v ? json_serialize(v, NULL) : NULL; }

static void write_and_check_einval(storage *st, const char *name, const char *json) {
    json_value *v = parse(json);
    CHECK(v != NULL);
    errno = 0;
    CHECK_INT_EQ(storage_doc_write(st, NULL, name, v), -1);
    CHECK_INT_EQ(errno, EINVAL);
    json_free(v);
}

SUITE(storage_core) {
    /* storage_random */
    unsigned char a[4096], b[32], c[32];
    memset(a, 0, sizeof a);
    CHECK_INT_EQ(storage_random(a, 1), 0);
    CHECK_INT_EQ(storage_random(a, 4096), 0);
    bool nonzero = false;
    for (size_t i = 0; i < sizeof a; i++) nonzero |= a[i] != 0;
    CHECK(nonzero);
    CHECK_INT_EQ(storage_random(b, 32), 0);
    CHECK_INT_EQ(storage_random(c, 32), 0);
    CHECK(memcmp(b, c, 32) != 0);

    /* storage_new_id: 1000 válidos e distintos */
    static char ids[1000][STORAGE_ID_LEN + 1];
    bool all_valid = true, all_distinct = true;
    for (int i = 0; i < 1000; i++) {
        if (storage_new_id(ids[i]) != 0 || !storage_valid_id(ids[i])) all_valid = false;
        for (int j = 0; j < i && all_distinct; j++)
            if (strcmp(ids[i], ids[j]) == 0) all_distinct = false;
    }
    CHECK(all_valid);
    CHECK(all_distinct);

    /* storage_valid_id */
    CHECK(storage_valid_id("0123456789abcdef"));
    CHECK(!storage_valid_id(""));
    CHECK(!storage_valid_id("0123456789abcde"));
    CHECK(!storage_valid_id("0123456789abcdef0"));
    CHECK(!storage_valid_id("0123456789ABCDEF"));
    CHECK(!storage_valid_id("../x"));
    CHECK(!storage_valid_id("0123456789abcdeg"));
    CHECK(!storage_valid_id(NULL));

    /* storage_open cria pastas, .lock e grava o PID */
    char *base = NULL;
    storage *st = open_fresh(&base, NULL);
    CHECK(st != NULL);
    if (st == NULL) {
        free(base);
        return;
    }
    char p[256];
    snprintf(p, sizeof p, "%s/d", base);
    CHECK_MODE(p, 0700);
    snprintf(p, sizeof p, "%s/d/users", base);
    CHECK_MODE(p, 0700);
    snprintf(p, sizeof p, "%s/d/.lock", base);
    CHECK_MODE(p, 0600);
    char *lockc = fx_read_file(p, NULL);
    char want_pid[32];
    snprintf(want_pid, sizeof want_pid, "%ld\n", (long)getpid());
    CHECK_STR_EQ(lockc, want_pid);
    free(lockc);
    CHECK(storage_dir(st)[0] == '/');

    /* Segunda abertura no mesmo processo é recusada. */
    {
        storage *st2 = NULL;
        long pid = 0;
        char err[256] = "";
        snprintf(p, sizeof p, "%s/d", base);
        CHECK_INT_EQ(storage_open(p, NULL, &st2, &pid, err, sizeof err), -1);
        CHECK_INT_EQ(errno, EBUSY);
        CHECK(st2 == NULL);
        CHECK_INT_EQ(pid, (long)getpid());
        CHECK(strstr(err, "em uso pelo processo") != NULL);
    }

    /* Documentos na raiz: ida e volta. */
    json_value *doc = parse("{\"v\":1,\"nome\":\"ção\",\"n\":[1,2,3]}");
    CHECK_INT_EQ(storage_doc_write(st, NULL, "teste.json", doc), 0);
    json_value *back = NULL;
    CHECK_INT_EQ(storage_doc_read(st, NULL, "teste.json", &back), 0);
    char *s1 = ser(doc), *s2 = ser(back);
    CHECK_STR_EQ(s2, s1);
    free(s1);
    free(s2);
    json_free(back);
    snprintf(p, sizeof p, "%s/d/teste.json", base);
    CHECK_MODE(p, 0600);

    /* Escrita recusa sem "v":1 ou não objeto. */
    write_and_check_einval(st, "x.json", "{\"a\":1}");
    write_and_check_einval(st, "x.json", "{\"v\":2}");
    write_and_check_einval(st, "x.json", "{\"v\":\"1\"}");
    write_and_check_einval(st, "x.json", "[1]");
    write_and_check_einval(st, "x.json", "1");
    snprintf(p, sizeof p, "%s/d/x.json", base);
    CHECK_INT_EQ(fx_mode(p), -1);

    /* Leitura: "v":2, array, JSON inválido → EINVAL; inexistente → ENOENT. */
    const char *bad[] = {"{\"v\":2}", "[{\"v\":1}]", "{\"v\":1", "", "{\"v\":1}x"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        snprintf(p, sizeof p, "%s/d/ruim.json", base);
        CHECK_INT_EQ(fx_write_file(p, bad[i], strlen(bad[i])), 0);
        json_value *r = (json_value *)1;
        errno = 0;
        CHECK_INT_EQ(storage_doc_read(st, NULL, "ruim.json", &r), -1);
        CHECK_INT_EQ(errno, EINVAL);
        CHECK(r == NULL);
        CHECK(storage_last_error()[0] != '\0');
    }
    {
        json_value *r = NULL;
        errno = 0;
        CHECK_INT_EQ(storage_doc_read(st, NULL, "nada.json", &r), -1);
        CHECK_INT_EQ(errno, ENOENT);
    }

    /* Nomes inválidos → EINVAL sem criar arquivo. */
    const char *names[] = {"../a.json", ".x.json", "A.json", "a.txt", "a/b.json", ".json", "",
                           "a.json.tmp"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        errno = 0;
        CHECK_INT_EQ(storage_doc_write(st, NULL, names[i], doc), -1);
        CHECK_INT_EQ(errno, EINVAL);
        json_value *r = NULL;
        errno = 0;
        CHECK_INT_EQ(storage_doc_read(st, NULL, names[i], &r), -1);
        CHECK_INT_EQ(errno, EINVAL);
    }
    snprintf(p, sizeof p, "%s/a.json", base);
    CHECK_INT_EQ(fx_mode(p), -1);
    snprintf(p, sizeof p, "%s/d/A.json", base);
    CHECK_INT_EQ(fx_mode(p), -1);

    /* Pasta do usuário. */
    const char *uid = "00112233445566aa";
    CHECK_INT_EQ(storage_user_create(st, uid), 0);
    CHECK_INT_EQ(storage_user_create(st, uid), 0); /* idempotente */
    snprintf(p, sizeof p, "%s/d/users/%s", base, uid);
    CHECK_MODE(p, 0700);
    errno = 0;
    CHECK_INT_EQ(storage_user_create(st, "../../escape0000"), -1);
    CHECK_INT_EQ(errno, EINVAL);
    CHECK_INT_EQ(storage_user_create(st, "ABCDEF0123456789"), -1);

    /* Lock do usuário: repetido, ID inválido, documento exige o lock. */
    for (int i = 0; i < 3; i++) {
        CHECK_INT_EQ(storage_user_lock(st, uid), 0);
        storage_user_unlock(st, uid);
    }
    errno = 0;
    CHECK_INT_EQ(storage_user_lock(st, "nao-e-id"), -1);
    CHECK_INT_EQ(errno, EINVAL);
    errno = 0;
    CHECK_INT_EQ(storage_doc_write(st, uid, "perfil.json", doc), -1);
    CHECK_INT_EQ(errno, EDEADLK);
    CHECK_INT_EQ(storage_user_lock(st, uid), 0);
    CHECK_INT_EQ(storage_doc_write(st, uid, "perfil.json", doc), 0);
    back = NULL;
    CHECK_INT_EQ(storage_doc_read(st, uid, "perfil.json", &back), 0);
    CHECK(back != NULL);
    json_free(back);
    storage_user_unlock(st, uid);
    errno = 0;
    back = NULL;
    CHECK_INT_EQ(storage_doc_read(st, uid, "perfil.json", &back), -1);
    CHECK_INT_EQ(errno, EDEADLK);

    /* remove_empty: só pasta vazia. */
    errno = 0;
    CHECK_INT_EQ(storage_user_remove_empty(st, uid), -1);
    CHECK_INT_EQ(errno, ENOTEMPTY);
    const char *uid2 = "ffeeddccbbaa9988";
    CHECK_INT_EQ(storage_user_create(st, uid2), 0);
    CHECK_INT_EQ(storage_user_remove_empty(st, uid2), 0);
    snprintf(p, sizeof p, "%s/d/users/%s", base, uid2);
    CHECK_INT_EQ(fx_mode(p), -1);
    CHECK_INT_EQ(storage_user_remove_empty(st, uid2), 0); /* ausente não é erro */

    json_free(doc);
    close_fresh(st, base);

    /* Pasta pré-existente com modo aberto: aviso, modo não alterado. */
    base = fx_data_dir_new();
    CHECK(base != NULL);
    if (base != NULL) {
        chmod(base, 0755);
        char *logbuf = NULL;
        size_t loglen = 0;
        FILE *log = open_memstream(&logbuf, &loglen);
        storage *st3 = NULL;
        CHECK_INT_EQ(storage_open(base, log, &st3, NULL, NULL, 0), 0);
        fflush(log);
        CHECK(logbuf != NULL && strstr(logbuf, "permiss") != NULL);
        CHECK_MODE(base, 0755);
        storage_close(st3);
        fclose(log);
        free(logbuf);
        fx_rm_tree(base);
        free(base);
    }
}

/* ------------------------------------------------------------------------------------ */
/* Atomicidade (US3)                                                                     */

static bool doc_equals(storage *st, const char *expect_json) {
    json_value *r = NULL;
    if (storage_doc_read(st, NULL, "doc.json", &r) != 0) return false;
    char *s = ser(r);
    bool eq = s != NULL && strcmp(s, expect_json) == 0;
    free(s);
    json_free(r);
    return eq;
}

/* Conta arquivos temporários (.doc.json.tmp-*) na raiz. */
static int count_tmp(const char *base) {
    char dir[128];
    snprintf(dir, sizeof dir, "%s/d", base);
    DIR *d = opendir(dir);
    if (d == NULL) return -1;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL)
        if (strncmp(e->d_name, ".doc.json.tmp-", 14) == 0) n++;
    closedir(d);
    return n;
}

SUITE(storage_atomic) {
    char *base = NULL;
    storage *st = open_fresh(&base, NULL);
    CHECK(st != NULL);
    if (st == NULL) {
        free(base);
        return;
    }
    static const char V1[] = "{\"v\":1,\"versao\":\"um\",\"n\":1}";
    static const char V2[] = "{\"v\":1,\"versao\":\"dois\",\"n\":2,\"extra\":[1,2,3]}";
    json_value *v1 = parse(V1), *v2 = parse(V2);

    const storage_stage stages[] = {STORAGE_STAGE_WRITE, STORAGE_STAGE_FSYNC,
                                    STORAGE_STAGE_CLOSE, STORAGE_STAGE_RENAME};
    for (size_t s = 0; s < sizeof stages / sizeof stages[0]; s++) {
        for (int crash = 0; crash <= 1; crash++) {
            int ok = 0;
            for (int rep = 0; rep < 10; rep++) {
                if (storage_doc_write(st, NULL, "doc.json", v1) != 0) continue;
                storage_test_fail_at(stages[s], EIO, crash != 0);
                errno = 0;
                int rc = storage_doc_write(st, NULL, "doc.json", v2);
                if (rc == -1 && errno == EIO && doc_equals(st, V1)) ok++;
            }
            CHECK_INT_EQ(ok, 10);
            int tmps = count_tmp(base);
            if (crash) CHECK(tmps >= 10); /* queda deixa o temporário */
            else CHECK_INT_EQ(tmps, 0);
            if (crash) {
                /* Reabrir limpa os órfãos. */
                char dir[128];
                snprintf(dir, sizeof dir, "%s/d", base);
                storage_close(st);
                st = NULL;
                CHECK_INT_EQ(storage_open(dir, NULL, &st, NULL, NULL, 0), 0);
                if (st == NULL) goto out;
                CHECK_INT_EQ(count_tmp(base), 0);
                CHECK(doc_equals(st, V1));
            }
        }
    }

    /* DIRSYNC: −1, mas o novo conteúdo já está visível. */
    CHECK_INT_EQ(storage_doc_write(st, NULL, "doc.json", v1), 0);
    storage_test_fail_at(STORAGE_STAGE_DIRSYNC, EIO, false);
    errno = 0;
    CHECK_INT_EQ(storage_doc_write(st, NULL, "doc.json", v2), -1);
    CHECK_INT_EQ(errno, EIO);
    CHECK(doc_equals(st, V2));
    CHECK_INT_EQ(count_tmp(base), 0);

    /* ENOSPC em WRITE: errno preservado e sem temporário. */
    storage_test_fail_at(STORAGE_STAGE_WRITE, ENOSPC, false);
    errno = 0;
    CHECK_INT_EQ(storage_doc_write(st, NULL, "doc.json", v1), -1);
    CHECK_INT_EQ(errno, ENOSPC);
    CHECK_INT_EQ(count_tmp(base), 0);
    CHECK(doc_equals(st, V2));

    /* Gatilho é consumido: a próxima gravação funciona. */
    CHECK_INT_EQ(storage_doc_write(st, NULL, "doc.json", v1), 0);
    CHECK(doc_equals(st, V1));

out:
    storage_test_fail_at(STORAGE_STAGE_NONE, 0, false);
    json_free(v1);
    json_free(v2);
    close_fresh(st, base);
}
