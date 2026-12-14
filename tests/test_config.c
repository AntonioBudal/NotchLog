/*
 * test_config.c — configuração do usuário sem servidor: padrão, JSON ↔ struct, gravação e
 * leitura (config_core), validação estrita do PUT (config_put) e leitura tolerante a
 * referências removidas do conteúdo (config_load_fallback).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "content.h"
#include "content_fixture.h"
#include "fixtures.h"
#include "harness.h"

typedef struct {
    char *cdir;
    content *c;
    char *base;
    char dir[128];
    storage *st;
    char id[STORAGE_ID_LEN + 1];
    char path[256];
} cenv;

static int cenv_open(cenv *e) {
    memset(e, 0, sizeof *e);
    char err[512];
    e->cdir = cf_dir_new();
    if (e->cdir == NULL || content_load(e->cdir, &e->c, err, sizeof err) != 0) return -1;
    e->base = fx_data_dir_new();
    if (e->base == NULL) return -1;
    snprintf(e->dir, sizeof e->dir, "%s/d", e->base);
    if (storage_open(e->dir, NULL, &e->st, NULL, err, sizeof err) != 0) return -1;
    if (storage_new_id(e->id) != 0 || storage_user_create(e->st, e->id) != 0) return -1;
    snprintf(e->path, sizeof e->path, "%s/users/%s/config.json", e->dir, e->id);
    return 0;
}

static void cenv_close(cenv *e) {
    storage_close(e->st);
    if (e->base) fx_rm_tree(e->base);
    free(e->base);
    content_free(e->c);
    cf_free(e->cdir);
    memset(e, 0, sizeof *e);
}

static char *to_text(const content *c, const user_config *u) {
    json_value *d = config_to_json(c, u);
    char *s = d ? json_serialize(d, NULL) : NULL;
    json_free(d);
    return s;
}

static const char DEFAULT_JSON[] =
    "{\"v\":1,\"areas\":["
    "{\"id\":\"tarefas\",\"visivel\":true,\"visualizacao\":\"lista\"},"
    "{\"id\":\"projetos\",\"visivel\":true,\"visualizacao\":\"lista\"},"
    "{\"id\":\"habitos_criar\",\"visivel\":true,\"visualizacao\":\"lista\"},"
    "{\"id\":\"habitos_perder\",\"visivel\":true,\"visualizacao\":\"lista\"}],"
    "\"visualizacoes_habitos\":{},"
    "\"tema\":{\"paleta\":\"claro\",\"fonte\":\"sistema\",\"densidade\":\"compacta\"},"
    "\"quiz_concluido\":false,\"quiz_respostas\":{}}";

/* load sob o lock, com log capturado em *logtxt (posse do chamador: free). */
static config_result load_locked(cenv *e, user_config *u, bool *exists, char **logtxt) {
    size_t ll = 0;
    char *lb = NULL;
    FILE *log = open_memstream(&lb, &ll);
    storage_user_lock(e->st, e->id);
    config_result r = config_load(e->c, e->st, e->id, log, u, exists);
    storage_user_unlock(e->st, e->id);
    fclose(log);
    if (logtxt) *logtxt = lb;
    else free(lb);
    return r;
}

