/*
 * test_habits_replay.c — releitura de registros.log (habits_replay) e operações aleatórias com
 * comparação memória × disco (habits_random).
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "habits_fixture.h"
#include "harness.h"

#define FREQ ",\"frequencia\":{\"tipo\":\"diaria\"}"
#define MOMENTO "2026-12-20T12:00:00.000Z"

/* Linha de evento add/edit em buf. */
static void reg_line(char *buf, size_t cap, const char *evento, const char *eid, const char *hid,
                     const char *data, const char *momento, const char *valor) {
    snprintf(buf, cap,
             "{\"v\":1,\"evento\":\"%s\",\"registro\":{\"id\":\"%s\",\"habito_id\":\"%s\","
             "\"data\":\"%s\",\"momento_do_registro\":\"%s\",\"valor\":%s}}\n",
             evento, eid, hid, data, momento, valor);
}

static bool same_file(const hf_env *e, const char *uid, const char *name, const char *bytes,
                      size_t len) {
    size_t l;
    char *d = hf_read(e, uid, name, &l);
    bool same = d != NULL && l == len && memcmp(d, bytes, len) == 0;
    free(d);
    return same;
}

/* Conta linhas ('\n') do log. */
/* Registros vigentes dos dois hábitos (comparação barata para o laço de cortes). */
static char *entries_of(hf_env *e, const char *uid, const char *h1, const char *h2) {
    json_value *a = NULL, *b = NULL;
    habits_result r1 = habits_entries(e->h, uid, h1, NULL, NULL, &a);
    habits_result r2 = habits_entries(e->h, uid, h2, NULL, NULL, &b);
    char *ta = r1 == HABITS_OK ? hf_text(a) : NULL, *tb = r2 == HABITS_OK ? hf_text(b) : NULL;
    char *out = NULL;
    if (ta && tb) {
        out = malloc(strlen(ta) + strlen(tb) + 2);
        sprintf(out, "%s|%s", ta, tb);
    }
    free(ta);
    free(tb);
    json_free(a);
    json_free(b);
    return out;
}

static size_t log_lines(const hf_env *e, const char *uid) {
    size_t l, n = 0;
    char *d = hf_read(e, uid, "registros.log", &l);
    for (size_t i = 0; d && i < l; i++) n += d[i] == '\n';
    free(d);
    return n;
}

