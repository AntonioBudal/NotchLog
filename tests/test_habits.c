/*
 * test_habits.c — domínio de hábitos sem HTTP: cadastro (habits_crud), registros
 * (habits_entries) e travamento após o primeiro registro (habits_locked).
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "habits_fixture.h"
#include "harness.h"

#define FREQ ",\"frequencia\":{\"tipo\":\"diaria\"}"

/* Chama f(e.h, …) e confere resultado e campo; a resposta deve ser NULL em erro. */
#define EXPECT_CREATE(uid, body, want, campo_)                                            \
    do {                                                                                  \
        json_value *b_ = hf_parse(body), *o_ = NULL;                                      \
        habits_error er_ = {{0}};                                                         \
        CHECK_INT_EQ(habits_create(e.h, uid, b_, &o_, &er_), want);                       \
        CHECK_STR_EQ(er_.campo, campo_);                                                  \
        CHECK((want) == HABITS_OK || o_ == NULL);                                         \
        json_free(b_);                                                                    \
        json_free(o_);                                                                    \
    } while (0)

#define EXPECT_UPDATE(uid, hid, body, want, campo_)                                       \
    do {                                                                                  \
        habits_error er_ = {{0}};                                                         \
        CHECK_INT_EQ(hf_update(&e, uid, hid, body, &er_), want);                          \
        CHECK_STR_EQ(er_.campo, campo_);                                                  \
    } while (0)

#define EXPECT_ADD(uid, hid, body, want, campo_)                                          \
    do {                                                                                  \
        json_value *b_ = hf_parse(body), *o_ = NULL;                                      \
        habits_error er_ = {{0}};                                                         \
        CHECK_INT_EQ(habits_entry_add(e.h, uid, hid, b_, &o_, &er_), want);               \
        CHECK_STR_EQ(er_.campo, campo_);                                                  \
        json_free(b_);                                                                    \
        json_free(o_);                                                                    \
    } while (0)

/* Texto de uma resposta de habits_get (NULL em erro). */
static char *get_text(hf_env *e, const char *uid, const char *hid) {
    json_value *out = NULL;
    if (habits_get(e->h, uid, hid, &out) != HABITS_OK) return NULL;
    char *t = hf_text(out);
    json_free(out);
    return t;
}

/* Cria e devolve o texto do hábito criado (sem o id, que é aleatório). */
static char *create_text(hf_env *e, const char *uid, const char *body) {
    json_value *b = hf_parse(body), *out = NULL;
    habits_result r = habits_create(e->h, uid, b, &out, NULL);
    json_free(b);
    if (r != HABITS_OK) {
        json_free(out);
        return NULL;
    }
    json_value *hb = json_object_get(out, "habito");
    json_value *clean = json_new_object();
    for (size_t i = 0; i < json_object_len(hb); i++) {
        size_t kl;
        const char *k = json_object_key_at(hb, i, &kl);
        if (strcmp(k, "id") != 0) json_object_put(&clean, k, json_clone(json_object_value_at(hb, i)));
    }
    char *t = hf_text(clean);
    json_free(clean);
    json_free(out);
    return t;
}

static void check_create(hf_env *ep, const char *uid, const char *body, const char *want) {
    char *t = create_text(ep, uid, body);
    CHECK_STR_EQ(t, want);
    free(t);
}

/* Documento habitos.json com n hábitos copiados de `modelo` (texto sem "id"), IDs 1..n. */
static char *seed_doc(const char *modelo, size_t n, size_t *len) {
    json_value *hs = json_new_array();
    for (size_t i = 0; i < n; i++) {
        json_value *h = hf_parse(modelo);
        char id[17];
        snprintf(id, sizeof id, "%016zx", i + 1);
        json_object_put(&h, "id", json_new_string(id, 16));
        json_array_put(&hs, h);
    }
    json_value *doc = json_new_object();
    json_object_put(&doc, "v", json_new_number(1));
    json_object_put(&doc, "habitos", hs);
    char *t = json_serialize(doc, len);
    json_free(doc);
    return t;
}

/* projetos.json com o projeto a1b2c3d4e5f60718, citado por alguns hábitos. */
static void seed_project(const hf_env *e, const char *uid) {
    static const char doc[] =
        "{\"v\":1,\"projetos\":[{\"id\":\"a1b2c3d4e5f60718\",\"nome\":\"P\",\"escopo\":\"x\","
        "\"inicio\":\"2026-12-01\",\"prazo\":\"2026-12-31\",\"status\":\"ativo\","
        "\"concluido_em\":null}]}";
    CHECK_INT_EQ(hf_write(e, uid, "projetos.json", doc, sizeof doc - 1), 0);
}

