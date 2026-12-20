/*
 * test_storage_log.c — logs JSONL (suite storage_log): anexo, leitura, corte da última linha
 * em cada byte, linha inválida no meio, reparo ao anexar e casos de borda (research R4, SC-003).
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "fixtures.h"
#include "harness.h"
#include "storage.h"

#define UID "0123456789abcdef"
#define N 6

typedef struct {
    size_t count;
    size_t lines[64];
    double n[64];
    int stop_at; /* devolve 7 neste evento (1-based); 0 = nunca */
} collect;

static int collect_cb(void *ctx, const json_value *ev, size_t line) {
    collect *c = ctx;
    if (c->count < 64) {
        c->lines[c->count] = line;
        const json_value *n = json_object_get(ev, "n");
        c->n[c->count] = n && json_type_of(n) == JSON_NUMBER ? json_number(n) : -1;
    }
    c->count++;
    return (c->stop_at > 0 && (int)c->count == c->stop_at) ? 7 : 0;
}

static json_value *event(int n) {
    char buf[96];
    snprintf(buf, sizeof buf, "{\"v\":1,\"type\":\"exemplo\",\"n\":%d,\"txt\":\"ção\"}", n);
    return json_parse(buf, strlen(buf), NULL, NULL);
}

static int append_n(storage *st, int n) {
    json_value *e = event(n);
    int rc = storage_log_append(st, UID, "eventos.log", e);
    json_free(e);
    return rc;
}

/* Lê o log; *warn recebe se houve aviso (com o nome do arquivo) no log capturado. */
static int read_log(storage *st, collect *c, size_t *bad, char **logbuf, size_t *loglen,
                    FILE *log) {
    (void)logbuf;
    (void)loglen;
    memset(c, 0, sizeof *c);
    int rc = storage_log_read(st, UID, "eventos.log", collect_cb, c, bad);
    fflush(log);
    return rc;
}