SUITE(habits_replay) {
    hf_env e;
    CHECK_INT_EQ(hf_open(&e), 0);
    char u[17], h[17], h2[17], e1[17], e2[17], e3[17];
    CHECK_INT_EQ(hf_new_user(&e, u), 0);
    CHECK_INT_EQ(hf_create(&e, u, "{\"nome\":\"D\",\"direcao\":\"criar\",\"tipo_medida\":\"duracao\"" FREQ "}", h),
                 HABITS_OK);
    CHECK_INT_EQ(hf_create(&e, u,
                           "{\"nome\":\"S\",\"direcao\":\"perder\",\"tipo_medida\":\"estruturado\","
                           "\"parametros\":{\"campos\":[{\"nome\":\"carga\",\"tipo\":\"numero\"}]}}",
                           h2),
                 HABITS_OK);

    /* Estado igual após reler add, edit, del e retroativos. */
    CHECK_INT_EQ(hf_add(&e, u, h, "{\"data\":\"2026-12-20\",\"valor\":10,\"nota\":\"x\"}", e1), HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, h, "{\"data\":\"2019-03-04\",\"valor\":20}", e2), HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, h2, "{\"data\":\"2026-12-18\",\"valor\":{\"itens\":[{\"nome\":\"a\",\"valores\":{\"carga\":1.5}}]}}", e3),
                 HABITS_OK);
    CHECK(hf_same_after_forget(&e, u));
    CHECK_INT_EQ(hf_entry_put(&e, u, e1, "{\"data\":\"2026-12-01\",\"valor\":11}"), HABITS_OK);
    CHECK(hf_same_after_forget(&e, u));
    CHECK_INT_EQ(habits_entry_delete(e.h, u, e2), HABITS_OK);
    CHECK(hf_same_after_forget(&e, u));
    CHECK_INT_EQ(hf_add(&e, u, h, "{\"data\":\"2026-12-21\",\"valor\":5}", NULL), HABITS_OK);
    CHECK(hf_same_after_forget(&e, u));
    CHECK_INT_EQ(log_lines(&e, u), 6);

    /* Última linha cortada em cada byte (SC-003): ignorada; o próximo append a descarta. */
    size_t full_len;
    char *full = hf_read(&e, u, "registros.log", &full_len);
    CHECK(full != NULL && full_len > 0 && full[full_len - 1] == '\n');
    size_t last = full_len - 1;
    while (last > 0 && full[last - 1] != '\n') last--;
    CHECK_INT_EQ(hf_write(&e, u, "registros.log", full, last), 0);
    habits_test_forget(e.h, u);
    char *prev = entries_of(&e, u, h, h2);
    CHECK(prev != NULL);
    for (size_t cut = last + 1; cut < full_len; cut++) {
        CHECK_INT_EQ(hf_write(&e, u, "registros.log", full, cut), 0);
        habits_test_forget(e.h, u);
        char *now = entries_of(&e, u, h, h2);
        if (now == NULL || prev == NULL || strcmp(now, prev) != 0) {
            fprintf(stderr, "  corte em %zu de %zu\n", cut, full_len);
            CHECK(false);
            free(now);
            break;
        }
        free(now);
        /* Novo append: a linha cortada some e o arquivo continua íntegro. */
        if (cut % 7 == 0 || cut + 1 == full_len || cut == last + 1) {
            char id[17];
            CHECK_INT_EQ(hf_add(&e, u, h, "{\"data\":\"2026-12-02\",\"valor\":3}", id), HABITS_OK);
            size_t l;
            char *d = hf_read(&e, u, "registros.log", &l);
            CHECK(d != NULL && l > last && memcmp(d, full, last) == 0 && d[l - 1] == '\n');
            CHECK_INT_EQ(log_lines(&e, u), 6);
            free(d);
        }
    }
    CHECK(hf_same_after_forget(&e, u));
    CHECK_INT_EQ(hf_write(&e, u, "registros.log", full, full_len), 0);
    habits_test_forget(e.h, u);
    free(prev);
    prev = hf_snapshot(&e, u);

    /* Cada inconsistência da tabela "Releitura" → entries_unreadable, com a linha no aviso, e o
     * arquivo intacto (também depois de tentar gravar). */
    char la[512], lb[512], lc[512];
    reg_line(la, sizeof la, "add", "e000000000000001", h, "2026-12-01", MOMENTO, "5");
    reg_line(lb, sizeof lb, "add", "e000000000000002", h, "2026-12-02", MOMENTO, "6");
    struct {
        char line[1100];
        int at; /* número da linha ruim */
        bool tail; /* seguida de uma linha válida */
    } casos[20];
    int nc = 0;