SUITE(habits_crud) {
    hf_env e;
    CHECK_INT_EQ(hf_open(&e), 0);
    char u[17], hid[17];
    CHECK_INT_EQ(hf_new_user(&e, u), 0);
    seed_project(&e, u);

    /* Lista vazia sem criar arquivo. */
    json_value *out = NULL;
    CHECK_INT_EQ(habits_list(e.h, u, &out), HABITS_OK);
    char *t = hf_text(out);
    CHECK_STR_EQ(t, "{\"v\":1,\"habitos\":[]}");
    free(t);
    json_free(out);
    CHECK(hf_read(&e, u, "habitos.json", NULL) == NULL);

    /* Os 5 tipos nas 2 direções, com padrões preenchidos; id e arquivado enviados são ignorados. */
    static const struct {
        const char *tipo, *params, *norm;
    } tipos[] = {
        {"feito", "", "{}"},
        {"quantidade", ",\"parametros\":{\"unidade\":\" km \",\"x\":1}", "{\"unidade\":\"km\"}"},
        {"duracao", ",\"parametros\":{\"y\":2}", "{}"},
        {"escala", "", "{\"min\":1,\"max\":5}"},
        {"estruturado", ",\"parametros\":{\"campos\":[{\"nome\":\"carga\",\"tipo\":\"numero\",\"unidade\":\"kg\"}]}",
         "{\"campos\":[{\"nome\":\"carga\",\"tipo\":\"numero\",\"unidade\":\"kg\",\"oculto\":false}]}"},
    };
    for (size_t i = 0; i < sizeof tipos / sizeof tipos[0]; i++) {
        char body[512], want[512];
        snprintf(body, sizeof body,
                 "{\"id\":\"0000000000000001\",\"arquivado\":true,\"nome\":\"H\",\"direcao\":"
                 "\"criar\",\"tipo_medida\":\"%s\"%s" FREQ "}",
                 tipos[i].tipo, tipos[i].params);
        snprintf(want, sizeof want,
                 "{\"nome\":\"H\",\"direcao\":\"criar\",\"tipo_medida\":\"%s\",\"parametros\":%s,"
                 "\"frequencia\":{\"tipo\":\"diaria\"},\"preset\":\"personalizado\","
                 "\"arquivado\":false}",
                 tipos[i].tipo, tipos[i].norm);
        check_create(&e, u, body, want);
        snprintf(body, sizeof body,
                 "{\"nome\":\"H\",\"direcao\":\"perder\",\"tipo_medida\":\"%s\"%s,"
                 "\"meta\":{\"valor\":0}}",
                 tipos[i].tipo, tipos[i].params);
        snprintf(want, sizeof want,
                 "{\"nome\":\"H\",\"direcao\":\"perder\",\"tipo_medida\":\"%s\",\"parametros\":%s,"
                 "\"meta\":{\"valor\":0,\"periodo\":\"dia\"},\"preset\":\"personalizado\","
                 "\"arquivado\":false}",
                 tipos[i].tipo, tipos[i].norm);
        check_create(&e, u, body, want);
    }
    CHECK(hf_same_after_forget(&e, u));

    /* Campos opcionais completos. */
    check_create(&e, u,
                 "{\"nome\":\"  Ler  \",\"direcao\":\"criar\",\"tipo_medida\":\"duracao\","
                 "\"frequencia\":{\"tipo\":\"dias_fixos\",\"dias\":[5,1,3]},"
                 "\"meta\":{\"valor\":30,\"periodo\":\"semana\"},\"projeto_id\":\"a1b2c3d4e5f60718\","
                 "\"preset\":\"personalizado\"}",
                 "{\"nome\":\"Ler\",\"direcao\":\"criar\",\"tipo_medida\":\"duracao\",\"parametros\":{},"
                 "\"frequencia\":{\"tipo\":\"dias_fixos\",\"dias\":[1,3,5]},"
                 "\"meta\":{\"valor\":30,\"periodo\":\"semana\"},\"projeto_id\":\"a1b2c3d4e5f60718\","
                 "\"preset\":\"personalizado\",\"arquivado\":false}");
    check_create(&e, u,
                 "{\"nome\":\"M\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\"" FREQ
                 ",\"meta\":null,\"projeto_id\":null}",
                 "{\"nome\":\"M\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\",\"parametros\":{},"
                 "\"frequencia\":{\"tipo\":\"diaria\"},\"preset\":\"personalizado\",\"arquivado\":false}");

    /* Cada código 400 com o campo correto. */
    EXPECT_CREATE(u, "[]", HABITS_ERR_INVALID_BODY, "");
    EXPECT_CREATE(u, "{\"direcao\":\"criar\",\"tipo_medida\":\"feito\"}", HABITS_ERR_INVALID_BODY, "nome");
    EXPECT_CREATE(u, "{\"nome\":\"a\",\"tipo_medida\":\"feito\"}", HABITS_ERR_INVALID_BODY, "direcao");
    EXPECT_CREATE(u, "{\"nome\":\"a\",\"direcao\":\"criar\"}", HABITS_ERR_INVALID_BODY, "tipo_medida");
    EXPECT_CREATE(u, "{\"nome\":\"\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\"" FREQ "}",
                  HABITS_ERR_INVALID_NAME, "nome");
    EXPECT_CREATE(u, "{\"nome\":\"   \",\"direcao\":\"criar\",\"tipo_medida\":\"feito\"" FREQ "}",
                  HABITS_ERR_INVALID_NAME, "nome");
    EXPECT_CREATE(u, "{\"nome\":\"a\\u0001\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\"" FREQ "}",
                  HABITS_ERR_INVALID_NAME, "nome");
    EXPECT_CREATE(u, "{\"nome\":7,\"direcao\":\"criar\",\"tipo_medida\":\"feito\"" FREQ "}",
                  HABITS_ERR_INVALID_NAME, "nome");
    {
        char body[512], nome[202];
        memset(nome, 0, sizeof nome);
        for (int i = 0; i < 100; i++) memcpy(nome + 2 * i, "\xc3\xa7", 2); /* 100 × "ç" */
        snprintf(body, sizeof body,
                 "{\"nome\":\"%s\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\"" FREQ "}", nome);
        EXPECT_CREATE(u, body, HABITS_OK, "");
        snprintf(body, sizeof body,
                 "{\"nome\":\"%sx\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\"" FREQ "}", nome);
        EXPECT_CREATE(u, body, HABITS_ERR_INVALID_NAME, "nome");
    }
    EXPECT_CREATE(u, "{\"nome\":\"a\",\"direcao\":\"CRIAR\",\"tipo_medida\":\"feito\"" FREQ "}",
                  HABITS_ERR_INVALID_DIRECTION, "direcao");
    EXPECT_CREATE(u, "{\"nome\":\"a\",\"direcao\":\"criar\",\"tipo_medida\":\"peso\"" FREQ "}",
                  HABITS_ERR_INVALID_MEASURE, "tipo_medida");
    EXPECT_CREATE(u, "{\"nome\":\"a\",\"direcao\":\"criar\",\"tipo_medida\":\"quantidade\"" FREQ "}",
                  HABITS_ERR_INVALID_PARAMS, "parametros.unidade");
    EXPECT_CREATE(u,
                  "{\"nome\":\"a\",\"direcao\":\"criar\",\"tipo_medida\":\"escala\","
                  "\"parametros\":{\"min\":3,\"max\":3}" FREQ "}",
                  HABITS_ERR_INVALID_PARAMS, "parametros.max");
    EXPECT_CREATE(u,
                  "{\"nome\":\"a\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\",\"parametros\":[]" FREQ
                  "}",
                  HABITS_ERR_INVALID_PARAMS, "parametros");
    EXPECT_CREATE(u, "{\"nome\":\"a\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\"}",
                  HABITS_ERR_INVALID_FREQUENCY, "frequencia");
    EXPECT_CREATE(u, "{\"nome\":\"a\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\"" FREQ "}",
                  HABITS_ERR_INVALID_FREQUENCY, "frequencia");
    EXPECT_CREATE(u,
                  "{\"nome\":\"a\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\""
                  ",\"frequencia\":{\"tipo\":\"semanal\"}}",
                  HABITS_ERR_INVALID_FREQUENCY, "frequencia.tipo");
    EXPECT_CREATE(u, "{\"nome\":\"a\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\"" FREQ ",\"meta\":{\"valor\":0}}",
                  HABITS_ERR_INVALID_GOAL, "meta.valor");
    EXPECT_CREATE(u, "{\"nome\":\"a\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\",\"meta\":{\"valor\":-1}}",
                  HABITS_ERR_INVALID_GOAL, "meta.valor");
    EXPECT_CREATE(u, "{\"nome\":\"a\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\",\"meta\":5}",
                  HABITS_ERR_INVALID_GOAL, "meta");
    EXPECT_CREATE(u,
                  "{\"nome\":\"a\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\","
                  "\"meta\":{\"valor\":1,\"periodo\":\"ano\"}}",
                  HABITS_ERR_INVALID_GOAL, "meta.periodo");
    EXPECT_CREATE(u, "{\"nome\":\"a\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\",\"projeto_id\":\"A1B2C3D4E5F60718\"}",
                  HABITS_ERR_INVALID_PROJECT, "projeto_id");
    EXPECT_CREATE(u, "{\"nome\":\"a\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\",\"preset\":\"leitura\"}",
                  HABITS_ERR_INVALID_PRESET, "preset");

    /* Precedência: vence o primeiro na ordem do contrato. */
    EXPECT_CREATE(u, "{\"nome\":\"\",\"direcao\":\"x\",\"tipo_medida\":\"x\",\"preset\":\"x\"}",
                  HABITS_ERR_INVALID_NAME, "nome");
    EXPECT_CREATE(u, "{\"nome\":\"a\",\"direcao\":\"x\",\"tipo_medida\":\"x\"}",
                  HABITS_ERR_INVALID_DIRECTION, "direcao");
    EXPECT_CREATE(u, "{\"nome\":\"a\",\"direcao\":\"criar\",\"tipo_medida\":\"x\",\"meta\":0}",
                  HABITS_ERR_INVALID_MEASURE, "tipo_medida");
    EXPECT_CREATE(u, "{\"nome\":\"a\",\"direcao\":\"criar\",\"tipo_medida\":\"quantidade\"}",
                  HABITS_ERR_INVALID_PARAMS, "parametros.unidade");
    EXPECT_CREATE(u, "{\"nome\":\"a\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\",\"meta\":0}",
                  HABITS_ERR_INVALID_FREQUENCY, "frequencia");
    EXPECT_CREATE(u, "{\"nome\":\"a\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\",\"meta\":0,\"projeto_id\":1}",
                  HABITS_ERR_INVALID_GOAL, "meta");
    EXPECT_CREATE(u, "{\"nome\":\"a\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\",\"projeto_id\":1,\"preset\":1}",
                  HABITS_ERR_INVALID_PROJECT, "projeto_id");

    /* As 5 frequências nos limites. */
    static const struct {
        const char *freq;
        habits_result want;
    } freqs[] = {
        {"{\"tipo\":\"diaria\"}", HABITS_OK},
        {"{\"tipo\":\"livre\"}", HABITS_OK},
        {"{\"tipo\":\"dias_fixos\",\"dias\":[1]}", HABITS_OK},
        {"{\"tipo\":\"dias_fixos\",\"dias\":[7,6,5,4,3,2,1]}", HABITS_OK},
        {"{\"tipo\":\"dias_fixos\",\"dias\":[]}", HABITS_ERR_INVALID_FREQUENCY},
        {"{\"tipo\":\"dias_fixos\",\"dias\":[0]}", HABITS_ERR_INVALID_FREQUENCY},
        {"{\"tipo\":\"dias_fixos\",\"dias\":[8]}", HABITS_ERR_INVALID_FREQUENCY},
        {"{\"tipo\":\"dias_fixos\",\"dias\":[2,2]}", HABITS_ERR_INVALID_FREQUENCY},
        {"{\"tipo\":\"dias_fixos\",\"dias\":[1.5]}", HABITS_ERR_INVALID_FREQUENCY},
        {"{\"tipo\":\"dias_fixos\"}", HABITS_ERR_INVALID_FREQUENCY},
        {"{\"tipo\":\"x_por_semana\",\"vezes\":1}", HABITS_OK},
        {"{\"tipo\":\"x_por_semana\",\"vezes\":7}", HABITS_OK},
        {"{\"tipo\":\"x_por_semana\",\"vezes\":0}", HABITS_ERR_INVALID_FREQUENCY},
        {"{\"tipo\":\"x_por_semana\",\"vezes\":8}", HABITS_ERR_INVALID_FREQUENCY},
        {"{\"tipo\":\"x_por_mes\",\"vezes\":1}", HABITS_OK},
        {"{\"tipo\":\"x_por_mes\",\"vezes\":31}", HABITS_OK},
        {"{\"tipo\":\"x_por_mes\",\"vezes\":32}", HABITS_ERR_INVALID_FREQUENCY},
        {"{\"tipo\":\"x_por_mes\"}", HABITS_ERR_INVALID_FREQUENCY},
        {"\"diaria\"", HABITS_ERR_INVALID_FREQUENCY},
    };
    for (size_t i = 0; i < sizeof freqs / sizeof freqs[0]; i++) {
        char body[256];
        snprintf(body, sizeof body,
                 "{\"nome\":\"f\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\",\"frequencia\":%s}",
                 freqs[i].freq);
        json_value *b = hf_parse(body), *o = NULL;
        CHECK_INT_EQ(habits_create(e.h, u, b, &o, NULL), freqs[i].want);
        json_free(b);
        json_free(o);
    }

    /* PUT substitui a definição inteira; arquivado obrigatório. */
    CHECK_INT_EQ(hf_create(&e, u,
                           "{\"nome\":\"P\",\"direcao\":\"criar\",\"tipo_medida\":\"duracao\"" FREQ
                           ",\"meta\":{\"valor\":10},\"projeto_id\":\"a1b2c3d4e5f60718\"}",
                           hid),
                 HABITS_OK);
    EXPECT_UPDATE(u, hid, "{\"nome\":\"P2\",\"direcao\":\"criar\",\"tipo_medida\":\"duracao\"" FREQ "}",
                  HABITS_ERR_INVALID_BODY, "arquivado");
    EXPECT_UPDATE(u, hid,
                  "{\"nome\":\"P2\",\"direcao\":\"criar\",\"tipo_medida\":\"duracao\"" FREQ
                  ",\"arquivado\":\"nao\"}",
                  HABITS_ERR_INVALID_BODY, "arquivado");
    EXPECT_UPDATE(u, hid,
                  "{\"id\":\"ffffffffffffffff\",\"nome\":\"P2\",\"direcao\":\"criar\","
                  "\"tipo_medida\":\"duracao\",\"frequencia\":{\"tipo\":\"livre\"},\"arquivado\":false}",
                  HABITS_OK, "");
    t = get_text(&e, u, hid);
    char want[512];
    snprintf(want, sizeof want,
             "{\"v\":1,\"habito\":{\"id\":\"%s\",\"nome\":\"P2\",\"direcao\":\"criar\","
             "\"tipo_medida\":\"duracao\",\"parametros\":{},\"frequencia\":{\"tipo\":\"livre\"},"
             "\"preset\":\"personalizado\",\"arquivado\":false}}",
             hid);
    CHECK_STR_EQ(t, want);
    free(t);
    EXPECT_UPDATE(u, hid,
                  "{\"nome\":\"P2\",\"direcao\":\"perder\",\"tipo_medida\":\"duracao\",\"arquivado\":false"
                  ",\"meta\":{\"valor\":-1}}",
                  HABITS_ERR_INVALID_GOAL, "meta.valor");
    EXPECT_UPDATE(u, "0123456789abcdef",
                  "{\"nome\":\"x\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\",\"arquivado\":false}",
                  HABITS_ERR_HABIT_NOT_FOUND, "");
    EXPECT_UPDATE(u, "0123456789abcdef", "{}", HABITS_ERR_INVALID_BODY, "nome"); /* corpo antes do lock */
    EXPECT_UPDATE(u, "XYZ", "{}", HABITS_ERR_HABIT_NOT_FOUND, "");
    CHECK(habits_get(e.h, u, "0123456789abcdef", &out) == HABITS_ERR_HABIT_NOT_FOUND && out == NULL);
    CHECK(habits_get(e.h, u, "0123456789ABCDEF", &out) == HABITS_ERR_HABIT_NOT_FOUND);
    CHECK(habits_archive(e.h, u, "0123456789abcdef", &out) == HABITS_ERR_HABIT_NOT_FOUND);

    /* Arquivar é idempotente; reativar pelo PUT. */
    for (int i = 0; i < 2; i++) {
        CHECK_INT_EQ(habits_archive(e.h, u, hid, &out), HABITS_OK);
        CHECK(json_bool(json_object_get(json_object_get(out, "habito"), "arquivado")));
        json_free(out);
    }
    CHECK(hf_same_after_forget(&e, u));
    EXPECT_UPDATE(u, hid,
                  "{\"nome\":\"P2\",\"direcao\":\"criar\",\"tipo_medida\":\"duracao\"" FREQ
                  ",\"arquivado\":false}",
                  HABITS_OK, "");
    t = get_text(&e, u, hid);
    CHECK(t != NULL && strstr(t, "\"arquivado\":false") != NULL);
    free(t);
    /* Arquivados continuam na lista, em ordem de criação. */
    CHECK_INT_EQ(habits_archive(e.h, u, hid, &out), HABITS_OK);
    json_free(out);
    CHECK_INT_EQ(habits_list(e.h, u, &out), HABITS_OK);
    const json_value *hs = json_object_get(out, "habitos");
    size_t nh = json_array_len(hs);
    CHECK(nh > 10);
    CHECK_STR_EQ(json_string(json_object_get(json_array_get(hs, nh - 1), "id"), NULL), hid);
    CHECK_STR_EQ(json_string(json_object_get(json_array_get(hs, 0), "tipo_medida"), NULL), "feito");
    json_free(out);
    CHECK(hf_same_after_forget(&e, u));

    /* Limite de 1024 hábitos: semeado direto em disco. */
    char u2[17];
    CHECK_INT_EQ(hf_new_user(&e, u2), 0);
    size_t len;
    const char *modelo =
        "{\"nome\":\"x\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\",\"parametros\":{},"
        "\"preset\":\"personalizado\",\"arquivado\":true}";
    char *doc = seed_doc(modelo, 1024, &len);
    CHECK_INT_EQ(hf_write(&e, u2, "habitos.json", doc, len), 0);
    habits_test_forget(e.h, u2);
    EXPECT_CREATE(u2, "{\"nome\":\"y\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\"}",
                  HABITS_ERR_LIMIT_REACHED, "");
    size_t len2;
    char *disk = hf_read(&e, u2, "habitos.json", &len2);
    CHECK(disk != NULL && len2 == len && memcmp(disk, doc, len) == 0);
    free(disk);
    free(doc);
    doc = seed_doc(modelo, 1023, &len);
    CHECK_INT_EQ(hf_write(&e, u2, "habitos.json", doc, len), 0);
    habits_test_forget(e.h, u2);
    EXPECT_CREATE(u2, "{\"nome\":\"y\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\"}", HABITS_OK, "");
    EXPECT_CREATE(u2, "{\"nome\":\"y\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\"}",
                  HABITS_ERR_LIMIT_REACHED, "");
    free(doc);

    /* Documento acima de 1 MiB: hábitos grandes até quase o limite. */
    char big[4096];
    {
        int n = snprintf(big, sizeof big,
                         "{\"nome\":\"%0100d\",\"direcao\":\"perder\",\"tipo_medida\":\"estruturado\","
                         "\"parametros\":{\"campos\":[",
                         0);
        for (int i = 0; i < 16; i++)
            n += snprintf(big + n, sizeof big - (size_t)n,
                          "%s{\"nome\":\"campo%02d%043d\",\"tipo\":\"numero\",\"unidade\":\"%032d\","
                          "\"oculto\":false}",
                          i ? "," : "", i, 0, 0);
        snprintf(big + n, sizeof big - (size_t)n,
                 "]},\"preset\":\"personalizado\",\"arquivado\":false}");
    }
    size_t l1, l2;
    char *d1 = seed_doc(big, 1, &l1), *d2 = seed_doc(big, 2, &l2);
    size_t per = l2 - l1, base = l1 - per;
    size_t k = (JSON_DEFAULT_MAX_SIZE - base) / per;
    free(d1);
    free(d2);
    char u3[17];
    CHECK_INT_EQ(hf_new_user(&e, u3), 0);
    doc = seed_doc(big, k, &len);
    CHECK(len <= JSON_DEFAULT_MAX_SIZE && len + per > JSON_DEFAULT_MAX_SIZE);
    CHECK(k < 1024);
    CHECK_INT_EQ(hf_write(&e, u3, "habitos.json", doc, len), 0);
    habits_test_forget(e.h, u3);
    EXPECT_CREATE(u3, big, HABITS_ERR_LIMIT_REACHED, "");
    disk = hf_read(&e, u3, "habitos.json", &len2);
    CHECK(disk != NULL && len2 == len && memcmp(disk, doc, len) == 0);
    free(disk);
    CHECK_INT_EQ(habits_list(e.h, u3, &out), HABITS_OK);
    CHECK_INT_EQ(json_array_len(json_object_get(out, "habitos")), k);
    json_free(out);
    free(doc);

    /* habitos.json inválido → habits_unreadable com aviso; arquivo intacto. */
    static const char *const ruins[] = {
        "{nao e json",
        "{\"v\":2,\"habitos\":[]}",
        "{\"v\":1}",
        "{\"v\":1,\"habitos\":[{\"id\":\"0000000000000001\",\"nome\":\"\",\"direcao\":\"perder\","
        "\"tipo_medida\":\"feito\",\"parametros\":{},\"preset\":\"personalizado\",\"arquivado\":false}]}",
        "{\"v\":1,\"habitos\":[{\"nome\":\"a\",\"direcao\":\"perder\","
        "\"tipo_medida\":\"feito\",\"parametros\":{},\"preset\":\"personalizado\",\"arquivado\":false}]}",
        "{\"v\":1,\"habitos\":[{\"id\":\"0000000000000001\",\"nome\":\"a\",\"direcao\":\"perder\","
        "\"tipo_medida\":\"feito\",\"parametros\":{},\"preset\":\"personalizado\"}]}",
    };
    for (size_t i = 0; i < sizeof ruins / sizeof ruins[0] + 1; i++) {
        char u4[17];
        CHECK_INT_EQ(hf_new_user(&e, u4), 0);
        char *ruim = NULL;
        if (i < sizeof ruins / sizeof ruins[0]) {
            ruim = strdup(ruins[i]);
        } else { /* ID repetido */
            ruim = seed_doc(modelo, 2, &len);
            char *second = strstr(ruim, "0000000000000002");
            memcpy(second, "0000000000000001", 16);
        }
        len = strlen(ruim);
        CHECK_INT_EQ(hf_write(&e, u4, "habitos.json", ruim, len), 0);
        size_t mark = hf_log_mark(&e);
        CHECK_INT_EQ(habits_list(e.h, u4, &out), HABITS_ERR_HABITS_UNREADABLE);
        CHECK(out == NULL);
        CHECK(strstr(hf_log_since(&e, mark), "habitos.json ilegível") != NULL);
        EXPECT_CREATE(u4, "{\"nome\":\"y\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\"}",
                      HABITS_ERR_HABITS_UNREADABLE, "");
        CHECK_INT_EQ(habits_today(e.h, u4, hf_day("2026-12-20"), &out), HABITS_ERR_HABITS_UNREADABLE);
        disk = hf_read(&e, u4, "habitos.json", &len2);
        CHECK(disk != NULL && len2 == len && memcmp(disk, ruim, len) == 0);
        free(disk);
        free(ruim);
    }

    /* Falha de gravação → internal; estado igual ao disco. */
    char u5[17];
    CHECK_INT_EQ(hf_new_user(&e, u5), 0);
    CHECK_INT_EQ(hf_create(&e, u5, "{\"nome\":\"a\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\"}", hid),
                 HABITS_OK);
    char *before = hf_snapshot(&e, u5);
    static const storage_stage stages[] = {STORAGE_STAGE_WRITE, STORAGE_STAGE_FSYNC,
                                           STORAGE_STAGE_RENAME};
    for (size_t i = 0; i < 3; i++) {
        storage_test_fail_at(stages[i], EIO, false);
        EXPECT_CREATE(u5, "{\"nome\":\"b\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\"}",
                      HABITS_ERR_INTERNAL, "");
        storage_test_fail_at(stages[i], EIO, false);
        EXPECT_UPDATE(u5, hid, "{\"nome\":\"c\",\"direcao\":\"perder\",\"tipo_medida\":\"feito\",\"arquivado\":false}",
                      HABITS_ERR_INTERNAL, "");
        storage_test_fail_at(stages[i], EIO, false);
        CHECK_INT_EQ(habits_archive(e.h, u5, hid, &out), HABITS_ERR_INTERNAL);
        CHECK(out == NULL);
        char *after = hf_snapshot(&e, u5);
        CHECK_STR_EQ(after, before);
        free(after);
    }
    storage_test_fail_at(STORAGE_STAGE_NONE, 0, false);
    CHECK(hf_same_after_forget(&e, u5));
    free(before);

    hf_close(&e);
}

