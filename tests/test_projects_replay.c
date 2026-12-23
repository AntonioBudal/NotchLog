/*
 * test_projects_replay.c — releitura de tarefas.log: tipos de evento, sequência aleatória comparada
 * memória × disco e cauda truncada (tasks_replay); logs danificados, de versão futura e falhas de disco
 * (tasks_damage).
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "harness.h"
#include "projects_fixture.h"

#define B pf_task_body
#define LOG "tarefas.log"

/* Tipo do último evento do log ("" se vazio), em buffer estático. */
static const char *last_event(const hf_env *e, const char *uid) {
    static char kind[32];
    size_t l = 0;
    char *d = hf_read(e, uid, LOG, &l);
    kind[0] = '\0';
    if (d != NULL && l > 1) {
        size_t a = l - 1;
        while (a > 0 && d[a - 1] != '\n') a--;
        json_value *v = json_parse(d + a, l - a, NULL, NULL);
        const char *k = json_string(json_object_get(v, "evento"), NULL);
        snprintf(kind, sizeof kind, "%s", k ? k : "?");
        json_free(v);
    }
    free(d);
    return kind;
}

/* PUT que precisa gravar exatamente um evento do tipo dado. */
static void put_kind(hf_env *e, const char *uid, const char *tid, const char *body,
                     const char *kind) {
    size_t n = pf_log_lines(e, uid);
    CHECK_INT_EQ(pf_task_put(e, uid, tid, body, NULL), PROJECTS_OK);
    CHECK_INT_EQ(pf_log_lines(e, uid), n + 1);
    CHECK_STR_EQ(last_event(e, uid), kind);
}

static uint32_t rnd(uint32_t *s) {
    *s ^= *s << 13;
    *s ^= *s >> 17;
    *s ^= *s << 5;
    return *s;
}