#define CASO(at_, tail_, ...)                                                                      \
    do {                                                                                           \
        snprintf(casos[nc].line, sizeof casos[nc].line, __VA_ARGS__);                              \
        casos[nc].at = (at_);                                                                      \
        casos[nc].tail = (tail_);                                                                  \
        nc++;                                                                                      \
    } while (0)
    CASO(2, true, "lixo no meio\n");
    CASO(2, true, "{\"v\":1,\"evento\":\"add\"\n");
    CASO(2, false, "{\"v\":2,\"evento\":\"del\",\"id\":\"e000000000000001\"}\n");
    CASO(2, false, "{\"evento\":\"del\",\"id\":\"e000000000000001\"}\n");
    CASO(2, false, "[1,2]\n");
    CASO(2, false, "{\"v\":1,\"evento\":\"apagar\",\"id\":\"e000000000000001\"}\n");
    CASO(2, false, "{\"v\":1,\"evento\":\"del\",\"id\":\"e0000000000000ff\"}\n");
    CASO(2, false, "{\"v\":1,\"evento\":\"del\"}\n");
    reg_line(lc, sizeof lc, "add", "e000000000000001", h, "2026-12-03", MOMENTO, "5");
    CASO(2, false, "%s", lc); /* add com ID já usado */
    reg_line(lc, sizeof lc, "edit", "e0000000000000ff", h, "2026-12-03", MOMENTO, "5");
    CASO(2, false, "%s", lc); /* edit sem registro */
    reg_line(lc, sizeof lc, "edit", "e000000000000001", h2, "2026-12-03", MOMENTO,
             "{\"itens\":[{\"nome\":\"a\",\"valores\":{}}]}");
    CASO(2, false, "%s", lc); /* edit muda habito_id */
    reg_line(lc, sizeof lc, "edit", "e000000000000001", h, "2026-12-03", "2026-12-20T12:00:00.001Z", "5");
    CASO(2, false, "%s", lc); /* edit muda momento */
    reg_line(lc, sizeof lc, "add", "e000000000000003", "0123456789abcdef", "2026-12-03", MOMENTO, "5");
    CASO(2, false, "%s", lc); /* hábito inexistente */
    reg_line(lc, sizeof lc, "add", "e000000000000003", h, "2026-13-03", MOMENTO, "5");
    CASO(2, false, "%s", lc); /* data inválida */
    reg_line(lc, sizeof lc, "add", "e000000000000003", h, "2026-12-03", "2026-12-20 12:00:00", "5");
    CASO(2, false, "%s", lc); /* momento inválido */
    reg_line(lc, sizeof lc, "add", "e000000000000003", h, "2026-12-03", MOMENTO, "0");
    CASO(2, false, "%s", lc); /* valor inválido */
    reg_line(lc, sizeof lc, "add", "E000000000000003", h, "2026-12-03", MOMENTO, "5");
    CASO(2, false, "%s", lc); /* id malformado */
    reg_line(lc, sizeof lc, "add", "e000000000000003", h, "2026-12-03", MOMENTO, "5");
    CASO(3, false, "%s%s", lc, lc); /* add repetido na linha seguinte */
    for (int i = 0; i < nc; i++) {
        char u2[17];
        CHECK_INT_EQ(hf_new_user(&e, u2), 0);
        size_t dl;
        char *doc = hf_read(&e, u, "habitos.json", &dl);
        CHECK_INT_EQ(hf_write(&e, u2, "habitos.json", doc, dl), 0);
        free(doc);
        char text[3072];
        int n = snprintf(text, sizeof text, "%s%s%s", la, casos[i].line, casos[i].tail ? lb : "");
        CHECK_INT_EQ(hf_write(&e, u2, "registros.log", text, (size_t)n), 0);
        size_t mark = hf_log_mark(&e);
        json_value *out = NULL;
        CHECK_INT_EQ(habits_entries(e.h, u2, h, NULL, NULL, &out), HABITS_ERR_ENTRIES_UNREADABLE);
        CHECK(out == NULL);
        char aviso[96];
        snprintf(aviso, sizeof aviso, "registros.log ilegível na linha %d", casos[i].at);
        const char *log = hf_log_since(&e, mark);
        if (strstr(log, aviso) == NULL) fprintf(stderr, "  caso %d: aviso: %s\n", i, log);
        CHECK(strstr(log, aviso) != NULL);
        CHECK(strstr(log, "ilegível") != NULL);
        CHECK_INT_EQ(hf_add(&e, u2, h, "{\"data\":\"2026-12-02\",\"valor\":3}", NULL),
                     HABITS_ERR_ENTRIES_UNREADABLE);
        CHECK_INT_EQ(habits_today(e.h, u2, hf_day("2026-12-20"), &out), HABITS_ERR_ENTRIES_UNREADABLE);
        CHECK(same_file(&e, u2, "registros.log", text, (size_t)n));
        /* A lista de hábitos não depende do log. */
        CHECK_INT_EQ(habits_list(e.h, u2, &out), HABITS_OK);
        json_free(out);
    }