SUITE(config_core) {
    cenv e;
    if (cenv_open(&e) != 0) {
        CHECK(!"cenv_open falhou");
        cenv_close(&e);
        return;
    }
    user_config d;
    CHECK_INT_EQ(config_default(e.c, &d), 0);
    for (int i = 0; i < AREA_COUNT; i++) {
        CHECK_INT_EQ(d.ordem[i], i);
        CHECK(d.visivel[i]);
        CHECK_INT_EQ(d.vis[i], VIEW_LISTA);
    }
    CHECK_INT_EQ(d.paleta, 0);
    CHECK_INT_EQ(d.fonte, 0);
    CHECK_INT_EQ(d.densidade, DENS_COMPACTA);
    CHECK(!d.quiz_concluido);
    CHECK_INT_EQ(d.n_habitos, 0);
    char *s = to_text(e.c, &d);
    CHECK_STR_EQ(s, DEFAULT_JSON);
    free(s);
    CHECK_INT_EQ(config_validate(&d), CONFIG_OK);

    /* Sem arquivo: padrão, exists = false, nada criado. */
    user_config u;
    bool exists = true;
    CHECK_INT_EQ(load_locked(&e, &u, &exists, NULL), CONFIG_OK);
    CHECK(!exists);
    s = to_text(e.c, &u);
    CHECK_STR_EQ(s, DEFAULT_JSON);
    free(s);
    config_clear(&u);
    CHECK(fx_read_file(e.path, NULL) == NULL);

    /* Ida e volta save → load. */
    user_config w;
    CHECK_INT_EQ(config_copy(&d, &w), 0);
    w.ordem[0] = AREA_HABITOS_PERDER;
    w.ordem[3] = AREA_TAREFAS;
    w.visivel[AREA_PROJETOS] = false;
    w.vis[AREA_HABITOS_CRIAR] = VIEW_LINHA_TEMPO;
    w.paleta = 1;
    w.fonte = 1;
    w.densidade = DENS_ESPACADA;
    w.quiz_concluido = true;
    json_free(w.quiz_respostas);
    w.quiz_respostas = json_parse("{\"paleta\":\"escuro\"}", 19, NULL, NULL);
    w.habitos = calloc(2, sizeof *w.habitos);
    memcpy(w.habitos[0].id, "00000000000000aa", 17);
    w.habitos[0].vis = VIEW_CALENDARIO;
    memcpy(w.habitos[1].id, "00000000000000bb", 17);
    w.habitos[1].vis = VIEW_LINHA_TEMPO;
    w.n_habitos = 2;
    storage_user_lock(e.st, e.id);
    CHECK_INT_EQ(config_save(e.c, e.st, e.id, &w), CONFIG_OK);
    storage_user_unlock(e.st, e.id);
    CHECK_INT_EQ(load_locked(&e, &u, &exists, NULL), CONFIG_OK);
    CHECK(exists);
    char *a = to_text(e.c, &w), *b = to_text(e.c, &u);
    CHECK_STR_EQ(b, a);
    char *file = fx_read_file(e.path, NULL);
    CHECK_STR_EQ(file, a);
    CHECK(a != NULL && strstr(a, "\"visualizacoes_habitos\":{\"00000000000000aa\":\"calendario\","
                                 "\"00000000000000bb\":\"linha_tempo\"}") != NULL);
    free(file);
    free(a);
    free(b);
    config_clear(&u);
    config_clear(&w);

    /* Ilegível: erro, aviso com o id e arquivo intacto. */
    static const char *const bad[] = {
        "nao e json",
        "{\"v\":2,\"areas\":[]}",
        "{\"v\":1,\"areas\":[{\"id\":\"tarefas\",\"visivel\":true,\"visualizacao\":\"lista\"},"
        "{\"id\":\"tarefas\",\"visivel\":true,\"visualizacao\":\"lista\"},"
        "{\"id\":\"habitos_criar\",\"visivel\":true,\"visualizacao\":\"lista\"},"
        "{\"id\":\"habitos_perder\",\"visivel\":true,\"visualizacao\":\"lista\"}],"
        "\"visualizacoes_habitos\":{},\"tema\":{\"paleta\":\"claro\",\"fonte\":\"sistema\","
        "\"densidade\":\"compacta\"},\"quiz_concluido\":false,\"quiz_respostas\":{}}",
        "{\"v\":1,\"areas\":[{\"id\":\"tarefas\",\"visivel\":true,\"visualizacao\":\"lista\"},"
        "{\"id\":\"diario\",\"visivel\":true,\"visualizacao\":\"lista\"},"
        "{\"id\":\"habitos_criar\",\"visivel\":true,\"visualizacao\":\"lista\"},"
        "{\"id\":\"habitos_perder\",\"visivel\":true,\"visualizacao\":\"lista\"}],"
        "\"visualizacoes_habitos\":{},\"tema\":{\"paleta\":\"claro\",\"fonte\":\"sistema\","
        "\"densidade\":\"compacta\"},\"quiz_concluido\":false,\"quiz_respostas\":{}}",
        "{\"v\":1,\"areas\":[{\"id\":\"tarefas\",\"visivel\":true,\"visualizacao\":\"lista\"},"
        "{\"id\":\"projetos\",\"visivel\":true,\"visualizacao\":\"lista\"},"
        "{\"id\":\"habitos_criar\",\"visivel\":true,\"visualizacao\":\"lista\"},"
        "{\"id\":\"habitos_perder\",\"visivel\":true,\"visualizacao\":\"lista\"}],"
        "\"visualizacoes_habitos\":{\"0123456789abcde\":\"lista\"},\"tema\":{\"paleta\":\"claro\","
        "\"fonte\":\"sistema\",\"densidade\":\"compacta\"},\"quiz_concluido\":false,"
        "\"quiz_respostas\":{}}",
        "{\"v\":1,\"areas\":[{\"id\":\"tarefas\",\"visivel\":false,\"visualizacao\":\"lista\"},"
        "{\"id\":\"projetos\",\"visivel\":false,\"visualizacao\":\"lista\"},"
        "{\"id\":\"habitos_criar\",\"visivel\":false,\"visualizacao\":\"lista\"},"
        "{\"id\":\"habitos_perder\",\"visivel\":false,\"visualizacao\":\"lista\"}],"
        "\"visualizacoes_habitos\":{},\"tema\":{\"paleta\":\"claro\",\"fonte\":\"sistema\","
        "\"densidade\":\"compacta\"},\"quiz_concluido\":false,\"quiz_respostas\":{}}",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK_INT_EQ(fx_write_file(e.path, bad[i], strlen(bad[i])), 0);
        char *log = NULL;
        CHECK_INT_EQ(load_locked(&e, &u, &exists, &log), CONFIG_ERR_UNREADABLE);
        CHECK(u.quiz_respostas == NULL);
        CHECK(log != NULL && strstr(log, e.id) != NULL && strstr(log, "ilegível") != NULL);
        size_t n = 0;
        char *after = fx_read_file(e.path, &n);
        CHECK(after != NULL && n == strlen(bad[i]) && memcmp(after, bad[i], n) == 0);
        free(after);
        free(log);
    }
    config_clear(&d);
    cenv_close(&e);
}