SUITE(tasks_replay) {
    hf_env e;
    CHECK_INT_EQ(hf_open(&e), 0);
    char u[17], p[17], q[17], t[17], t2[17];
    CHECK_INT_EQ(hf_new_user(&e, u), 0);
    pf_new_project(&e, u, p);
    pf_new_project(&e, u, q);

    /* Os seis tipos, um evento por mudança. */
    pf_new_task(&e, u, p, NULL, "2026-12-10", t);
    CHECK_STR_EQ(last_event(&e, u), "criar");
    put_kind(&e, u, t, B("T2", p, NULL, "aberta", "2026-12-10"), "editar");
    put_kind(&e, u, t, B("T2", p, "2026-12-24", "aberta", "2026-12-10"), "editar");
    put_kind(&e, u, t, B("T2", p, "2026-12-24", "concluida", "2026-12-11"), "concluir");
    put_kind(&e, u, t, B("T2", p, "2026-12-24", "aberta", "2026-12-12"), "reabrir");
    put_kind(&e, u, t, B("T2", q, "2026-12-24", "aberta", "2026-12-13"), "mover");
    put_kind(&e, u, t, B("T2", NULL, "2026-12-24", "aberta", "2026-12-13"), "mover");
    put_kind(&e, u, t, B("T2", NULL, "2026-12-24", "descartada", "2026-12-14"), "descartar");
    put_kind(&e, u, t, B("T2", NULL, "2026-12-24", "concluida", "2026-12-14"), "concluir");
    put_kind(&e, u, t, B("T2", NULL, "2026-12-24", "descartada", "2026-12-14"), "descartar");
    /* Mudanças combinadas: status > projeto > título ou data. */
    put_kind(&e, u, t, B("T3", p, NULL, "aberta", "2026-12-15"), "reabrir");
    put_kind(&e, u, t, B("T4", q, "2026-12-30", "aberta", "2026-12-15"), "mover");
    put_kind(&e, u, t, B("T5", NULL, NULL, "concluida", "2026-12-15"), "concluir");
    put_kind(&e, u, t, B("T6", q, "2026-12-30", "descartada", "2026-12-16"), "descartar");
    CHECK(pf_same_after_forget(&e, u));

    /* PUT sem mudança: nenhuma linha. */
    size_t n = pf_log_lines(&e, u);
    CHECK_INT_EQ(pf_task_put(&e, u, t, B("T6", q, "2026-12-30", "descartada", "2026-12-16"), NULL), PROJECTS_OK);
    CHECK_INT_EQ(pf_log_lines(&e, u), n);

    /* Última linha cortada em cada byte (SC-003): tudo antes vale; o próximo append a descarta. */
    pf_new_task(&e, u, p, "2026-12-22", "2026-12-20", t2);
    size_t full_len;
    char *full = hf_read(&e, u, LOG, &full_len);
    CHECK(full != NULL && full_len > 0 && full[full_len - 1] == '\n');
    size_t last = full_len - 1;
    while (last > 0 && full[last - 1] != '\n') last--;
    CHECK_INT_EQ(hf_write(&e, u, LOG, full, last), 0);
    projects_test_forget(e.p, u);
    char *prev = pf_snapshot(&e, u);
    for (size_t cut = last + 1; cut < full_len; cut++) {
        CHECK_INT_EQ(hf_write(&e, u, LOG, full, cut), 0);
        projects_test_forget(e.p, u);
        size_t mark = hf_log_mark(&e);
        char *now = pf_snapshot(&e, u);
        bool same = now != NULL && prev != NULL && strcmp(now, prev) == 0;
        if (!same) fprintf(stderr, "  corte em %zu de %zu\n", cut, full_len);
        CHECK(same);
        CHECK(strstr(hf_log_since(&e, mark), LOG) != NULL); /* aviso */
        free(now);
        if (!same) break;
        if (cut % 29 == 0 || cut + 1 == full_len || cut == last + 1) {
            CHECK_INT_EQ(pf_task(&e, u, B("nova", NULL, NULL, NULL, "2026-12-20"), NULL, NULL), PROJECTS_OK);
            size_t l;
            char *d = hf_read(&e, u, LOG, &l);
            CHECK(d != NULL && l > last && memcmp(d, full, last) == 0 && d[l - 1] == '\n');
            CHECK_INT_EQ(pf_log_lines(&e, u), n + 1);
            free(d);
            CHECK(pf_same_after_forget(&e, u));
        }
    }
    free(prev);
    free(full);

    /* Sequência aleatória com semente fixa: memória = disco em vários pontos. */
    CHECK_INT_EQ(hf_new_user(&e, u), 0);
    char ps[4][17], ts[40][17];
    for (int i = 0; i < 4; i++) pf_new_project(&e, u, ps[i]);
    uint32_t seed = 20261222;
    int nt = 0, ok = 0, datas = 0, outros = 0, difs = 0;
    static const char *const sts[] = {"aberta", "concluida", "descartada"};
    for (int op = 1; op <= 600; op++) {
        char data[32], prevd[32], titulo[32];
        snprintf(data, sizeof data, "2026-12-%02u", 1 + (unsigned)op / 40 + rnd(&seed) % 6);
        snprintf(prevd, sizeof prevd, "2026-12-%02u", 1 + rnd(&seed) % 31);
        snprintf(titulo, sizeof titulo, "t%u", rnd(&seed) % 3);
        const char *pid = rnd(&seed) % 4 ? ps[rnd(&seed) % 4] : NULL;
        const char *pd = rnd(&seed) % 3 ? prevd : NULL;
        projects_result r;
        if (nt == 0 || (nt < 40 && rnd(&seed) % 8 == 0)) {
            r = pf_task(&e, u, B(titulo, pid, pd, NULL, data), ts[nt], NULL);
            nt += r == PROJECTS_OK;
        } else {
            r = pf_task_put(&e, u, ts[rnd(&seed) % (unsigned)nt],
                            B(titulo, pid, pd, sts[rnd(&seed) % 3], data), NULL);
        }
        if (r == PROJECTS_OK) ok++;
        else if (r == PROJECTS_ERR_INVALID_DATE) datas++;
        else outros++;
        if (op % 60 == 0) difs += !pf_same_after_forget(&e, u);
    }
    CHECK_INT_EQ(nt, 40);
    CHECK(ok > 200 && datas > 20);
    CHECK_INT_EQ(outros, 0);
    CHECK_INT_EQ(difs, 0);
    hf_close(&e);
}

#define T1 "1111111111111111"
#define T2 "2222222222222222"
#define P1 "0000000000000001"
#define M1 "2026-12-10T12:00:00.000Z"
#define M2 "2026-12-12T12:00:00.000Z"
#define M3 "2026-12-13T12:00:00.000Z"

/* Com este log, toda operação que depende de tarefas dá 500, com aviso (linha e motivo, sem o
 * título), projetos continuam listáveis e o arquivo não muda em nenhum byte. */