#undef CASO

    /* Linha completa acima de 1 MiB (última) → entries_unreadable; arquivo intacto. */
    {
        char u2[17];
        CHECK_INT_EQ(hf_new_user(&e, u2), 0);
        size_t dl;
        char *doc = hf_read(&e, u, "habitos.json", &dl);
        CHECK_INT_EQ(hf_write(&e, u2, "habitos.json", doc, dl), 0);
        free(doc);
        size_t big = STORAGE_LOG_LINE_MAX + 100, la_len = strlen(la);
        char *text = malloc(la_len + big + 2);
        memcpy(text, la, la_len);
        int n = sprintf(text + la_len,
                        "{\"v\":1,\"evento\":\"add\",\"registro\":{\"id\":\"e000000000000009\","
                        "\"habito_id\":\"%s\",\"data\":\"2026-12-03\",\"momento_do_registro\":\"" MOMENTO
                        "\",\"valor\":5,\"nota\":\"",
                        h);
        size_t pos = la_len + (size_t)n;
        while (pos < la_len + big - 3) text[pos++] = 'n';
        memcpy(text + pos, "\"}}\n", 4);
        pos += 4;
        CHECK_INT_EQ(hf_write(&e, u2, "registros.log", text, pos), 0);
        json_value *out = NULL;
        CHECK_INT_EQ(habits_entries(e.h, u2, h, NULL, NULL, &out), HABITS_ERR_ENTRIES_UNREADABLE);
        CHECK_INT_EQ(hf_add(&e, u2, h, "{\"data\":\"2026-12-02\",\"valor\":3}", NULL),
                     HABITS_ERR_ENTRIES_UNREADABLE);
        CHECK(same_file(&e, u2, "registros.log", text, pos));
        free(text);
    }

    /* "v":2 na última linha: leituras e add recusados mesmo depois de carregado o estado. */
    {
        char u2[17], hh[17];
        CHECK_INT_EQ(hf_new_user(&e, u2), 0);
        CHECK_INT_EQ(hf_create(&e, u2, "{\"nome\":\"D\",\"direcao\":\"perder\",\"tipo_medida\":\"duracao\"}", hh),
                     HABITS_OK);
        CHECK_INT_EQ(hf_add(&e, u2, hh, "{\"data\":\"2026-12-02\",\"valor\":3}", NULL), HABITS_OK);
        CHECK_INT_EQ(hf_append(&e, u2, "registros.log", "{\"v\":2,\"evento\":\"x\"}\n"), 0);
        size_t l;
        char *text = hf_read(&e, u2, "registros.log", &l);
        /* Com o estado ainda em memória, o append encontra a linha v2 e recusa. */
        CHECK_INT_EQ(hf_add(&e, u2, hh, "{\"data\":\"2026-12-02\",\"valor\":3}", NULL),
                     HABITS_ERR_ENTRIES_UNREADABLE);
        json_value *out = NULL;
        CHECK_INT_EQ(habits_entries(e.h, u2, hh, NULL, NULL, &out), HABITS_ERR_ENTRIES_UNREADABLE);
        CHECK_INT_EQ(habits_calendar(e.h, u2, hh, hf_day("2026-12-01"), hf_day("2026-12-31"),
                                     hf_day("2026-12-31"), &out),
                     HABITS_ERR_ENTRIES_UNREADABLE);
        CHECK(same_file(&e, u2, "registros.log", text, l));
        free(text);
    }

    /* Data futura no log é aceita na releitura (relógio atrasado não torna o histórico ilegível). */
    {
        char u2[17];
        CHECK_INT_EQ(hf_new_user(&e, u2), 0);
        size_t dl;
        char *doc = hf_read(&e, u, "habitos.json", &dl);
        CHECK_INT_EQ(hf_write(&e, u2, "habitos.json", doc, dl), 0);
        free(doc);
        reg_line(lc, sizeof lc, "add", "e000000000000007", h, "2099-01-01", MOMENTO, "5");
        CHECK_INT_EQ(hf_write(&e, u2, "registros.log", lc, strlen(lc)), 0);
        json_value *out = NULL;
        CHECK_INT_EQ(habits_entries(e.h, u2, h, NULL, NULL, &out), HABITS_OK);
        CHECK_INT_EQ(json_array_len(json_object_get(out, "registros")), 1);
        json_free(out);
    }

    /* Falha injetada no append → internal; registro ausente antes e depois de reler; arquivo
     * igual ao anterior. */
    static const storage_stage st[] = {STORAGE_STAGE_WRITE, STORAGE_STAGE_FSYNC};
    for (int i = 0; i < 2; i++) {
        size_t l0;
        char *before_log = hf_read(&e, u, "registros.log", &l0);
        char *before = hf_snapshot(&e, u);
        storage_test_fail_append(st[i], EIO);
        CHECK_INT_EQ(hf_add(&e, u, h, "{\"data\":\"2026-12-02\",\"valor\":3}", NULL), HABITS_ERR_INTERNAL);
        char *now = hf_snapshot(&e, u);
        CHECK_STR_EQ(now, before);
        free(now);
        storage_test_fail_append(st[i], EIO);
        CHECK_INT_EQ(hf_entry_put(&e, u, e1, "{\"data\":\"2026-12-02\",\"valor\":3}"), HABITS_ERR_INTERNAL);
        storage_test_fail_append(st[i], EIO);
        CHECK_INT_EQ(habits_entry_delete(e.h, u, e1), HABITS_ERR_INTERNAL);
        CHECK(same_file(&e, u, "registros.log", before_log, l0));
        habits_test_forget(e.h, u);
        now = hf_snapshot(&e, u);
        CHECK_STR_EQ(now, before);
        free(now);
        free(before);
        free(before_log);
    }
    storage_test_fail_append(STORAGE_STAGE_NONE, 0);
    CHECK_INT_EQ(habits_entry_delete(e.h, u, e1), HABITS_OK);
    CHECK(hf_same_after_forget(&e, u));

    free(prev);
    free(full);
    hf_close(&e);
}