/* ------------------------------------------------------------------------------------ */
/* habits_entries                                                                        */

/* Texto de habits_entries (NULL em erro). */
static char *entries_text(hf_env *e, const char *uid, const char *hid, const char *from,
                          const char *to) {
    cal_day f = from ? hf_day(from) : 0, t = to ? hf_day(to) : 0;
    json_value *out = NULL;
    if (habits_entries(e->h, uid, hid, from ? &f : NULL, to ? &t : NULL, &out) != HABITS_OK)
        return NULL;
    char *s = hf_text(out);
    json_free(out);
    return s;
}

/* Datas da lista, separadas por espaço (para conferir ordem). */
static char *entries_dates(hf_env *e, const char *uid, const char *hid, const char *from,
                           const char *to) {
    cal_day f = from ? hf_day(from) : 0, t = to ? hf_day(to) : 0;
    json_value *out = NULL;
    habits_result r = habits_entries(e->h, uid, hid, from ? &f : NULL, to ? &t : NULL, &out);
    if (r != HABITS_OK) return strdup(habits_result_code(r));
    const json_value *rs = json_object_get(out, "registros");
    char *s = calloc(1, 16 * json_array_len(rs) + 1);
    for (size_t i = 0; i < json_array_len(rs); i++) {
        const json_value *reg = json_array_get(rs, i);
        const char *nota = json_string(json_object_get(reg, "nota"), NULL);
        strcat(s, i ? " " : "");
        strncat(s, json_string(json_object_get(reg, "data"), NULL) + 5, 5); /* MM-DD */
        if (nota) strncat(s, nota, 1);
    }
    json_free(out);
    return s;
}