static void expect_damaged(hf_env *e, const char *uid, const char *log, size_t len, size_t linha,
                           const char *why) {
    CHECK_INT_EQ(hf_write(e, uid, LOG, log, len), 0);
    projects_test_forget(e->p, uid);
    size_t mark = hf_log_mark(e);
    char *t = pf_tasks_text(e, uid, NULL);
    char onde[48];
    snprintf(onde, sizeof onde, "tarefas.log ilegível na linha %zu: ", linha);
    const char *aviso = hf_log_since(e, mark);
    bool ok = t != NULL && strcmp(t, "tasks_unreadable") == 0 && strstr(aviso, onde) != NULL &&
              strstr(aviso, why) != NULL && strstr(aviso, "SEGREDO") == NULL;
    if (!ok) fprintf(stderr, "  esperado \"%s\" na linha %zu; %s; aviso: %s\n", why, linha, t, aviso);
    CHECK(ok);
    free(t);
    CHECK_INT_EQ(pf_task(e, uid, B("n", NULL, NULL, NULL, "2026-12-20"), NULL, NULL), PROJECTS_ERR_TASKS_UNREADABLE);
    CHECK_INT_EQ(pf_task_put(e, uid, T1, B("n", NULL, NULL, "aberta", "2026-12-20"), NULL), PROJECTS_ERR_TASKS_UNREADABLE);
    char *r[] = {pf_today_text(e, uid, "2026-12-20"), pf_history_text(e, uid, P1, "2026-12-20"),
                 pf_get_text(e, uid, P1)};
    for (int i = 0; i < 3; i++) {
        CHECK_STR_EQ(r[i], "tasks_unreadable");
        free(r[i]);
    }
    t = pf_list_text(e, uid);
    CHECK(t != NULL && strncmp(t, "{\"v\":1,\"projetos\":[{", 20) == 0);
    free(t);
    CHECK(pf_file_is(e, uid, LOG, log, len));
}