/* ------------------------------------------------------------------------------------ */
/* habits_random                                                                         */

static uint64_t rnd_state = 0x9e3779b97f4a7c15ull;

static uint64_t rnd(void) {
    uint64_t x = rnd_state;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    return rnd_state = x;
}

static int rnd_in(int lo, int hi) { return lo + (int)(rnd() % (uint64_t)(hi - lo + 1)); }

static const char *const TIPOS[5] = {"feito", "quantidade", "duracao", "escala", "estruturado"};

/* Definição aleatória de um hábito do tipo t (válida; arquivado só se put). */
static void random_def(char *buf, size_t cap, int t, bool put, const char *unidade) {
    static const char *const params[5] = {
        "{}", NULL, "{}", "{\"min\":0,\"max\":10}",
        "{\"campos\":[{\"nome\":\"carga\",\"tipo\":\"numero\",\"unidade\":\"kg\"},"
        "{\"nome\":\"reps\",\"tipo\":\"numero\"},{\"nome\":\"obs\",\"tipo\":\"texto\"}]}",
    };
    char p[256];
    if (t == 1) snprintf(p, sizeof p, "{\"unidade\":\"%s\"}", unidade);
    else snprintf(p, sizeof p, "%s", params[t]);
    bool perder = rnd() % 3 == 0;
    static const char *const freqs[] = {
        "{\"tipo\":\"diaria\"}", "{\"tipo\":\"livre\"}", "{\"tipo\":\"dias_fixos\",\"dias\":[2,4,6]}",
        "{\"tipo\":\"x_por_semana\",\"vezes\":3}", "{\"tipo\":\"x_por_mes\",\"vezes\":10}"};
    char freq[96] = "";
    if (!perder) snprintf(freq, sizeof freq, ",\"frequencia\":%s", freqs[rnd() % 5]);
    char meta[96] = "";
    if (rnd() % 2) {
        static const char *const per[] = {"dia", "semana", "mes"};
        snprintf(meta, sizeof meta, ",\"meta\":{\"valor\":%d,\"periodo\":\"%s\"}", rnd_in(1, 9), per[rnd() % 3]);
    }
    char arq[32] = "";
    if (put) snprintf(arq, sizeof arq, ",\"arquivado\":%s", rnd() % 8 == 0 ? "true" : "false");
    snprintf(buf, cap,
             "{\"nome\":\"h%d\",\"direcao\":\"%s\",\"tipo_medida\":\"%s\",\"parametros\":%s%s%s%s}",
             rnd_in(0, 99), perder ? "perder" : "criar", TIPOS[t], p, freq, meta, arq);
}

/* Valor aleatório (às vezes inválido) para o tipo t. */
static void random_value(char *buf, size_t cap, int t) {
    if (rnd() % 20 == 0) {
        snprintf(buf, cap, "-1");
        return;
    }
    switch (t) {
    case 0: snprintf(buf, cap, "true"); break;
    case 1: snprintf(buf, cap, "%d.%03d", rnd_in(0, 50), rnd_in(1, 999)); break;
    case 2: snprintf(buf, cap, "%d", rnd_in(1, 1440)); break;
    case 3: snprintf(buf, cap, "%d", rnd_in(0, 10)); break;
    default: {
        int n = rnd_in(1, 3);
        size_t k = (size_t)snprintf(buf, cap, "{\"itens\":[");
        for (int i = 0; i < n; i++)
            k += (size_t)snprintf(buf + k, cap - k, "%s{\"nome\":\"%s\",\"valores\":{\"carga\":%d.5,\"reps\":%d}}",
                                  i ? "," : "", rnd() % 2 ? "Supino" : "Remada", rnd_in(0, 200), rnd_in(1, 20));
        snprintf(buf + k, cap - k, "]}");
    }
    }
}