/* config_from_put sobre text; confere código e campo. */
static void put_case(cenv *e, const char *file, int line, const char *text, config_result want,
                     const char *campo_want) {
    json_value *body = json_parse(text, strlen(text), NULL, NULL);
    user_config u;
    char fb[96];
    const char *campo = "(não definido)";
    config_result r = config_from_put(e->c, body, &u, fb, sizeof fb, &campo);
    harness_checks += 2;
    if (r != want) harness_fail_int(file, line, "config_from_put", r, want);
    if (!harness_str_eq(campo, campo_want)) harness_fail_str(file, line, "campo", campo, campo_want);
    if (r == CONFIG_OK) config_clear(&u);
    json_free(body);
}
#define PUT_CASE(e, text, want, campo) put_case(e, __FILE__, __LINE__, text, want, campo)

#define AREAS_OK                                                                           \
    "[{\"id\":\"habitos_criar\",\"visivel\":true,\"visualizacao\":\"calendario\"},"         \
    "{\"id\":\"tarefas\",\"visivel\":true,\"visualizacao\":\"lista\"},"                    \
    "{\"id\":\"projetos\",\"visivel\":false,\"visualizacao\":\"lista\"},"                  \
    "{\"id\":\"habitos_perder\",\"visivel\":true,\"visualizacao\":\"linha_tempo\"}]"
#define TEMA_OK "{\"paleta\":\"escuro\",\"fonte\":\"mono\",\"densidade\":\"espacada\"}"
#define BODY(areas, hv, tema) \
    "{\"areas\":" areas ",\"visualizacoes_habitos\":" hv ",\"tema\":" tema "}"