SUITE(tasks_damage) {
    hf_env e;
    CHECK_INT_EQ(hf_open(&e), 0);
    char u[17], l1[512], l2[512], bad[1024], bom[512], log[4096];
    CHECK_INT_EQ(hf_new_user(&e, u), 0);
    CHECK_INT_EQ(pf_seed_projects(&e, u, 1, 1), 0);
    pf_event(l1, sizeof l1, "criar", M1, T1, "SEGREDO", NULL, "aberta", M1, "2026-12-10", NULL, NULL, NULL);
    pf_event(l2, sizeof l2, "concluir", M2, T1, "SEGREDO", NULL, "concluida", M1, "2026-12-12", M2, NULL, NULL);
    pf_event(bom, sizeof bom, "criar", M3, T2, "SEGREDO", P1, "aberta", M3, "2026-12-13", NULL, NULL, NULL);

    /* O prefixo, sozinho, é íntegro. */
    snprintf(log, sizeof log, "%s%s%s", l1, l2, bom);
    CHECK_INT_EQ(hf_write(&e, u, LOG, log, strlen(log)), 0);
    char *t = pf_tasks_text(&e, u, NULL);
    CHECK(t != NULL && strstr(t, T1) != NULL && strstr(t, T2) != NULL);
    free(t);

    /* US6.3: versão futura no início, no meio e no fim. */
#define V2 "{\"v\":2,\"evento\":\"SEGREDO\"}\n"
    snprintf(log, sizeof log, V2 "%s%s", l1, l2);
    expect_damaged(&e, u, log, strlen(log), 1, "");
    snprintf(log, sizeof log, "%s" V2 "%s", l1, l2);
    expect_damaged(&e, u, log, strlen(log), 2, "");
    snprintf(log, sizeof log, "%s%s" V2, l1, l2);
    expect_damaged(&e, u, log, strlen(log), 3, "");
    /* JSON inválido no meio (no fim seria uma cauda truncada). */
    snprintf(log, sizeof log, "%s{\"v\":1,\"eve\n%s", l1, l2);
    expect_damaged(&e, u, log, strlen(log), 2, "");
    /* Linha acima de 1 MiB. */
    {
        size_t n = strlen(l1), gordura = STORAGE_LOG_LINE_MAX + 16;
        char *big = malloc(n + gordura + 64);
        memcpy(big, l1, n);
        size_t m = n + (size_t)sprintf(big + n, "{\"v\":1,\"x\":\"");
        memset(big + m, 'x', gordura);
        m += gordura;
        m += (size_t)sprintf(big + m, "\"}\n");
        expect_damaged(&e, u, big, m, 2, "");
        free(big);
    }

    /* Tabela "Releitura": cada linha ruim como última e no meio. T1 está concluída (12-12). */
    static const struct {
        const char *evento, *momento, *tid, *titulo, *pid, *status, *criada, *data, *concl, *desc, *prev;
        const char *why;
    } casos[] = {
        {"criar", M3, T1, "a", NULL, "aberta", M3, "2026-12-13", NULL, NULL, NULL, "ID já usado"},
        {"editar", M3, T2, "a", NULL, "aberta", M1, "2026-12-13", NULL, NULL, NULL, "tarefa desconhecida"},
        {"apagar", M3, T1, "a", NULL, "aberta", M1, "2026-12-13", NULL, NULL, NULL, "evento desconhecido"},
        {"", M3, T1, "a", NULL, "aberta", M1, "2026-12-13", NULL, NULL, NULL, "evento desconhecido"},
        /* evento ≠ derivado, inclusive sem mudança alguma. */
        {"mover", M3, T1, "a", NULL, "concluida", M1, "2026-12-13", M2, NULL, NULL, "evento não corresponde"},
        {"editar", M3, T1, "SEGREDO", P1, "concluida", M1, "2026-12-13", M2, NULL, NULL, "evento não corresponde"},
        {"editar", M3, T1, "SEGREDO", NULL, "concluida", M1, "2026-12-13", M2, NULL, NULL, "evento não corresponde"},
        {"descartar", M3, T1, "SEGREDO", NULL, "aberta", M1, "2026-12-13", NULL, NULL, NULL, "evento não corresponde"},
        /* criada_em. */
        {"editar", M3, T1, "a", NULL, "concluida", M2, "2026-12-13", M2, NULL, NULL, "criada_em"},
        {"criar", M3, T2, "a", NULL, "aberta", M2, "2026-12-13", NULL, NULL, NULL, "criada_em"},
        /* Criação já concluída. */
        {"criar", M3, T2, "a", NULL, "concluida", M3, "2026-12-13", M3, NULL, NULL, "criada com status"},
        /* Marcas incoerentes com o status ou mudadas sem mudança de status. */
        {"editar", M3, T1, "a", NULL, "concluida", M1, "2026-12-13", NULL, NULL, NULL, "marcas de tempo"},
        {"reabrir", M3, T1, "a", NULL, "aberta", M1, "2026-12-13", M2, NULL, NULL, "marcas de tempo"},
        {"reabrir", M3, T1, "a", NULL, "aberta", M1, "2026-12-13", NULL, M3, NULL, "marcas de tempo"},
        {"descartar", M3, T1, "a", NULL, "descartada", M1, "2026-12-13", M2, M3, NULL, "marcas de tempo"},
        {"descartar", M3, T1, "a", NULL, "descartada", M1, "2026-12-13", NULL, NULL, NULL, "marcas de tempo"},
        {"editar", M3, T1, "a", NULL, "concluida", M1, "2026-12-13", M3, NULL, NULL, "marcas de tempo"},
        /* Transição fora de ordem. */
        {"reabrir", M3, T1, "a", NULL, "aberta", M1, "2026-12-11", NULL, NULL, NULL, "fora de ordem"},
        {"mover", M3, T1, "SEGREDO", P1, "concluida", M1, "2026-12-11", M2, NULL, NULL, "fora de ordem"},
        /* Projeto e campos. */
        {"mover", M3, T1, "a", "ffffffffffffffff", "concluida", M1, "2026-12-13", M2, NULL, NULL, "projeto inexistente"},
        {"editar", M3, T1, "", NULL, "concluida", M1, "2026-12-13", M2, NULL, NULL, "titulo"},
        {"editar", M3, T1, "a", NULL, "feita", M1, "2026-12-13", M2, NULL, NULL, "status"},
        {"editar", M3, T1, "a", NULL, "concluida", M1, "2026-13-13", M2, NULL, NULL, "data_evento"},
        {"editar", M3, T1, "a", NULL, "concluida", M1, "2026-12-13", M2, NULL, "amanhã", "data_prevista"},
        {"editar", M3, T1, "a", NULL, "concluida", M1, "2026-12-13", "ontem", NULL, NULL, "marca de tempo"},
        {"editar", "ontem", T1, "a", NULL, "concluida", M1, "2026-12-13", M2, NULL, NULL, "momento_do_registro"},
        {"editar", M3, "T1", "a", NULL, "concluida", M1, "2026-12-13", M2, NULL, NULL, "id da tarefa"},
    };
    for (size_t i = 0; i < sizeof casos / sizeof casos[0]; i++) {
        pf_event(bad, sizeof bad, casos[i].evento, casos[i].momento, casos[i].tid, casos[i].titulo,
                 casos[i].pid, casos[i].status, casos[i].criada, casos[i].data, casos[i].concl,
                 casos[i].desc, casos[i].prev);
        snprintf(log, sizeof log, "%s%s%s", l1, l2, bad);
        expect_damaged(&e, u, log, strlen(log), 3, casos[i].why);
        snprintf(log, sizeof log, "%s%s%s%s", l1, l2, bad, bom);
        expect_damaged(&e, u, log, strlen(log), 3, casos[i].why);
    }
    /* Chaves ausentes: cada campo do snapshot e do evento. */
    json_value *ev = hf_parse(bom);
    const json_value *snap = json_object_get(ev, "tarefa");
    for (size_t k = 0; k < json_object_len(snap); k++) {
        json_value *menos = json_new_object();
        for (size_t i = 0; i < json_object_len(snap); i++)
            if (i != k)
                json_object_put(&menos, json_object_key_at(snap, i, NULL), json_clone(json_object_value_at(snap, i)));
        char *ms = hf_text(menos);
        snprintf(log, sizeof log, "%s{\"v\":1,\"evento\":\"criar\",\"momento_do_registro\":\"" M3 "\",\"tarefa\":%s}\n", l1, ms);
        expect_damaged(&e, u, log, strlen(log), 2, "");
        free(ms);
        json_free(menos);
    }
    json_free(ev);
    snprintf(log, sizeof log, "%s{\"v\":1,\"evento\":\"criar\",\"momento_do_registro\":\"" M3 "\"}\n", l1);
    expect_damaged(&e, u, log, strlen(log), 2, "");
    snprintf(log, sizeof log, "%s{\"v\":1}\n", l1);
    expect_damaged(&e, u, log, strlen(log), 2, "evento");

    /* Não é dano: data de evento futura e edição com data anterior à transição. */
    pf_event(bad, sizeof bad, "editar", M3, T1, "a", NULL, "concluida", M1, "2026-12-01", M2, NULL, NULL);
    snprintf(log, sizeof log, "%s%s%s", l1, l2, bad);
    pf_event(bad, sizeof bad, "reabrir", M3, T1, "a", NULL, "aberta", M1, "2999-01-01", NULL, NULL, NULL);
    strcat(log, bad);
    CHECK_INT_EQ(hf_write(&e, u, LOG, log, strlen(log)), 0);
    projects_test_forget(e.p, u);
    t = pf_task_text(&e, u, T1);
    CHECK(t != NULL && strstr(t, "2999-01-01") != NULL);
    free(t);

    /* Falhas de escrita e de fsync: nada muda em memória nem no arquivo. */
    char u2[17], tk[17];
    CHECK_INT_EQ(hf_new_user(&e, u2), 0);
    pf_new_task(&e, u2, NULL, "2026-12-20", "2026-12-20", tk);
    size_t len;
    char *bytes = hf_read(&e, u2, LOG, &len), *foto = pf_snapshot(&e, u2);
    const storage_stage etapas[] = {STORAGE_STAGE_WRITE, STORAGE_STAGE_FSYNC};
    for (int i = 0; i < 2; i++) {
        storage_test_fail_append(etapas[i], ENOSPC);
        CHECK_INT_EQ(pf_task(&e, u2, B("n", NULL, NULL, NULL, "2026-12-20"), NULL, NULL), PROJECTS_ERR_INTERNAL);
        storage_test_fail_append(etapas[i], EIO);
        CHECK_INT_EQ(pf_task_put(&e, u2, tk, B("T", NULL, NULL, "concluida", "2026-12-20"), NULL), PROJECTS_ERR_INTERNAL);
        char *agora = pf_snapshot(&e, u2);
        CHECK_STR_EQ(agora, foto);
        free(agora);
        CHECK(pf_file_is(&e, u2, LOG, bytes, len));
    }
    storage_test_fail_append(STORAGE_STAGE_NONE, 0);
    CHECK_INT_EQ(pf_task_put(&e, u2, tk, B("T", NULL, NULL, "concluida", "2026-12-20"), NULL), PROJECTS_OK);
    CHECK(pf_same_after_forget(&e, u2));
    free(bytes);
    free(foto);
    hf_close(&e);
}