SUITE(habits_random) {
    hf_env e;
    CHECK_INT_EQ(hf_open(&e), 0);
    char u[17];
    CHECK_INT_EQ(hf_new_user(&e, u), 0);
    rnd_state = 0x9e3779b97f4a7c15ull;
    enum { MAXH = 12, MAXE = 4096, OPS = 2000, EVERY = 200 };
    char hids[MAXH][17], units[MAXH][8];
    int tipo[MAXH], nh = 0;
    static char eids[MAXE][17];
    static int ehab[MAXE];
    int ne = 0, checks = 0, mismatches = 0, failures = 0, counts[6] = {0};
    for (int op = 0; op < OPS; op++) {
        int k = (int)(rnd() % 100);
        char body[1024], val[512];
        habits_result r = HABITS_OK;
        bool ok;
        if (nh == 0 || (k < 4 && nh < MAXH)) {
            int t = (int)(rnd() % 5);
            snprintf(units[nh], sizeof units[nh], "%s", rnd() % 2 ? "ml" : "l");
            random_def(body, sizeof body, t, false, units[nh]);
            r = hf_create(&e, u, body, hids[nh]);
            ok = r == HABITS_OK;
            if (ok) tipo[nh++] = t;
            counts[0]++;
        } else if (k < 8) { /* PUT, às vezes violando o travamento */
            int i = (int)(rnd() % (unsigned)nh), t = tipo[i];
            if (rnd() % 4 == 0) t = (int)(rnd() % 5);
            char uni[8];
            snprintf(uni, sizeof uni, "%s", rnd() % 3 == 0 ? "cl" : units[i]);
            random_def(body, sizeof body, t, true, uni);
            r = hf_update(&e, u, hids[i], body, NULL);
            ok = r == HABITS_OK || r == HABITS_ERR_HABIT_LOCKED;
            if (r == HABITS_OK) {
                tipo[i] = t;
                snprintf(units[i], sizeof units[i], "%s", uni);
            }
            counts[1]++;
        } else if (k < 10) {
            json_value *out = NULL;
            r = habits_archive(e.h, u, hids[rnd() % (unsigned)nh], &out);
            json_free(out);
            ok = r == HABITS_OK;
            counts[2]++;
        } else if (k < 70 || ne == 0) {
            int i = (int)(rnd() % (unsigned)nh), mes = rnd_in(10, 12);
            random_value(val, sizeof val, tipo[i]);
            snprintf(body, sizeof body, "{\"data\":\"2026-%02d-%02d\",\"valor\":%s%s}", mes,
                     rnd_in(1, mes == 12 ? 21 : 28), val, rnd() % 5 == 0 ? ",\"nota\":\"n\"" : "");
            char id[17];
            r = hf_add(&e, u, hids[i], body, id);
            ok = r == HABITS_OK || r == HABITS_ERR_INVALID_VALUE || r == HABITS_ERR_HABIT_ARCHIVED;
            if (r == HABITS_OK && ne < MAXE) {
                memcpy(eids[ne], id, 17);
                ehab[ne++] = i;
            }
            counts[3]++;
        } else if (k < 85) { /* edit: valor conforme o tipo do hábito do registro */
            int j = (int)(rnd() % (unsigned)ne);
            random_value(val, sizeof val, tipo[ehab[j]]);
            snprintf(body, sizeof body, "{\"data\":\"2026-12-%02d\",\"valor\":%s}", rnd_in(1, 21), val);
            r = hf_entry_put(&e, u, eids[j], body);
            ok = r == HABITS_OK || r == HABITS_ERR_ENTRY_DELETED || r == HABITS_ERR_INVALID_VALUE;
            counts[4]++;
        } else {
            r = habits_entry_delete(e.h, u, eids[rnd() % (unsigned)ne]);
            ok = r == HABITS_OK || r == HABITS_ERR_ENTRY_DELETED;
            counts[5]++;
        }
        if (!ok) {
            if (failures < 5) fprintf(stderr, "  op %d (k=%d): %s\n", op, k, habits_result_code(r));
            failures++;
        }
        if (op % EVERY == EVERY - 1) {
            checks++;
            mismatches += !hf_same_after_forget(&e, u);
        }
    }
    CHECK_INT_EQ(failures, 0);
    CHECK_INT_EQ(mismatches, 0);
    CHECK_INT_EQ(checks, OPS / EVERY);
    CHECK(ne > 400); /* adds em hábitos arquivados são recusados */
    for (int i = 0; i < 6; i++) CHECK(counts[i] > 10);
    hf_close(&e);
}