/*
 * Corpo de registro estruturado com tamanho exato `target` (bytes), feito só de texto: 16 campos
 * texto "t00".."t15"; itens cheios com 200 "𝄞" por campo; o resto em um último item parcial e
 * na nota. O hábito precisa ter os campos t00..t15 do tipo texto.
 */
static char *big_entry_body(size_t target) {
    static const char G[] = "\xf0\x9d\x84\x9e"; /* 𝄞, 4 bytes */
    char *s = malloc(target + 1);
    size_t n = (size_t)sprintf(s, "{\"data\":\"2026-12-20\",\"valor\":{\"itens\":[");
    const size_t tail_min = strlen("]},\"nota\":\"\"}");
    const size_t reserve = tail_min + 1500; /* nota de até 1500 caracteres ASCII */
    bool first_item = true;
    for (int full = 1; full >= 0; full--) {
        for (;;) {
            /* Tamanho de um item com todos os campos (full) ou do item parcial a ser montado. */
            char item[16 * 900];
            size_t m = (size_t)sprintf(item, "%s{\"nome\":\"i\",\"valores\":{", first_item ? "" : ",");
            bool any = false;
            for (int f = 0; f < 16; f++) {
                size_t head = (size_t)snprintf(NULL, 0, "%s\"t%02d\":\"", any ? "," : "", f);
                size_t room = target - n - reserve - m - head - 3; /* "\"}}" */
                if (m + head + 3 + n + reserve > target) break;
                size_t chars = room / 4 > 200 ? 200 : room / 4;
                if (full && chars < 200) break;
                if (chars == 0) break;
                m += (size_t)sprintf(item + m, "%s\"t%02d\":\"", any ? "," : "", f);
                for (size_t c = 0; c < chars; c++) memcpy(item + m + 4 * c, G, 4);
                m += 4 * chars;
                item[m++] = '"';
                any = true;
                if (full && f == 15) break;
            }
            if (!any || (full && m + 2 + n + reserve > target)) break;
            m += (size_t)sprintf(item + m, "}}");
            if (n + m + reserve > target) break;
            if (full) {
                /* item cheio só se tiver os 16 campos */
                if (strstr(item, "\"t15\"") == NULL) break;
            }
            memcpy(s + n, item, m);
            n += m;
            first_item = false;
            if (!full) break;
        }
    }
    n += (size_t)sprintf(s + n, "]},\"nota\":\"");
    while (n + 2 < target) s[n++] = 'n';
    n += (size_t)sprintf(s + n, "\"}");
    s[n] = '\0';
    return s;
}