SUITE(storage_log) {
    char *base = fx_data_dir_new();
    CHECK(base != NULL);
    if (base == NULL) return;
    char dir[128], path[256];
    snprintf(dir, sizeof dir, "%s/d", base);
    snprintf(path, sizeof path, "%s/users/%s/eventos.log", dir, UID);
    char *logbuf = NULL;
    size_t loglen = 0;
    FILE *log = open_memstream(&logbuf, &loglen);
    storage *st = NULL;
    CHECK_INT_EQ(storage_open(dir, log, &st, NULL, NULL, 0), 0);
    if (st == NULL) {
        fclose(log);
        free(logbuf);
        fx_rm_tree(base);
        free(base);
        return;
    }
    CHECK_INT_EQ(storage_user_create(st, UID), 0);

    /* Sem o lock do usuário → EDEADLK. */
    errno = 0;
    CHECK_INT_EQ(append_n(st, 0), -1);
    CHECK_INT_EQ(errno, EDEADLK);
    CHECK_INT_EQ(storage_user_lock(st, UID), 0);

    /* Inexistente → 0 eventos sem aviso. */
    collect c;
    size_t bad = 0;
    CHECK_INT_EQ(read_log(st, &c, &bad, &logbuf, &loglen, log), 0);
    CHECK_INT_EQ(c.count, 0);
    CHECK_INT_EQ(loglen, 0);

    /* Anexar N e ler N em ordem; prefixos estáveis. */
    char *prev = NULL;
    size_t prev_len = 0;
    for (int i = 1; i <= N; i++) {
        CHECK_INT_EQ(append_n(st, i), 0);
        size_t len;
        char *cur = fx_read_file(path, &len);
        CHECK(cur != NULL && len > prev_len && cur[len - 1] == '\n');
        if (prev != NULL && cur != NULL) CHECK(memcmp(prev, cur, prev_len) == 0);
        free(prev);
        prev = cur;
        prev_len = len;
    }
    CHECK_MODE(path, 0600);
    CHECK_INT_EQ(read_log(st, &c, &bad, &logbuf, &loglen, log), 0);
    CHECK_INT_EQ(c.count, N);
    for (size_t i = 0; i < N && i < c.count; i++) {
        CHECK_INT_EQ(c.lines[i], i + 1);
        CHECK_INT_EQ((int)c.n[i], (int)i + 1);
    }
    CHECK_INT_EQ(loglen, 0);
    CHECK(prev != NULL && strncmp(prev, "{\"v\":1,\"type\":\"exemplo\",\"n\":1,", 30) == 0);

    /* Recusas: sem "v":1, não objeto, nome inválido. */
    const char *bad_events[] = {"{\"n\":1}", "{\"v\":2}", "[1]", "\"v\""};
    for (size_t i = 0; i < sizeof bad_events / sizeof bad_events[0]; i++) {
        json_value *e = json_parse(bad_events[i], strlen(bad_events[i]), NULL, NULL);
        errno = 0;
        CHECK_INT_EQ(storage_log_append(st, UID, "eventos.log", e), -1);
        CHECK_INT_EQ(errno, EINVAL);
        json_free(e);
    }
    {
        json_value *e = event(99);
        const char *names[] = {"../x.log", ".x.log", "X.log", "x.json", "a/b.log"};
        for (size_t i = 0; i < 5; i++) {
            errno = 0;
            CHECK_INT_EQ(storage_log_append(st, UID, names[i], e), -1);
            CHECK_INT_EQ(errno, EINVAL);
        }
        errno = 0;
        CHECK_INT_EQ(storage_log_append(st, NULL, "eventos.log", e), -1);
        CHECK_INT_EQ(errno, EINVAL);
        json_free(e);
    }

    /* Callback que devolve 7 interrompe. */
    memset(&c, 0, sizeof c);
    c.stop_at = 3;
    CHECK_INT_EQ(storage_log_read(st, UID, "eventos.log", collect_cb, &c, NULL), 7);
    CHECK_INT_EQ(c.count, 3);

    /* Corte em cada byte da última linha (e só sem o '\n'): N−1 eventos + aviso. */
    size_t last_start = prev_len - 1;
    while (last_start > 0 && prev[last_start - 1] != '\n') last_start--;
    size_t last_len = prev_len - last_start; /* inclui o '\n' */
    int all_ok = 0, total = 0;
    for (size_t cut = 1; cut < last_len; cut++) {
        total++;
        CHECK_INT_EQ(fx_write_file(path, prev, last_start + cut), 0);
        fflush(log);
        size_t before = loglen;
        int rc = read_log(st, &c, &bad, &logbuf, &loglen, log);
        bool warned = loglen > before && strstr(logbuf + before, "eventos.log") != NULL &&
                      strstr(logbuf + before, "incompleta") != NULL;
        if (rc == 0 && c.count == N - 1 && warned) all_ok++;
    }
    CHECK_INT_EQ(all_ok, total);
    CHECK_INT_EQ(total, (int)last_len - 1);

    /* Última linha completa mas inválida → ignorada com aviso. */
    {
        size_t len = last_start + 16;
        char *buf = malloc(len);
        memcpy(buf, prev, last_start);
        memcpy(buf + last_start, "{\"v\":1,\"n\":    \n", 16);
        CHECK_INT_EQ(fx_write_file(path, buf, len), 0);
        size_t before = loglen;
        CHECK_INT_EQ(read_log(st, &c, &bad, &logbuf, &loglen, log), 0);
        CHECK_INT_EQ(c.count, N - 1);
        CHECK(loglen > before);
        free(buf);
    }

    /* Linha inválida no meio → −1/EBADMSG e bad_line. */
    {
        size_t l2 = 0, seen = 0;
        while (seen < 2) /* início da 3ª linha */
            if (prev[l2++] == '\n') seen++;
        char *buf = malloc(prev_len + 8);
        memcpy(buf, prev, l2);
        memcpy(buf + l2, "{lixo}\n", 7);
        memcpy(buf + l2 + 7, prev + l2, prev_len - l2);
        CHECK_INT_EQ(fx_write_file(path, buf, prev_len + 7), 0);
        bad = 0;
        errno = 0;
        CHECK_INT_EQ(read_log(st, &c, &bad, &logbuf, &loglen, log), -1);
        CHECK_INT_EQ(errno, EBADMSG);
        CHECK_INT_EQ(bad, 3);
        /* Linha válida como JSON mas sem "v":1 no meio também é dano. */
        memcpy(buf + l2, "[1,2,3]", 7);
        CHECK_INT_EQ(fx_write_file(path, buf, prev_len + 7), 0);
        errno = 0;
        CHECK_INT_EQ(read_log(st, &c, &bad, &logbuf, &loglen, log), -1);
        CHECK_INT_EQ(errno, EBADMSG);
        CHECK_INT_EQ(bad, 3);
        free(buf);
    }

    /* Log cortado + anexo: fragmento removido com aviso e leitura sem erro. */
    {
        CHECK_INT_EQ(fx_write_file(path, prev, last_start + 5), 0);
        size_t before = loglen;
        CHECK_INT_EQ(append_n(st, 100), 0);
        fflush(log);
        CHECK(loglen > before && strstr(logbuf + before, "eventos.log") != NULL);
        before = loglen;
        CHECK_INT_EQ(read_log(st, &c, &bad, &logbuf, &loglen, log), 0);
        CHECK_INT_EQ(c.count, N);
        CHECK_INT_EQ((int)c.n[N - 1], 100);
        CHECK_INT_EQ(loglen, before);
        size_t len;
        char *cur = fx_read_file(path, &len);
        CHECK(cur != NULL && len > last_start && memcmp(cur, prev, last_start) == 0);
        free(cur);
    }

    /* Arquivo vazio → 0 sem aviso; uma única linha incompleta → 0 com aviso. */
    {
        CHECK_INT_EQ(fx_write_file(path, "", 0), 0);
        size_t before = loglen;
        CHECK_INT_EQ(read_log(st, &c, &bad, &logbuf, &loglen, log), 0);
        CHECK_INT_EQ(c.count, 0);
        CHECK_INT_EQ(loglen, before);
        CHECK_INT_EQ(fx_write_file(path, "{\"v\":1", 6), 0);
        CHECK_INT_EQ(read_log(st, &c, &bad, &logbuf, &loglen, log), 0);
        CHECK_INT_EQ(c.count, 0);
        CHECK(loglen > before);
        /* Anexo sobre uma linha única incompleta: arquivo passa a ter só o evento novo. */
        CHECK_INT_EQ(append_n(st, 1), 0);
        CHECK_INT_EQ(read_log(st, &c, &bad, &logbuf, &loglen, log), 0);
        CHECK_INT_EQ(c.count, 1);
    }

    /* Linha acima de 1 MiB é inválida (no meio: erro). */
    {
        size_t big = STORAGE_LOG_LINE_MAX + 10;
        char *buf = malloc(big + 64);
        size_t o = 0;
        memcpy(buf + o, "{\"v\":1,\"s\":\"", 12);
        o += 12;
        memset(buf + o, 'a', big - 14);
        o += big - 14;
        memcpy(buf + o, "\"}\n", 3);
        o += 3;
        memcpy(buf + o, "{\"v\":1,\"n\":2}\n", 14);
        o += 14;
        CHECK_INT_EQ(fx_write_file(path, buf, o), 0);
        errno = 0;
        bad = 0;
        CHECK_INT_EQ(read_log(st, &c, &bad, &logbuf, &loglen, log), -1);
        CHECK_INT_EQ(errno, EBADMSG);
        CHECK_INT_EQ(bad, 1);
        free(buf);
    }

    /* research R6 — base: N eventos válidos (prev). */
    size_t cur_len;
    char *cur;

    /* (a) Falha de escrita e de fsync: −1 e arquivo byte a byte igual ao anterior. */
    {
        static const storage_stage stages[] = {STORAGE_STAGE_WRITE, STORAGE_STAGE_FSYNC};
        for (int k = 0; k < 2; k++) {
            CHECK_INT_EQ(fx_write_file(path, prev, prev_len), 0);
            storage_test_fail_append(stages[k], k == 0 ? ENOSPC : EIO);
            errno = 0;
            CHECK_INT_EQ(append_n(st, 77), -1);
            CHECK_INT_EQ(errno, k == 0 ? ENOSPC : EIO);
            cur = fx_read_file(path, &cur_len);
            CHECK(cur != NULL && cur_len == prev_len && memcmp(cur, prev, prev_len) == 0);
            free(cur);
            CHECK_INT_EQ(read_log(st, &c, &bad, &logbuf, &loglen, log), 0);
            CHECK_INT_EQ(c.count, N);
        }
        /* Arquivo novo: a falha o deixa vazio (nenhum evento aparece). */
        CHECK_INT_EQ(unlink(path), 0);
        storage_test_fail_append(STORAGE_STAGE_WRITE, ENOSPC);
        CHECK_INT_EQ(append_n(st, 78), -1);
        cur = fx_read_file(path, &cur_len);
        CHECK(cur != NULL && cur_len == 0);
        free(cur);
        /* O gatilho foi consumido: o próximo anexa. */
        CHECK_INT_EQ(append_n(st, 79), 0);
        CHECK_INT_EQ(read_log(st, &c, &bad, &logbuf, &loglen, log), 0);
        CHECK_INT_EQ(c.count, 1);
    }

    /* (b) Última linha com '\n' mas JSON cortado: o append a descarta com aviso e a leitura
     * seguinte devolve todos os eventos válidos (antes da correção: EBADMSG na linha N). */
    {
        static const char *const tails[] = {"{\"v\":1,\"n\":    \n", "{\"v\":1,\"evento\":\"ad\n",
                                            "\n", "lixo\n"};
        for (size_t k = 0; k < sizeof tails / sizeof tails[0]; k++) {
            size_t tl = strlen(tails[k]);
            char *buf = malloc(prev_len + tl);
            memcpy(buf, prev, prev_len);
            memcpy(buf + prev_len, tails[k], tl);
            CHECK_INT_EQ(fx_write_file(path, buf, prev_len + tl), 0);
            fflush(log);
            size_t before = loglen;
            CHECK_INT_EQ(append_n(st, 200), 0);
            fflush(log);
            CHECK(loglen > before && strstr(logbuf + before, "eventos.log") != NULL);
            errno = 0;
            CHECK_INT_EQ(read_log(st, &c, &bad, &logbuf, &loglen, log), 0);
            CHECK_INT_EQ(c.count, N + 1);
            CHECK_INT_EQ((int)c.n[N], 200);
            cur = fx_read_file(path, &cur_len);
            CHECK(cur != NULL && cur_len > prev_len && memcmp(cur, prev, prev_len) == 0);
            free(cur);
            free(buf);
        }
        /* Linha inválida seguida de fragmento: dano (EBADMSG) e arquivo intacto. */
        static const char junk[] = "{lixo}\n{\"v\":1,\"n\":";
        char *buf = malloc(prev_len + sizeof junk);
        memcpy(buf, prev, prev_len);
        memcpy(buf + prev_len, junk, sizeof junk - 1);
        size_t bl = prev_len + sizeof junk - 1;
        CHECK_INT_EQ(fx_write_file(path, buf, bl), 0);
        errno = 0;
        CHECK_INT_EQ(append_n(st, 201), -1);
        CHECK_INT_EQ(errno, EBADMSG);
        cur = fx_read_file(path, &cur_len);
        CHECK(cur != NULL && cur_len == bl && memcmp(cur, buf, bl) == 0);
        free(cur);
        free(buf);
    }

    /* (c) Última linha íntegra de outra versão, sem "v" ou longa demais: dano na leitura e no
     * append, arquivo byte a byte igual. */
    {
        size_t big = STORAGE_LOG_LINE_MAX + 10;
        char *huge = malloc(big + 1);
        memcpy(huge, "{\"v\":1,\"s\":\"", 12);
        memset(huge + 12, 'a', big - 14);
        memcpy(huge + big - 2, "\"}", 2);
        huge[big] = '\n';
        char deep[80];
        size_t dl = 0;
        for (int i = 0; i < 33; i++) deep[dl++] = '[';
        for (int i = 0; i < 33; i++) deep[dl++] = ']';
        deep[dl++] = '\n';
        const struct {
            const char *s;
            size_t len;
        } tails[] = {
            {"{\"v\":2,\"evento\":\"add\"}\n", 23},
            {"{\"evento\":\"add\"}\n", 17},
            {"[1,2,3]\n", 8},
            {"{\"v\":\"1\"}\n", 10},
            {huge, big + 1},
            {deep, dl},
        };
        for (size_t k = 0; k < sizeof tails / sizeof tails[0]; k++) {
            size_t bl = prev_len + tails[k].len;
            char *buf = malloc(bl);
            memcpy(buf, prev, prev_len);
            memcpy(buf + prev_len, tails[k].s, tails[k].len);
            CHECK_INT_EQ(fx_write_file(path, buf, bl), 0);
            errno = 0;
            bad = 0;
            CHECK_INT_EQ(read_log(st, &c, &bad, &logbuf, &loglen, log), -1);
            CHECK_INT_EQ(errno, EBADMSG);
            CHECK_INT_EQ(bad, N + 1);
            errno = 0;
            CHECK_INT_EQ(append_n(st, 300), -1);
            CHECK_INT_EQ(errno, EBADMSG);
            cur = fx_read_file(path, &cur_len);
            CHECK(cur != NULL && cur_len == bl && memcmp(cur, buf, bl) == 0);
            free(cur);
            free(buf);
        }
        free(huge);
    }
    CHECK_INT_EQ(fx_write_file(path, prev, prev_len), 0);

    storage_user_unlock(st, UID);
    errno = 0;
    CHECK_INT_EQ(storage_log_read(st, UID, "eventos.log", collect_cb, &c, NULL), -1);
    CHECK_INT_EQ(errno, EDEADLK);

    free(prev);
    storage_close(st);
    fclose(log);
    free(logbuf);
    fx_rm_tree(base);
    free(base);
}