SUITE(config_put) {
    cenv e;
    if (cenv_open(&e) != 0) {
        CHECK(!"cenv_open falhou");
        cenv_close(&e);
        return;
    }
    /* Válido; quiz_*, v e extras ignorados. */
    const char *ok = "{\"v\":7,\"quiz_concluido\":true,\"quiz_respostas\":{\"a\":1},\"x\":[],"
                     "\"areas\":" AREAS_OK ",\"visualizacoes_habitos\":{\"00000000000000ff\":"
                     "\"lista\",\"0000000000000001\":\"calendario\"},\"tema\":" TEMA_OK "}";
    json_value *body = json_parse(ok, strlen(ok), NULL, NULL);
    user_config u;
    char fb[96];
    const char *campo = NULL;
    CHECK_INT_EQ(config_from_put(e.c, body, &u, fb, sizeof fb, &campo), CONFIG_OK);
    json_free(body);
    char *s = to_text(e.c, &u);
    CHECK_STR_EQ(s, "{\"v\":1,\"areas\":" AREAS_OK ",\"visualizacoes_habitos\":{"
                    "\"0000000000000001\":\"calendario\",\"00000000000000ff\":\"lista\"},"
                    "\"tema\":" TEMA_OK ",\"quiz_concluido\":false,\"quiz_respostas\":{}}");
    free(s);
    config_clear(&u);

    /* invalid_body. */
    PUT_CASE(&e, "[1]", CONFIG_ERR_INVALID_BODY, NULL);
    PUT_CASE(&e, "{\"visualizacoes_habitos\":{},\"tema\":" TEMA_OK "}", CONFIG_ERR_INVALID_BODY,
             "areas");
    PUT_CASE(&e, BODY(AREAS_OK, "{}", "\"escuro\""), CONFIG_ERR_INVALID_BODY, "tema");
    PUT_CASE(&e, BODY(AREAS_OK, "[]", TEMA_OK), CONFIG_ERR_INVALID_BODY, "visualizacoes_habitos");
    PUT_CASE(&e, BODY(AREAS_OK, "{}", "{\"paleta\":1,\"fonte\":\"mono\",\"densidade\":\"compacta\"}"),
             CONFIG_ERR_INVALID_BODY, "tema.paleta");
    /* invalid_areas. */
    PUT_CASE(&e, BODY("[{\"id\":\"tarefas\",\"visivel\":true,\"visualizacao\":\"lista\"},"
                      "{\"id\":\"projetos\",\"visivel\":true,\"visualizacao\":\"lista\"},"
                      "{\"id\":\"habitos_criar\",\"visivel\":true,\"visualizacao\":\"lista\"}]",
                      "{}", TEMA_OK), CONFIG_ERR_INVALID_AREAS, "areas");
    PUT_CASE(&e, BODY("[]", "{}", TEMA_OK), CONFIG_ERR_INVALID_AREAS, "areas");
    PUT_CASE(&e, BODY("[{\"id\":\"tarefas\",\"visivel\":true,\"visualizacao\":\"lista\"},"
                      "{\"id\":\"projetos\",\"visivel\":true,\"visualizacao\":\"lista\"},"
                      "{\"id\":\"habitos_criar\",\"visivel\":true,\"visualizacao\":\"lista\"},"
                      "{\"id\":\"diario\",\"visivel\":true,\"visualizacao\":\"lista\"}]",
                      "{}", TEMA_OK), CONFIG_ERR_INVALID_AREAS, "areas[3].id");
    PUT_CASE(&e, BODY("[{\"id\":\"tarefas\",\"visivel\":true,\"visualizacao\":\"lista\"},"
                      "{\"id\":\"projetos\",\"visivel\":true,\"visualizacao\":\"lista\"},"
                      "{\"id\":\"tarefas\",\"visivel\":true,\"visualizacao\":\"lista\"},"
                      "{\"id\":\"habitos_perder\",\"visivel\":true,\"visualizacao\":\"lista\"}]",
                      "{}", TEMA_OK), CONFIG_ERR_INVALID_AREAS, "areas[2].id");
    PUT_CASE(&e, BODY("[{\"id\":\"tarefas\",\"visivel\":false,\"visualizacao\":\"lista\"},"
                      "{\"id\":\"projetos\",\"visivel\":false,\"visualizacao\":\"lista\"},"
                      "{\"id\":\"habitos_criar\",\"visivel\":false,\"visualizacao\":\"lista\"},"
                      "{\"id\":\"habitos_perder\",\"visivel\":false,\"visualizacao\":\"lista\"}]",
                      "{}", TEMA_OK), CONFIG_ERR_INVALID_AREAS, "areas");
    PUT_CASE(&e, BODY("[{\"id\":\"tarefas\",\"visivel\":\"sim\",\"visualizacao\":\"lista\"},"
                      "{\"id\":\"projetos\",\"visivel\":true,\"visualizacao\":\"lista\"},"
                      "{\"id\":\"habitos_criar\",\"visivel\":true,\"visualizacao\":\"lista\"},"
                      "{\"id\":\"habitos_perder\",\"visivel\":true,\"visualizacao\":\"lista\"}]",
                      "{}", TEMA_OK), CONFIG_ERR_INVALID_AREAS, "areas[0].visivel");
    /* invalid_view. */
    PUT_CASE(&e, BODY("[{\"id\":\"tarefas\",\"visivel\":true,\"visualizacao\":\"calendario\"},"
                      "{\"id\":\"projetos\",\"visivel\":true,\"visualizacao\":\"lista\"},"
                      "{\"id\":\"habitos_criar\",\"visivel\":true,\"visualizacao\":\"lista\"},"
                      "{\"id\":\"habitos_perder\",\"visivel\":true,\"visualizacao\":\"lista\"}]",
                      "{}", TEMA_OK), CONFIG_ERR_INVALID_VIEW, "areas[0].visualizacao");
    PUT_CASE(&e, BODY(AREAS_OK, "{\"0000000000000001\":\"grade\"}", TEMA_OK),
             CONFIG_ERR_INVALID_VIEW, "visualizacoes_habitos.0000000000000001");
    PUT_CASE(&e, BODY(AREAS_OK, "{\"000000000000000A\":\"lista\"}", TEMA_OK),
             CONFIG_ERR_INVALID_VIEW, "visualizacoes_habitos");
    {
        size_t cap = 64 + 1025 * 32 + 512;
        char *big = malloc(cap);
        size_t o = (size_t)snprintf(big, cap, "{\"areas\":" AREAS_OK ",\"tema\":" TEMA_OK
                                              ",\"visualizacoes_habitos\":{");
        for (int i = 0; i < 1025; i++)
            o += (size_t)snprintf(big + o, cap - o, "%s\"%016x\":\"lista\"", i ? "," : "", i);
        snprintf(big + o, cap - o, "}}");
        PUT_CASE(&e, big, CONFIG_ERR_INVALID_VIEW, "visualizacoes_habitos");
        free(big);
    }
    /* invalid_palette / font / density. */
    PUT_CASE(&e, BODY(AREAS_OK, "{}", "{\"paleta\":\"sepia\",\"fonte\":\"mono\",\"densidade\":\"compacta\"}"),
             CONFIG_ERR_INVALID_PALETTE, "tema.paleta");
    PUT_CASE(&e, BODY(AREAS_OK, "{}", "{\"paleta\":\"claro\",\"fonte\":\"comic\",\"densidade\":\"compacta\"}"),
             CONFIG_ERR_INVALID_FONT, "tema.fonte");
    PUT_CASE(&e, BODY(AREAS_OK, "{}", "{\"paleta\":\"claro\",\"fonte\":\"mono\",\"densidade\":\"media\"}"),
             CONFIG_ERR_INVALID_DENSITY, "tema.densidade");
    /* Primeiro erro vence (áreas antes de paleta; visualização antes de fonte). */
    PUT_CASE(&e, BODY("[]", "{}", "{\"paleta\":\"sepia\",\"fonte\":\"x\",\"densidade\":\"y\"}"),
             CONFIG_ERR_INVALID_AREAS, "areas");
    PUT_CASE(&e, BODY(AREAS_OK, "{\"0000000000000001\":\"grade\"}",
                      "{\"paleta\":\"sepia\",\"fonte\":\"x\",\"densidade\":\"y\"}"),
             CONFIG_ERR_INVALID_VIEW, "visualizacoes_habitos.0000000000000001");
    PUT_CASE(&e, BODY(AREAS_OK, "{}", "{\"paleta\":\"sepia\",\"fonte\":\"x\",\"densidade\":\"y\"}"),
             CONFIG_ERR_INVALID_PALETTE, "tema.paleta");
    CHECK_STR_EQ(config_result_code(CONFIG_ERR_INVALID_VIEW), "invalid_view");
    CHECK_STR_EQ(config_result_code(CONFIG_ERR_UNREADABLE), "config_unreadable");
    cenv_close(&e);
}