SUITE(habits_entries) {
    hf_env e;
    CHECK_INT_EQ(hf_open(&e), 0);
    char u[17];
    CHECK_INT_EQ(hf_new_user(&e, u), 0);
    hf_set_ms(&e, (int64_t)hf_day("2026-12-20") * 86400000 + 19 * 3600000 + 26 * 60000 + 3123);

    /* add nos 5 tipos. */
    static const struct {
        const char *def, *valor, *norm, *ruim, *campo;
    } tipos[] = {
        {"{\"nome\":\"F\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\"" FREQ "}", "true", "true",
         "false", "valor"},
        {"{\"nome\":\"Q\",\"direcao\":\"perder\",\"tipo_medida\":\"quantidade\","
         "\"parametros\":{\"unidade\":\"ml\"}}",
         "3.5", "3.5", "0.0000001", "valor"},
        {"{\"nome\":\"D\",\"direcao\":\"criar\",\"tipo_medida\":\"duracao\"" FREQ "}", "25", "25",
         "1441", "valor"},
        {"{\"nome\":\"E\",\"direcao\":\"criar\",\"tipo_medida\":\"escala\"" FREQ "}", "4", "4", "6",
         "valor"},
        {"{\"nome\":\"S\",\"direcao\":\"criar\",\"tipo_medida\":\"estruturado\",\"parametros\":"
         "{\"campos\":[{\"nome\":\"carga\",\"tipo\":\"numero\"},{\"nome\":\"obs\",\"tipo\":\"texto\"}]}" FREQ
         "}",
         "{\"itens\":[{\"nome\":\" Supino \",\"valores\":{\"carga\":40}}]}",
         "{\"itens\":[{\"nome\":\"Supino\",\"valores\":{\"carga\":40}}]}",
         "{\"itens\":[{\"nome\":\"Supino\",\"valores\":{\"peso\":40}}]}", "valor.itens[0].valores"},
    };
    char hids[5][17];
    for (size_t i = 0; i < 5; i++) {
        CHECK_INT_EQ(hf_create(&e, u, tipos[i].def, hids[i]), HABITS_OK);
        char body[512];
        snprintf(body, sizeof body,
                 "{\"data\":\"2026-12-19\",\"valor\":%s,\"nota\":\"capítulo 3\","
                 "\"momento_do_registro\":\"2000-01-01T00:00:00.000Z\",\"id\":\"0000000000000001\"}",
                 tipos[i].valor);
        json_value *b = hf_parse(body), *out = NULL;
        CHECK_INT_EQ(habits_entry_add(e.h, u, hids[i], b, &out, NULL), HABITS_OK);
        const json_value *reg = json_object_get(out, "registro");
        const char *eid = json_string(json_object_get(reg, "id"), NULL);
        CHECK(eid != NULL && storage_valid_id(eid) && strcmp(eid, "0000000000000001") != 0);
        char want[768];
        snprintf(want, sizeof want,
                 "{\"v\":1,\"registro\":{\"id\":\"%s\",\"habito_id\":\"%s\",\"data\":\"2026-12-19\","
                 "\"momento_do_registro\":\"2026-12-20T19:26:03.123Z\",\"valor\":%s,"
                 "\"nota\":\"capítulo 3\"}}",
                 eid ? eid : "", hids[i], tipos[i].norm);
        char *t = hf_text(out);
        CHECK_STR_EQ(t, want);
        free(t);
        json_free(out);
        json_free(b);
        snprintf(body, sizeof body, "{\"data\":\"2026-12-19\",\"valor\":%s}", tipos[i].ruim);
        EXPECT_ADD(u, hids[i], body, HABITS_ERR_INVALID_VALUE, tipos[i].campo);
    }
    CHECK(hf_same_after_forget(&e, u));

    /* Corpo: campos obrigatórios, data, nota. */
    const char *D = hids[2];
    EXPECT_ADD(u, D, "[]", HABITS_ERR_INVALID_BODY, "");
    EXPECT_ADD(u, D, "{\"valor\":1}", HABITS_ERR_INVALID_BODY, "data");
    EXPECT_ADD(u, D, "{\"data\":\"2026-12-19\"}", HABITS_ERR_INVALID_BODY, "valor");
    EXPECT_ADD(u, D, "{\"data\":\"2026-12-19\",\"valor\":\"x\"}", HABITS_ERR_INVALID_VALUE, "valor");
    EXPECT_ADD(u, D, "{\"data\":\"2026-12-22\",\"valor\":1}", HABITS_ERR_INVALID_DATE, "data");
    EXPECT_ADD(u, D, "{\"data\":\"1969-12-31\",\"valor\":1}", HABITS_ERR_INVALID_DATE, "data");
    EXPECT_ADD(u, D, "{\"data\":\"2026-02-30\",\"valor\":1}", HABITS_ERR_INVALID_DATE, "data");
    EXPECT_ADD(u, D, "{\"data\":20261219,\"valor\":1}", HABITS_ERR_INVALID_DATE, "data");
    EXPECT_ADD(u, D, "{\"data\":\"2026-12-19\",\"valor\":1,\"nota\":5}", HABITS_ERR_INVALID_NOTE, "nota");
    EXPECT_ADD(u, D, "{\"data\":\"2026-12-19\",\"valor\":1,\"nota\":\"a\\u0000b\"}",
               HABITS_ERR_INVALID_NOTE, "nota");
    EXPECT_ADD(u, "0123456789abcdef", "{\"data\":\"2026-12-19\",\"valor\":1}", HABITS_ERR_HABIT_NOT_FOUND, "");
    EXPECT_ADD(u, "nao-e-id", "{\"data\":\"2026-12-19\",\"valor\":1}", HABITS_ERR_HABIT_NOT_FOUND, "");
    {
        char *nota = malloc(2 * 2001 + 64);
        size_t n = 0;
        for (int i = 0; i < 2000; i++) {
            memcpy(nota + n, "\xc3\xa9", 2); /* é */
            n += 2;
        }
        nota[n] = '\0';
        char *body = malloc(n + 128);
        sprintf(body, "{\"data\":\"2026-12-21\",\"valor\":1,\"nota\":\"%s\"}", nota);
        EXPECT_ADD(u, D, body, HABITS_OK, ""); /* amanhã é aceito; 2000 caracteres também */
        sprintf(body, "{\"data\":\"2026-12-21\",\"valor\":1,\"nota\":\"%sx\"}", nota);
        EXPECT_ADD(u, D, body, HABITS_ERR_INVALID_NOTE, "nota");
        free(body);
        free(nota);
    }

    /* Ordem da lista: data desc, empate em ordem inversa de criação; filtros. */
    char u2[17], h[17], e1[17], e2[17], e3[17], e4[17];
    CHECK_INT_EQ(hf_new_user(&e, u2), 0);
    CHECK_INT_EQ(hf_create(&e, u2, "{\"nome\":\"D\",\"direcao\":\"criar\",\"tipo_medida\":\"duracao\"" FREQ "}", h),
                 HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u2, h, "{\"data\":\"2026-12-10\",\"valor\":1,\"nota\":\"a\"}", e1), HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u2, h, "{\"data\":\"2026-12-12\",\"valor\":1,\"nota\":\"b\"}", e2), HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u2, h, "{\"data\":\"2026-12-10\",\"valor\":1,\"nota\":\"c\"}", e3), HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u2, h, "{\"data\":\"2020-01-01\",\"valor\":1,\"nota\":\"\"}", e4), HABITS_OK);
    char *s = entries_dates(&e, u2, h, NULL, NULL);
    CHECK_STR_EQ(s, "12-12b 12-10c 12-10a 01-01");
    free(s);
    s = entries_dates(&e, u2, h, "2026-12-10", "2026-12-11");
    CHECK_STR_EQ(s, "12-10c 12-10a");
    free(s);
    s = entries_dates(&e, u2, h, "2026-12-11", NULL);
    CHECK_STR_EQ(s, "12-12b");
    free(s);
    s = entries_dates(&e, u2, h, NULL, "2026-12-09");
    CHECK_STR_EQ(s, "01-01");
    free(s);
    s = entries_dates(&e, u2, h, "2026-12-13", "2026-12-12");
    CHECK_STR_EQ(s, "invalid_range");
    free(s);
    s = entries_dates(&e, u2, h, "2026-12-12", "2026-12-12");
    CHECK_STR_EQ(s, "12-12b");
    free(s);
    /* Nota vazia não aparece. */
    s = entries_text(&e, u2, h, "2020-01-01", "2020-01-01");
    CHECK(s != NULL && strstr(s, "nota") == NULL);
    free(s);

    /* edit preserva id, hábito e momento; muda data, valor e nota (nota ausente é removida). */
    hf_set_day(&e, "2026-12-21");
    json_value *b = hf_parse("{\"data\":\"2026-12-13\",\"valor\":7}"), *out = NULL;
    CHECK_INT_EQ(habits_entry_update(e.h, u2, e1, b, &out, NULL), HABITS_OK);
    json_free(b);
    char want[512];
    snprintf(want, sizeof want,
             "{\"v\":1,\"registro\":{\"id\":\"%s\",\"habito_id\":\"%s\",\"data\":\"2026-12-13\","
             "\"momento_do_registro\":\"2026-12-20T19:26:03.123Z\",\"valor\":7}}",
             e1, h);
    char *t = hf_text(out);
    CHECK_STR_EQ(t, want);
    free(t);
    json_free(out);
    s = entries_dates(&e, u2, h, NULL, NULL);
    CHECK_STR_EQ(s, "12-13 12-12b 12-10c 01-01");
    free(s);
    /* Volta para o mesmo dia de e3: a ordem de criação decide o empate. */
    CHECK_INT_EQ(hf_entry_put(&e, u2, e1, "{\"data\":\"2026-12-10\",\"valor\":7,\"nota\":\"a\"}"), HABITS_OK);
    s = entries_dates(&e, u2, h, NULL, NULL);
    CHECK_STR_EQ(s, "12-12b 12-10c 12-10a 01-01");
    free(s);
    char body2[256];
    snprintf(body2, sizeof body2, "{\"habito_id\":\"%s\",\"data\":\"2026-12-10\",\"valor\":8}", h);
    CHECK_INT_EQ(hf_entry_put(&e, u2, e1, body2), HABITS_OK);
    CHECK_INT_EQ(hf_entry_put(&e, u2, e1, "{\"habito_id\":\"0123456789abcdef\",\"data\":\"2026-12-10\",\"valor\":8}"),
                 HABITS_ERR_HABIT_CHANGE_NOT_ALLOWED);
    CHECK_INT_EQ(hf_entry_put(&e, u2, e1, "{\"habito_id\":\"XYZ\",\"data\":\"2026-12-10\",\"valor\":8}"),
                 HABITS_ERR_INVALID_BODY);
    CHECK_INT_EQ(hf_entry_put(&e, u2, e1, "{\"data\":\"2026-12-23\",\"valor\":8}"), HABITS_ERR_INVALID_DATE);
    CHECK_INT_EQ(hf_entry_put(&e, u2, e1, "{\"data\":\"2026-12-22\",\"valor\":0}"), HABITS_ERR_INVALID_VALUE);
    CHECK_INT_EQ(hf_entry_put(&e, u2, "0123456789abcdef", "{\"data\":\"2026-12-10\",\"valor\":8}"),
                 HABITS_ERR_ENTRY_NOT_FOUND);
    CHECK_INT_EQ(hf_entry_put(&e, u2, "x", "{\"data\":\"2026-12-10\",\"valor\":8}"), HABITS_ERR_ENTRY_NOT_FOUND);
    CHECK_INT_EQ(hf_entry_put(&e, u, e1, "{\"data\":\"2026-12-10\",\"valor\":8}"), HABITS_ERR_ENTRY_NOT_FOUND);

    /* del: excluído → entry_deleted em PUT e DELETE; inexistente → entry_not_found. */
    CHECK_INT_EQ(habits_entry_delete(e.h, u2, e2), HABITS_OK);
    CHECK_INT_EQ(habits_entry_delete(e.h, u2, e2), HABITS_ERR_ENTRY_DELETED);
    CHECK_INT_EQ(hf_entry_put(&e, u2, e2, "{\"data\":\"2026-12-10\",\"valor\":8}"), HABITS_ERR_ENTRY_DELETED);
    CHECK_INT_EQ(habits_entry_delete(e.h, u2, "0123456789abcdef"), HABITS_ERR_ENTRY_NOT_FOUND);
    CHECK_INT_EQ(habits_entry_delete(e.h, u2, "zz"), HABITS_ERR_ENTRY_NOT_FOUND);
    CHECK_INT_EQ(habits_entry_delete(e.h, u, e3), HABITS_ERR_ENTRY_NOT_FOUND);
    s = entries_dates(&e, u2, h, NULL, NULL);
    CHECK_STR_EQ(s, "12-10c 12-10 01-01" /* o PUT sem nota a removeu */);
    free(s);
    CHECK(hf_same_after_forget(&e, u2));
    CHECK_INT_EQ(habits_entry_delete(e.h, u2, e2), HABITS_ERR_ENTRY_DELETED); /* também após reler */

    /* Hábito arquivado: add recusado; edit e del permitidos; leitura normal (FR-010). */
    CHECK_INT_EQ(habits_archive(e.h, u2, h, &out), HABITS_OK);
    json_free(out);
    EXPECT_ADD(u2, h, "{\"data\":\"2026-12-10\",\"valor\":1}", HABITS_ERR_HABIT_ARCHIVED, "");
    EXPECT_ADD(u2, h, "{\"data\":\"2026-12-10\",\"valor\":0}", HABITS_ERR_HABIT_ARCHIVED, "");
    CHECK_INT_EQ(hf_entry_put(&e, u2, e3, "{\"data\":\"2026-12-11\",\"valor\":2}"), HABITS_OK);
    CHECK_INT_EQ(habits_entry_delete(e.h, u2, e4), HABITS_OK);
    s = entries_dates(&e, u2, h, NULL, NULL);
    CHECK_STR_EQ(s, "12-11 12-10");
    free(s);
    CHECK(hf_same_after_forget(&e, u2));

    /* Linha de log acima de 1 MiB → limit_reached, sem gravar nem descartar o estado (FR-038). */
    char u3[17], hs[17], ok_id[17];
    CHECK_INT_EQ(hf_new_user(&e, u3), 0);
    {
        char def[2048];
        size_t n = (size_t)sprintf(def, "{\"nome\":\"S\",\"direcao\":\"perder\",\"tipo_medida\":"
                                        "\"estruturado\",\"parametros\":{\"campos\":[");
        for (int f = 0; f < 16; f++)
            n += (size_t)sprintf(def + n, "%s{\"nome\":\"t%02d\",\"tipo\":\"texto\"}", f ? "," : "", f);
        sprintf(def + n, "]}}");
        CHECK_INT_EQ(hf_create(&e, u3, def, hs), HABITS_OK);
    }
    CHECK_INT_EQ(hf_add(&e, u3, hs, "{\"data\":\"2026-12-20\",\"valor\":{\"itens\":[{\"nome\":\"a\",\"valores\":{}}]}}",
                        ok_id),
                 HABITS_OK);
    char *big = big_entry_body(JSON_DEFAULT_MAX_SIZE - 64);
    CHECK_INT_EQ(strlen(big), JSON_DEFAULT_MAX_SIZE - 64);
    char *before = hf_snapshot(&e, u3);
    size_t l0, l1;
    char *log0 = hf_read(&e, u3, "registros.log", &l0);
    EXPECT_ADD(u3, hs, big, HABITS_ERR_LIMIT_REACHED, "");
    CHECK_INT_EQ(hf_entry_put(&e, u3, ok_id, big), HABITS_ERR_LIMIT_REACHED);
    char *after = hf_snapshot(&e, u3);
    CHECK_STR_EQ(after, before);
    char *log1 = hf_read(&e, u3, "registros.log", &l1);
    CHECK(log0 && log1 && l0 == l1 && memcmp(log0, log1, l0) == 0);
    CHECK(hf_same_after_forget(&e, u3));
    free(after);
    free(log0);
    free(log1);
    free(big);
    /* Um pouco menor cabe. */
    big = big_entry_body(JSON_DEFAULT_MAX_SIZE - 400);
    EXPECT_ADD(u3, hs, big, HABITS_OK, "");
    free(big);
    free(before);
    CHECK(hf_same_after_forget(&e, u3));

    hf_close(&e);
}

/* ------------------------------------------------------------------------------------ */
/* habits_locked                                                                         */

/* PUT de hit com o corpo e confere resultado, campo e, em recusa, habitos.json intacto. */
static void put_locked(hf_env *e, const char *uid, const char *hid, const char *body,
                       habits_result want, const char *campo, int line) {
    size_t l0, l1;
    char *d0 = hf_read(e, uid, "habitos.json", &l0);
    habits_error er = {{0}};
    habits_result r = hf_update(e, uid, hid, body, &er);
    if (r != want || strcmp(er.campo, campo) != 0)
        fprintf(stderr, "  (linha %d: %s → %s %s)\n", line, body, habits_result_code(r), er.campo);
    CHECK_INT_EQ(r, want);
    CHECK_STR_EQ(er.campo, campo);
    if (want != HABITS_OK) {
        char *d1 = hf_read(e, uid, "habitos.json", &l1);
        CHECK(d0 && d1 && l0 == l1 && memcmp(d0, d1, l0) == 0);
        free(d1);
    }
    free(d0);
}
#define PUT_LOCKED(hid, body, want, campo) put_locked(&e, u, hid, body, want, campo, __LINE__)

#define ESTR(campos) \
    "{\"nome\":\"T\",\"direcao\":\"criar\",\"tipo_medida\":\"estruturado\",\"arquivado\":false" FREQ \
    ",\"parametros\":{\"campos\":[" campos "]}}"