SUITE(config_load_fallback) {
    cenv e;
    if (cenv_open(&e) != 0) {
        CHECK(!"cenv_open falhou");
        cenv_close(&e);
        return;
    }
    static const char doc[] =
        "{\"v\":1,\"areas\":["
        "{\"id\":\"habitos_criar\",\"visivel\":true,\"visualizacao\":\"grade\"},"
        "{\"id\":\"tarefas\",\"visivel\":true,\"visualizacao\":\"lista\"},"
        "{\"id\":\"projetos\",\"visivel\":false,\"visualizacao\":\"lista\"},"
        "{\"id\":\"habitos_perder\",\"visivel\":true,\"visualizacao\":\"calendario\"}],"
        "\"visualizacoes_habitos\":{\"0000000000000002\":\"mosaico\","
        "\"0000000000000001\":\"linha_tempo\"},"
        "\"tema\":{\"paleta\":\"sepia\",\"fonte\":\"comic\",\"densidade\":\"media\"},"
        "\"quiz_concluido\":true,\"quiz_respostas\":{\"paleta\":\"sepia\"},\"futuro\":1}";
    CHECK_INT_EQ(fx_write_file(e.path, doc, strlen(doc)), 0);
    user_config u;
    bool exists = false;
    char *log = NULL;
    CHECK_INT_EQ(load_locked(&e, &u, &exists, &log), CONFIG_OK);
    CHECK(exists);
    char *s = to_text(e.c, &u);
    CHECK_STR_EQ(s, "{\"v\":1,\"areas\":["
                    "{\"id\":\"habitos_criar\",\"visivel\":true,\"visualizacao\":\"lista\"},"
                    "{\"id\":\"tarefas\",\"visivel\":true,\"visualizacao\":\"lista\"},"
                    "{\"id\":\"projetos\",\"visivel\":false,\"visualizacao\":\"lista\"},"
                    "{\"id\":\"habitos_perder\",\"visivel\":true,\"visualizacao\":\"calendario\"}],"
                    "\"visualizacoes_habitos\":{\"0000000000000001\":\"linha_tempo\"},"
                    "\"tema\":{\"paleta\":\"claro\",\"fonte\":\"sistema\",\"densidade\":\"compacta\"},"
                    "\"quiz_concluido\":true,\"quiz_respostas\":{\"paleta\":\"sepia\"}}");
    free(s);
    CHECK(log != NULL && strstr(log, e.id) != NULL);
    CHECK(log != NULL && strstr(log, "paleta desconhecida \"sepia\"") != NULL);
    CHECK(log != NULL && strstr(log, "fonte desconhecida \"comic\"") != NULL);
    CHECK(log != NULL && strstr(log, "densidade desconhecida \"media\"") != NULL);
    CHECK(log != NULL && strstr(log, "\"grade\"") != NULL && strstr(log, "\"mosaico\"") != NULL);
    free(log);
    size_t n = 0;
    char *after = fx_read_file(e.path, &n);
    CHECK(after != NULL && n == strlen(doc) && memcmp(after, doc, n) == 0);
    free(after);
    config_clear(&u);
    cenv_close(&e);
}