#define C_CARGA "{\"nome\":\"carga\",\"tipo\":\"numero\",\"unidade\":\"kg\"}"
#define C_REPS "{\"nome\":\"reps\",\"tipo\":\"numero\"}"
#define C_OBS "{\"nome\":\"obs\",\"tipo\":\"texto\"}"

SUITE(habits_locked) {
    hf_env e;
    CHECK_INT_EQ(hf_open(&e), 0);
    char u[17], q[17], esc[17], st[17], ent[17];
    CHECK_INT_EQ(hf_new_user(&e, u), 0);
    seed_project(&e, u);

    /* Sem registros tudo muda (direção, tipo, parâmetros). */
    CHECK_INT_EQ(hf_create(&e, u, "{\"nome\":\"Q\",\"direcao\":\"perder\",\"tipo_medida\":\"quantidade\","
                                  "\"parametros\":{\"unidade\":\"ml\"}}",
                           q),
                 HABITS_OK);
    PUT_LOCKED(q, "{\"nome\":\"Q\",\"direcao\":\"perder\",\"tipo_medida\":\"quantidade\",\"arquivado\":false,"
                  "\"parametros\":{\"unidade\":\"l\"}}",
               HABITS_OK, "");
    PUT_LOCKED(q, "{\"nome\":\"Q\",\"direcao\":\"criar\",\"tipo_medida\":\"duracao\",\"arquivado\":false" FREQ "}",
               HABITS_OK, "");
    PUT_LOCKED(q, "{\"nome\":\"Q\",\"direcao\":\"perder\",\"tipo_medida\":\"quantidade\",\"arquivado\":false,"
                  "\"parametros\":{\"unidade\":\"ml\"}}",
               HABITS_OK, "");

    /* Após o primeiro registro: direção, tipo e unidade travados. */
    CHECK_INT_EQ(hf_add(&e, u, q, "{\"data\":\"2026-12-20\",\"valor\":2}", ent), HABITS_OK);
    PUT_LOCKED(q, "{\"nome\":\"Q\",\"direcao\":\"criar\",\"tipo_medida\":\"quantidade\",\"arquivado\":false" FREQ ","
                  "\"parametros\":{\"unidade\":\"ml\"}}",
               HABITS_ERR_HABIT_LOCKED, "direcao");
    PUT_LOCKED(q, "{\"nome\":\"Q\",\"direcao\":\"perder\",\"tipo_medida\":\"duracao\",\"arquivado\":false}",
               HABITS_ERR_HABIT_LOCKED, "tipo_medida");
    PUT_LOCKED(q, "{\"nome\":\"Q\",\"direcao\":\"perder\",\"tipo_medida\":\"quantidade\",\"arquivado\":false,"
                  "\"parametros\":{\"unidade\":\"l\"}}",
               HABITS_ERR_HABIT_LOCKED, "parametros.unidade");
    /* Validação vem antes do travamento. */
    PUT_LOCKED(q, "{\"nome\":\"\",\"direcao\":\"criar\",\"tipo_medida\":\"quantidade\",\"arquivado\":false" FREQ ","
                  "\"parametros\":{\"unidade\":\"ml\"}}",
               HABITS_ERR_INVALID_NAME, "nome");
    /* Campos editáveis mudam sem alterar registros; mesmos valores → OK. */
    size_t ll0, ll1;
    char *log0 = hf_read(&e, u, "registros.log", &ll0);
    PUT_LOCKED(q, "{\"nome\":\"Copos\",\"direcao\":\"perder\",\"tipo_medida\":\"quantidade\",\"arquivado\":true,"
                  "\"parametros\":{\"unidade\":\" ml \"},\"meta\":{\"valor\":3,\"periodo\":\"mes\"},"
                  "\"projeto_id\":\"a1b2c3d4e5f60718\"}",
               HABITS_OK, "");
    PUT_LOCKED(q, "{\"nome\":\"Copos\",\"direcao\":\"perder\",\"tipo_medida\":\"quantidade\",\"arquivado\":false,"
                  "\"parametros\":{\"unidade\":\"ml\"}}",
               HABITS_OK, "");
    char *log1 = hf_read(&e, u, "registros.log", &ll1);
    CHECK(log0 && log1 && ll0 == ll1 && memcmp(log0, log1, ll0) == 0);
    free(log0);
    free(log1);

    /* Continua travado depois de excluir o único registro e depois de reler o disco. */
    CHECK_INT_EQ(habits_entry_delete(e.h, u, ent), HABITS_OK);
    PUT_LOCKED(q, "{\"nome\":\"Q\",\"direcao\":\"perder\",\"tipo_medida\":\"quantidade\",\"arquivado\":false,"
                  "\"parametros\":{\"unidade\":\"l\"}}",
               HABITS_ERR_HABIT_LOCKED, "parametros.unidade");
    habits_test_forget(e.h, u);
    PUT_LOCKED(q, "{\"nome\":\"Q\",\"direcao\":\"perder\",\"tipo_medida\":\"escala\",\"arquivado\":false}",
               HABITS_ERR_HABIT_LOCKED, "tipo_medida");

    /* escala: min e max. */
    CHECK_INT_EQ(hf_create(&e, u, "{\"nome\":\"E\",\"direcao\":\"criar\",\"tipo_medida\":\"escala\"" FREQ
                                  ",\"parametros\":{\"min\":0,\"max\":10}}",
                           esc),
                 HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, esc, "{\"data\":\"2026-12-20\",\"valor\":7}", NULL), HABITS_OK);
    PUT_LOCKED(esc, "{\"nome\":\"E\",\"direcao\":\"criar\",\"tipo_medida\":\"escala\",\"arquivado\":false" FREQ
                    ",\"parametros\":{\"min\":1,\"max\":10}}",
               HABITS_ERR_HABIT_LOCKED, "parametros.min");
    PUT_LOCKED(esc, "{\"nome\":\"E\",\"direcao\":\"criar\",\"tipo_medida\":\"escala\",\"arquivado\":false" FREQ
                    ",\"parametros\":{\"min\":0,\"max\":9}}",
               HABITS_ERR_HABIT_LOCKED, "parametros.max");
    PUT_LOCKED(esc, "{\"nome\":\"E\",\"direcao\":\"criar\",\"tipo_medida\":\"escala\",\"arquivado\":false" FREQ "}",
               HABITS_ERR_HABIT_LOCKED, "parametros.min"); /* padrões 1–5 diferem */
    PUT_LOCKED(esc, "{\"nome\":\"E2\",\"direcao\":\"criar\",\"tipo_medida\":\"escala\",\"arquivado\":false,"
                    "\"frequencia\":{\"tipo\":\"x_por_semana\",\"vezes\":3},\"parametros\":{\"min\":0,\"max\":10}}",
               HABITS_OK, "");

    /* feito e duração não têm parâmetros: qualquer corpo válido com o mesmo tipo passa. */
    char f[17];
    CHECK_INT_EQ(hf_create(&e, u, "{\"nome\":\"F\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\"" FREQ "}", f),
                 HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, f, "{\"data\":\"2026-12-20\",\"valor\":true}", NULL), HABITS_OK);
    PUT_LOCKED(f, "{\"nome\":\"F\",\"direcao\":\"criar\",\"tipo_medida\":\"feito\",\"arquivado\":false,"
                  "\"parametros\":{\"x\":1}" FREQ "}",
               HABITS_OK, "");

    /* estruturado: acrescentar, ocultar, reexibir e reordenar; recusa remover, renomear, mudar tipo
     * ou unidade. */
    CHECK_INT_EQ(hf_create(&e, u, ESTR(C_CARGA "," C_REPS), st), HABITS_OK);
    CHECK_INT_EQ(hf_add(&e, u, st, "{\"data\":\"2026-12-20\",\"valor\":{\"itens\":[{\"nome\":\"Supino\","
                                   "\"valores\":{\"carga\":40,\"reps\":10}}]}}",
                        NULL),
                 HABITS_OK);
    PUT_LOCKED(st, ESTR(C_CARGA "," C_REPS), HABITS_OK, "");
    PUT_LOCKED(st, ESTR(C_CARGA "," C_REPS "," C_OBS), HABITS_OK, "");
    PUT_LOCKED(st, ESTR(C_OBS "," C_REPS "," C_CARGA), HABITS_OK, "");
    PUT_LOCKED(st, ESTR(C_OBS "," C_REPS ",{\"nome\":\"carga\",\"tipo\":\"numero\",\"unidade\":\"kg\",\"oculto\":true}"),
               HABITS_OK, "");
    PUT_LOCKED(st, ESTR(C_CARGA "," C_REPS "," C_OBS), HABITS_OK, "");
    PUT_LOCKED(st, ESTR(C_CARGA "," C_OBS), HABITS_ERR_HABIT_LOCKED, "parametros.campos");
    PUT_LOCKED(st, ESTR(C_CARGA ",{\"nome\":\"repeticoes\",\"tipo\":\"numero\"}," C_OBS),
               HABITS_ERR_HABIT_LOCKED, "parametros.campos");
    PUT_LOCKED(st, ESTR(C_CARGA ",{\"nome\":\"reps\",\"tipo\":\"texto\"}," C_OBS), HABITS_ERR_HABIT_LOCKED,
               "parametros.campos");
    PUT_LOCKED(st, ESTR("{\"nome\":\"carga\",\"tipo\":\"numero\",\"unidade\":\"lb\"}," C_REPS "," C_OBS),
               HABITS_ERR_HABIT_LOCKED, "parametros.campos");
    PUT_LOCKED(st, ESTR("{\"nome\":\"carga\",\"tipo\":\"numero\"}," C_REPS "," C_OBS), HABITS_ERR_HABIT_LOCKED,
               "parametros.campos");
    /* Sessões antigas continuam legíveis com o campo novo; a nova pode usá-lo. */
    CHECK_INT_EQ(hf_add(&e, u, st, "{\"data\":\"2026-12-20\",\"valor\":{\"itens\":[{\"nome\":\"Supino\","
                                   "\"valores\":{\"carga\":42,\"obs\":\"leve\"}}]}}",
                        NULL),
                 HABITS_OK);
    json_value *out = NULL;
    CHECK_INT_EQ(habits_entries(e.h, u, st, NULL, NULL, &out), HABITS_OK);
    CHECK_INT_EQ(json_array_len(json_object_get(out, "registros")), 2);
    json_free(out);
    CHECK(hf_same_after_forget(&e, u));
    hf_close(&e);
}
