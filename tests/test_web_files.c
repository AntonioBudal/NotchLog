/*
 * test_web_files.c — os arquivos reais de web/ (specs/006-ui-shell-auth-quiz/research.md, R9).
 *
 * web_refs: a extração e a resolução de referências, com trechos bons e ruins, para que a suíte
 * seguinte não passe por deixar de encontrar algo.
 * web_files: percorre web/ e, para cada .html, .css e .js, confere com o servidor real:
 *   1. 200, tipo de conteúdo e corpo idêntico ao arquivo;
 *   2. toda referência é local e responde 200;
 *   3. nenhum endereço externo;
 *   4. .css sem cor literal, sem @import, animação, gradiente nem sombra, e font-family só por
 *      var(--font-...);
 *   5. .js sem cor literal nem `style=`: as cores vêm das classes de web/css/;
 *   6. toda chave literal de texto ('ui.…', 'erro.…', 'hoje.…' etc.) existe em strings.json. Por
 *      isso, atributos de template não podem ser só uma expressão como "habito.id".
 * web_final: a tela de espera das primeiras versões, seu texto e suas referências não existem mais.
 * web_measures: todo tipo de medida do servidor tem módulo em web/js/measures/, importado e listado
 * em index.js, e o texto medida.<nome>.
 * web_visualizations: a tabela de web/js/visualizations/index.js atende o servidor e os tipos de
 * medida (specs/008-ui-charts-svg/research.md, R14).
 *
 * readme: README.md não cita specs/, e todo caminho entre crases sob src/, web/, tests/, content/ ou
 * third_party/ existe; padrões com `*`, `<` ou `…` ficam de fora.
 *
 * Limites da extração: atributos HTML sem aspas não são vistos, e comentários não são pulados.
 */
#include <dirent.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "config.h"
#include "content.h"
#include "fixtures.h"
#include "harness.h"
#include "measures.h"
#include "net_util.h"
#include "server.h"

#define REFS_MAX 64
#define REF_LEN 256
#define WEB_ROOT "web"
#define VUE_PATH "/vendor/vue.esm-browser.prod.js"

typedef struct {
    char alvo[REF_LEN];
    bool modulo; /* veio de from/import: o navegador exige "/", "./" ou "../" no início */
} referencia;

typedef enum { REF_IGNORADA, REF_LOCAL, REF_EXTERNA } ref_tipo;

/* ------------------------------------------------------------------------------------ */
/* Funções puras                                                                        */

static bool espaco(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static const char *pula_espacos(const char *p) {
    while (espaco(*p)) p++;
    return p;
}

/* true se c pode anteceder uma palavra-chave. Exclui '-' (`data-src`); aceita '.'
 * (`el.src = '...'`) e ':' (`background:url(...)`). */
static bool fronteira(char c) {
    return !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
             c == '_' || c == '$' || c == '-');
}

/* p logo depois da palavra-chave: devolve o início do valor e o delimitador final em *fim, ou
 * NULL se não é uma referência. */
static const char *inicio_valor(const char *palavra, const char *p, char *fim) {
    if (strcmp(palavra, "url") == 0) {
        if (*p != '(') return NULL;
        p = pula_espacos(p + 1);
        if (*p != '"' && *p != '\'') {
            *fim = ')';
            return p;
        }
    } else {
        p = pula_espacos(p);
        if (strcmp(palavra, "src") == 0 || strcmp(palavra, "href") == 0) {
            if (*p != '=') return NULL;
            p = pula_espacos(p + 1);
        } else if (strcmp(palavra, "import") == 0 && *p == '(') {
            p = pula_espacos(p + 1);
        }
        if (*p != '"' && *p != '\'') return NULL;
    }
    *fim = *p;
    return p + 1;
}

/* Preenche refs com os alvos de from, import, src, href e url( na ordem do texto. Devolve
 * quantos encontrou; mais que max, ou um alvo que não cabe, devolve max + 1 (erro). */
static size_t extrair_referencias(const char *texto, referencia *refs, size_t max) {
    static const char *const palavras[] = {"from", "import", "src", "href", "url"};
    size_t n = 0;
    for (const char *p = texto; *p; p++) {
        if (p > texto && !fronteira(p[-1])) continue;
        for (size_t i = 0; i < sizeof palavras / sizeof palavras[0]; i++) {
            size_t len = strlen(palavras[i]);
            if (strncmp(p, palavras[i], len) != 0) continue;
            bool atributo = i == 2 || i == 3;
            if (atributo && p > texto && p[-1] == ':') continue; /* `:href="expressão"` do Vue */
            char fim;
            const char *v = inicio_valor(palavras[i], p + len, &fim);
            const char *e = v ? strchr(v, fim) : NULL;
            if (e == NULL) continue;
            size_t tam = (size_t)(e - v);
            while (fim == ')' && tam > 0 && espaco(v[tam - 1])) tam--;
            if (n == max || tam >= REF_LEN) return max + 1;
            memcpy(refs[n].alvo, v, tam);
            refs[n].alvo[tam] = '\0';
            refs[n].modulo = i < 2;
            n++;
            p = e;
            break;
        }
    }
    return n;
}

/* Ignoradas: vazia, "#..." e "data:". Externas: "//host" ou qualquer outro esquema. */
static ref_tipo classificar(const char *alvo) {
    if (*alvo == '\0' || *alvo == '#' || strncmp(alvo, "data:", 5) == 0) return REF_IGNORADA;
    if (strncmp(alvo, "//", 2) == 0) return REF_EXTERNA;
    size_t antes = strcspn(alvo, ":/?#");
    return alvo[antes] == ':' ? REF_EXTERNA : REF_LOCAL;
}

/* Resolve alvo a partir do caminho de origem ("/js/App.js"), sem query nem fragmento.
 * false se sair da raiz ou não couber em out. */
static bool resolver(const char *origem, const char *alvo, char out[REF_LEN]) {
    char junto[2 * REF_LEN];
    size_t base = 0;
    if (alvo[0] != '/') base = (size_t)(strrchr(origem, '/') - origem) + 1;
    int w = snprintf(junto, sizeof junto, "%.*s%.*s", (int)base, origem,
                     (int)strcspn(alvo, "?#"), alvo);
    if (w < 0 || (size_t)w >= REF_LEN) return false;

    size_t n = 0;
    for (const char *p = junto; *p;) {
        while (*p == '/') p++;
        size_t len = strcspn(p, "/");
        if (len == 0) break;
        if (len == 2 && strncmp(p, "..", 2) == 0) {
            if (n == 0) return false;
            while (out[--n] != '/') {}
        } else if (!(len == 1 && *p == '.')) {
            out[n++] = '/';
            memcpy(out + n, p, len);
            n += len;
        }
        p += len;
    }
    if (n == 0) out[n++] = '/';
    out[n] = '\0';
    return true;
}

/* ------------------------------------------------------------------------------------ */
/* web_refs                                                                             */

static void espera_refs(const char *texto, size_t n, const char *const *alvos) {
    referencia refs[REFS_MAX];
    size_t obtido = extrair_referencias(texto, refs, REFS_MAX);
    CHECK_INT_EQ(obtido, n);
    if (obtido != n) CHECK_STR_EQ(texto, "(trecho que falhou)");
    for (size_t i = 0; i < n && i < obtido; i++) CHECK_STR_EQ(refs[i].alvo, alvos[i]);
}

#define ESPERA(texto, ...)                                                                \
    do {                                                                                  \
        static const char *const alvos_[] = {__VA_ARGS__};                                \
        espera_refs(texto, sizeof alvos_ / sizeof alvos_[0], alvos_);                      \
    } while (0)

static void espera_caminho(const char *origem, const char *alvo, const char *esperado) {
    char out[REF_LEN];
    bool ok = resolver(origem, alvo, out);
    CHECK_STR_EQ(ok ? out : NULL, esperado);
}

SUITE(web_refs) {
    /* Módulos: aspas simples e duplas, várias linhas, só efeito, dinâmico, minificado. */
    ESPERA("import { a } from './a.js';", "./a.js");
    ESPERA("import {\n  a,\n  b,\n} from \"../b.js\";", "../b.js");
    ESPERA("import './efeito.js';\nimport C from '../../c.js';", "./efeito.js", "../../c.js");
    ESPERA("const m = await import( './d.js' );", "./d.js");
    ESPERA("export{x}from\"/e.js\";", "/e.js");
    ESPERA("img.src = '/f.svg';", "/f.svg");

    /* HTML e CSS. */
    ESPERA("<link rel=\"icon\" href=\"data:,\"><script src='/js/main.js'></script>", "data:,",
           "/js/main.js");
    ESPERA("<a href=\"#/hoje\">x</a><a href = \"https://exemplo.org/x\">y</a>", "#/hoje",
           "https://exemplo.org/x");
    ESPERA("<script src=\"//cdn.exemplo.org/v.js\"></script>", "//cdn.exemplo.org/v.js");
    ESPERA("a{b:url(x.png)}c{d:url( \"../y.png\" )}e{f:url( 'z.png' )}g{h:url( w.png )}", "x.png",
           "../y.png", "z.png", "w.png");
    ESPERA("@import url(\"q.css\");\n@import 'r.css';", "q.css", "r.css");

    /* Não são referências. */
    espera_refs("", 0, NULL);
    espera_refs("const x = 1; // sem nada", 0, NULL);
    espera_refs("<a :href=\"'#/' + nome\" data-src=\"x\">", 0, NULL);
    espera_refs("Array.from(lista); important('x'); curl('x'); if (href == 'x') {}", 0, NULL);
    espera_refs("import { sem, fim } from './nunca", 0, NULL);

    /* Excesso é erro, nunca silêncio. */
    referencia poucas[1];
    CHECK_INT_EQ(extrair_referencias("import 'a'; import 'b';", poucas, 1), 2);

    /* Só from/import são módulos. */
    referencia duas[2];
    CHECK_INT_EQ(extrair_referencias("import 'vue'; a.src = 'x.js'", duas, 2), 2);
    CHECK(duas[0].modulo);
    CHECK(!duas[1].modulo);

    CHECK_INT_EQ(classificar(""), REF_IGNORADA);
    CHECK_INT_EQ(classificar("#/hoje"), REF_IGNORADA);
    CHECK_INT_EQ(classificar("data:,"), REF_IGNORADA);
    CHECK_INT_EQ(classificar("https://exemplo.org/a.js"), REF_EXTERNA);
    CHECK_INT_EQ(classificar("http://exemplo.org"), REF_EXTERNA);
    CHECK_INT_EQ(classificar("//exemplo.org/a.js"), REF_EXTERNA);
    CHECK_INT_EQ(classificar("mailto:a@b"), REF_EXTERNA);
    CHECK_INT_EQ(classificar("/js/main.js"), REF_LOCAL);
    CHECK_INT_EQ(classificar("../api.js?v=1:2"), REF_LOCAL);

    espera_caminho("/js/views/A.js", "../api.js", "/js/api.js");
    espera_caminho("/js/views/A.js", "./B.js?v=1", "/js/views/B.js");
    espera_caminho("/index.html", "css/base.css", "/css/base.css");
    espera_caminho("/css/base.css", "/vendor/v.js#x", "/vendor/v.js");
    espera_caminho("/index.html", "/", "/");
    espera_caminho("/js/a.js", "../../fora.js", NULL);
}

/* ------------------------------------------------------------------------------------ */
/* web_files                                                                            */

/* CHECK com mensagem formatada: a falha cita o arquivo e o trecho. */
__attribute__((format(printf, 2, 3))) static void confere(bool ok, const char *fmt, ...) {
    harness_checks++;
    if (ok) return;
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    harness_fail(__FILE__, __LINE__, msg);
}

typedef struct {
    uint16_t port;
    const content *ct;
    size_t html, css, js;
} contexto;

/* Devolve a resposta (posse do chamador: net_response_free), ou NULL. */
static net_response *pedir(uint16_t port, const char *caminho) {
    char r[REF_LEN + 64];
    snprintf(r, sizeof r, "GET %s HTTP/1.1\r\nHost: localhost\r\n\r\n", caminho);
    return net_request_str(port, r);
}

static void confere_entrega(uint16_t port, const char *caminho, const char *mime,
                            const char *bytes, size_t len) {
    net_response *r = pedir(port, caminho);
    confere(r != NULL && r->status == 200, "%s: status %d, esperado 200", caminho,
            r ? r->status : 0);
    if (r != NULL && r->status == 200) {
        const char *tipo = net_header(r, "Content-Type");
        confere(tipo != NULL && strcmp(tipo, mime) == 0, "%s: tipo \"%s\", esperado \"%s\"",
                caminho, tipo ? tipo : "", mime);
        confere(r->body_len == len && memcmp(r->body, bytes, len) == 0,
                "%s: corpo diferente do arquivo", caminho);
    }
    net_response_free(r);
}

static void confere_referencias(const contexto *cx, const char *caminho, const char *texto) {
    referencia refs[REFS_MAX];
    size_t n = extrair_referencias(texto, refs, REFS_MAX);
    confere(n <= REFS_MAX, "%s: referências demais ou longas demais para a suíte", caminho);
    if (n > REFS_MAX) return;
    for (size_t i = 0; i < n; i++) {
        const char *alvo = refs[i].alvo;
        ref_tipo tipo = classificar(alvo);
        confere(tipo != REF_EXTERNA, "%s: referência externa \"%s\"", caminho, alvo);
        if (tipo != REF_LOCAL) continue;
        confere(!refs[i].modulo || alvo[0] == '/' || strncmp(alvo, "./", 2) == 0 ||
                    strncmp(alvo, "../", 3) == 0,
                "%s: módulo \"%s\" sem \"/\", \"./\" ou \"../\"", caminho, alvo);
        char destino[REF_LEN];
        bool ok = resolver(caminho, alvo, destino);
        confere(ok, "%s: referência \"%s\" sai de web/", caminho, alvo);
        if (!ok) continue;
        net_response *r = pedir(cx->port, destino);
        confere(r != NULL && r->status == 200, "%s: referência \"%s\" (%s) responde %d", caminho,
                alvo, destino, r ? r->status : 0);
        net_response_free(r);
    }
}

/* Qualquer endereço externo, também fora de referências (pedidos, estilos, textos). */
static void confere_sem_externos(const char *caminho, const char *texto) {
    static const char *const proibidos[] = {"http://", "https://", "'//", "\"//", "`//", "(//"};
    for (size_t i = 0; i < sizeof proibidos / sizeof proibidos[0]; i++)
        confere(strstr(texto, proibidos[i]) == NULL, "%s: endereço externo (%s)", caminho,
                proibidos[i]);
}

/* Troca os comentários do CSS por espaços, no próprio buffer. */
static void apagar_comentarios(char *css) {
    for (char *p = css; (p = strstr(p, "/*")) != NULL;) {
        char *e = strstr(p + 2, "*/");
        char *fim = e ? e + 2 : p + strlen(p);
        memset(p, ' ', (size_t)(fim - p));
        p = fim;
    }
}

static void confere_estilos(const char *caminho, char *css) {
    static const char *const proibidos[] = {"#", "rgb", "hsl", "@import", "@keyframes",
                                            "animation", "gradient"};
    apagar_comentarios(css);
    for (size_t i = 0; i < sizeof proibidos / sizeof proibidos[0]; i++)
        confere(strstr(css, proibidos[i]) == NULL, "%s: \"%s\" não é permitido", caminho,
                proibidos[i]);
    for (const char *p = css; (p = strstr(p, "font-family")) != NULL;) {
        p = pula_espacos(p + strlen("font-family"));
        if (*p == ':') p = pula_espacos(p + 1);
        confere(strncmp(p, "var(--font-", 11) == 0, "%s: font-family fora dos tokens: %.40s",
                caminho, p);
    }
    for (const char *p = css; (p = strstr(p, "box-shadow")) != NULL;) {
        p = pula_espacos(p + strlen("box-shadow"));
        if (*p == ':') p = pula_espacos(p + 1);
        size_t len = strncmp(p, "none", 4) == 0 ? 4 : 0;
        const char *fim = pula_espacos(p + len);
        confere(len > 0 && (*fim == ';' || *fim == '}'), "%s: box-shadow não é permitido: %.40s",
                caminho, p);
    }
}

/* Chaves inteiras entre aspas; 'area.' + id, 'habito.dia_' + dia e semelhantes ficam para o
 * checklist manual. */
static void confere_textos(const contexto *cx, const char *caminho, const char *js) {
    static const char *const prefixos[] = {"ui.",   "erro.",   "quiz.",  "app.",
                                           "hoje.", "habito.", "medida.",
                                           "visualizacao.", "historico.", "projeto.", "tarefa."};
    for (const char *p = js; *p; p++) {
        if (*p != '\'' && *p != '"') continue;
        for (size_t i = 0; i < sizeof prefixos / sizeof prefixos[0]; i++) {
            size_t pre = strlen(prefixos[i]);
            if (strncmp(p + 1, prefixos[i], pre) != 0) continue;
            size_t len = strspn(p + 1, "abcdefghijklmnopqrstuvwxyz0123456789_.");
            if (len == pre || p[1 + len] != *p || len > CONTENT_KEY_MAX) continue;
            if (p[len] == '_') continue; /* prefixo de 'habito.dia_' + dia */
            char chave[CONTENT_KEY_MAX + 1];
            memcpy(chave, p + 1, len);
            chave[len] = '\0';
            confere(content_text(cx->ct, chave) != NULL,
                    "%s: texto \"%s\" ausente de content/strings.json", caminho, chave);
        }
    }
}

/* "#" seguido de exatamente 3 ou 6 dígitos hexadecimais, ou NULL. */
static const char *cor_hexadecimal(const char *js) {
    for (const char *p = js; (p = strchr(p, '#')) != NULL; p++) {
        size_t n = strspn(p + 1, "0123456789abcdefABCDEF");
        if ((n == 3 || n == 6) && fronteira(p[1 + n])) return p;
    }
    return NULL;
}

/* As cores ficam nas classes de web/css/: nem literais nem atributo de estilo no código. */
static void confere_sem_cor(const char *caminho, const char *js) {
    static const char *const proibidos[] = {"rgb", "hsl", "style="};
    const char *cor = cor_hexadecimal(js);
    confere(cor == NULL, "%s: cor literal %.7s", caminho, cor ? cor : "");
    for (size_t i = 0; i < sizeof proibidos / sizeof proibidos[0]; i++)
        confere(strstr(js, proibidos[i]) == NULL, "%s: \"%s\" não é permitido", caminho,
                proibidos[i]);
}

static bool termina_com(const char *s, const char *fim) {
    size_t a = strlen(s), b = strlen(fim);
    return a >= b && strcmp(s + a - b, fim) == 0;
}

static void confere_arquivo(contexto *cx, const char *arquivo) {
    const char *mime;
    bool css = termina_com(arquivo, ".css"), js = termina_com(arquivo, ".js");
    if (css) {
        mime = "text/css; charset=utf-8";
        cx->css++;
    } else if (js) {
        mime = "text/javascript; charset=utf-8";
        cx->js++;
    } else if (termina_com(arquivo, ".html")) {
        mime = "text/html; charset=utf-8";
        cx->html++;
    } else {
        return;
    }
    size_t len = 0;
    char *texto = fx_read_file(arquivo, &len);
    confere(texto != NULL, "%s: ilegível", arquivo);
    if (texto == NULL) return;
    const char *caminho = arquivo + strlen(WEB_ROOT);
    confere_entrega(cx->port, caminho, mime, texto, len);
    confere_referencias(cx, caminho, texto);
    confere_sem_externos(caminho, texto);
    if (js) {
        confere_textos(cx, caminho, texto);
        confere_sem_cor(caminho, texto);
    }
    if (css) confere_estilos(caminho, texto); /* altera texto: por último */
    free(texto);
}

static void percorrer(contexto *cx, const char *pasta) {
    DIR *d = opendir(pasta);
    confere(d != NULL, "%s: pasta ilegível", pasta);
    if (d == NULL) return;
    for (struct dirent *e; (e = readdir(d)) != NULL;) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        char filho[REF_LEN];
        int w = snprintf(filho, sizeof filho, "%s/%s", pasta, e->d_name);
        struct stat st;
        bool ok = w > 0 && (size_t)w < sizeof filho && stat(filho, &st) == 0;
        confere(ok, "%s/%s: inacessível", pasta, e->d_name);
        if (!ok) continue;
        if (S_ISDIR(st.st_mode)) percorrer(cx, filho);
        else confere_arquivo(cx, filho);
    }
    closedir(d);
}

SUITE(web_files) {
    char err[256] = "";
    content *ct = NULL;
    CHECK_INT_EQ(content_load("content", &ct, err, sizeof err), 0);
    if (ct == NULL) {
        CHECK_STR_EQ(err, "");
        return;
    }
    server_config cfg;
    server_config_default(&cfg);
    cfg.port = 0;
    cfg.log = NULL;
    server *s = NULL;
    CHECK_INT_EQ(server_start(&cfg, &s), 0);
    if (s != NULL) {
        contexto cx = {.port = server_port(s), .ct = ct};
        percorrer(&cx, WEB_ROOT);
        confere(cx.html > 0 && cx.css > 0 && cx.js > 0,
                "web/ sem .html, .css ou .js (%zu, %zu, %zu)", cx.html, cx.css, cx.js);

        size_t len = 0;
        char *vue = fx_read_file("third_party/vue/vue.esm-browser.prod.js", &len);
        CHECK(vue != NULL);
        if (vue != NULL)
            confere_entrega(cx.port, VUE_PATH, "text/javascript; charset=utf-8", vue, len);
        free(vue);
        server_stop(s);
    }
    content_free(ct);
}

/* ------------------------------------------------------------------------------------ */
/* web_final                                                                            */

/* Nenhum .js de pasta, nem das subpastas, cita marca. Devolve quantos leu. */
static size_t confere_sem_citar(const char *pasta, const char *const *marcas, size_t n) {
    DIR *d = opendir(pasta);
    confere(d != NULL, "%s: pasta ilegível", pasta);
    size_t lidos = 0;
    for (struct dirent *e; d != NULL && (e = readdir(d)) != NULL;) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        char filho[REF_LEN];
        int w = snprintf(filho, sizeof filho, "%s/%s", pasta, e->d_name);
        struct stat st;
        bool ok = w > 0 && (size_t)w < sizeof filho && stat(filho, &st) == 0;
        confere(ok, "%s/%s: inacessível", pasta, e->d_name);
        if (!ok) continue;
        if (S_ISDIR(st.st_mode)) lidos += confere_sem_citar(filho, marcas, n);
        if (S_ISDIR(st.st_mode) || !termina_com(filho, ".js")) continue;
        size_t len = 0;
        char *js = fx_read_file(filho, &len);
        confere(js != NULL, "%s: ilegível", filho);
        for (size_t i = 0; js != NULL && i < n; i++)
            confere(strstr(js, marcas[i]) == NULL, "%s: ainda cita %s", filho, marcas[i]);
        free(js);
        lidos++;
    }
    if (d != NULL) closedir(d);
    return lidos;
}

SUITE(web_final) {
    static const char *const marcas[] = {"PlaceholderView", "ui.em_espera", "emEspera"};
    struct stat st;
    confere(stat(WEB_ROOT "/js/views/PlaceholderView.js", &st) != 0,
            "a tela de espera voltou a web/js/views/");
    CHECK(confere_sem_citar(WEB_ROOT "/js", marcas, sizeof marcas / sizeof marcas[0]) > 0);

    char err[256] = "";
    content *ct = NULL;
    CHECK_INT_EQ(content_load("content", &ct, err, sizeof err), 0);
    if (ct == NULL) return;
    confere(content_text(ct, "ui.em_espera") == NULL, "strings.json ainda traz ui.em_espera");
    content_free(ct);
}

/* ------------------------------------------------------------------------------------ */
/* readme                                                                               */

/* Caminho do repositório a conferir: começa por uma pasta versionada e não é um padrão. */
static bool caminho_do_repo(const char *s) {
    static const char *const pastas[] = {"src/", "web/", "tests/", "content/", "third_party/"};
    if (strchr(s, '*') != NULL || strchr(s, '<') != NULL || strstr(s, "…") != NULL) return false;
    for (size_t i = 0; i < sizeof pastas / sizeof pastas[0]; i++)
        if (strncmp(s, pastas[i], strlen(pastas[i])) == 0) return true;
    return false;
}

SUITE(readme) {
    size_t len = 0, caminhos = 0;
    char *texto = fx_read_file("README.md", &len);
    CHECK(texto != NULL);
    if (texto == NULL) return;
    confere(strstr(texto, "specs/") == NULL, "README.md cita specs/, que um clone não tem");
    bool bloco = false; /* dentro de um bloco de código, crases não delimitam nada */
    for (char *linha = texto, *prox; linha != NULL; linha = prox) {
        prox = strchr(linha, '\n');
        if (prox != NULL) *prox++ = '\0';
        if (strncmp(linha + strspn(linha, " "), "```", 3) == 0) {
            bloco = !bloco;
            continue;
        }
        char *abre = bloco ? NULL : strchr(linha, '`');
        while (abre != NULL) {
            char *fecha = strchr(abre + 1, '`');
            if (fecha == NULL) break;
            *fecha = '\0';
            if (caminho_do_repo(abre + 1)) {
                struct stat st;
                confere(stat(abre + 1, &st) == 0, "README.md cita %s, que não existe", abre + 1);
                caminhos++;
            }
            abre = strchr(fecha + 1, '`');
        }
    }
    CHECK(!bloco);
    CHECK(caminhos > 0);
    free(texto);
}

/* ------------------------------------------------------------------------------------ */
/* web_measures                                                                         */

/* true se a tabela `medidas` tem uma linha só com "<nome>,": comentada ou ausente, não conta. */
static bool listada(const char *index, const char *nome) {
    const char *tabela = strstr(index, "export const medidas = [");
    const char *fim = tabela ? strchr(tabela, ']') : NULL;
    char linha[REF_LEN];
    snprintf(linha, sizeof linha, "\n  %s,\n", nome);
    const char *p = tabela ? strstr(tabela, linha) : NULL;
    return p != NULL && p < fim;
}

SUITE(web_measures) {
    char err[256] = "";
    content *ct = NULL;
    CHECK_INT_EQ(content_load("content", &ct, err, sizeof err), 0);
    size_t len = 0;
    char *index = fx_read_file(WEB_ROOT "/js/measures/index.js", &len);
    CHECK(index != NULL);
    CHECK(measure_count() > 0);
    for (size_t i = 0; ct != NULL && index != NULL && i < measure_count(); i++) {
        const char *nome = measure_at(i)->nome;
        char s[REF_LEN];
        struct stat st;
        snprintf(s, sizeof s, WEB_ROOT "/js/measures/%s.js", nome);
        confere(stat(s, &st) == 0, "tipo \"%s\": falta %s", nome, s);
        snprintf(s, sizeof s, "\nimport %s from './%s.js';", nome, nome);
        confere(strstr(index, s) != NULL, "tipo \"%s\": não importado em measures/index.js", nome);
        confere(listada(index, nome), "tipo \"%s\": fora da tabela de measures/index.js", nome);
        snprintf(s, sizeof s, "medida.%s", nome);
        confere(content_text(ct, s) != NULL, "tipo \"%s\": texto \"%s\" ausente", nome, s);
    }
    free(index);
    content_free(ct);
}

/* ------------------------------------------------------------------------------------ */
/* web_visualizations                                                                   */

#define VIS_DIR WEB_ROOT "/js/visualizations"
#define VIS_MAX 32

typedef struct {
    char id[64];
    char tipos[REF_LEN]; /* conteúdo de supportedTypes: "'feito', 'escala'" */
} vis_linha;

/* Copia para out o que está entre marca e fim, dentro de [p, limite). false se faltar ou não couber. */
static bool entre(const char *p, const char *limite, const char *marca, char fim, char *out,
                  size_t cap) {
    const char *a = strstr(p, marca);
    if (a == NULL || a >= limite) return false;
    a += strlen(marca);
    const char *b = strchr(a, fim);
    if (b == NULL || b >= limite || (size_t)(b - a) >= cap) return false;
    memcpy(out, a, (size_t)(b - a));
    out[b - a] = '\0';
    return true;
}

/* Lê as linhas da tabela `visualizacoes`. Uma linha comentada não começa por "\n  {\n". */
static size_t ler_tabela(const char *index, vis_linha *linhas, size_t max) {
    const char *p = strstr(index, "export const visualizacoes = [");
    const char *fim = p ? strstr(p, "\n];") : NULL;
    confere(fim != NULL, "visualizations/index.js: tabela não encontrada");
    if (fim == NULL) return 0;
    size_t n = 0;
    while ((p = strstr(p, "\n  {\n")) != NULL && p < fim) {
        const char *e = strstr(p, "\n  },");
        if (e == NULL || e > fim || n == max) {
            confere(false, "visualizations/index.js: linha %zu fora do formato", n + 1);
            return n;
        }
        bool ok = entre(p, e, "\n    id: '", '\'', linhas[n].id, sizeof linhas[n].id) &&
                  entre(p, e, "\n    supportedTypes: [", ']', linhas[n].tipos,
                        sizeof linhas[n].tipos);
        confere(ok, "visualizations/index.js: linha %zu sem id ou supportedTypes", n + 1);
        if (!ok) return n;
        n++;
        p = e;
    }
    return n;
}

static bool cita(const char *tipos, const char *nome) {
    char s[REF_LEN];
    snprintf(s, sizeof s, "'%s'", nome);
    return strstr(tipos, s) != NULL;
}

/* Todo nome entre aspas é um tipo de medida do servidor, e há ao menos um. */
static void confere_tipos(const vis_linha *v) {
    size_t n = 0;
    for (const char *p = v->tipos; (p = strchr(p, '\'')) != NULL; n++) {
        const char *e = strchr(++p, '\'');
        confere(e != NULL, "visualização \"%s\": aspas sem par em supportedTypes", v->id);
        if (e == NULL) return;
        bool existe = false;
        for (size_t i = 0; i < measure_count(); i++) {
            const char *nome = measure_at(i)->nome;
            existe = existe || (strlen(nome) == (size_t)(e - p) &&
                                strncmp(nome, p, (size_t)(e - p)) == 0);
        }
        confere(existe, "visualização \"%s\": tipo de medida desconhecido \"%.*s\"", v->id,
                (int)(e - p), p);
        p = e + 1;
    }
    confere(n > 0, "visualização \"%s\": supportedTypes vazio", v->id);
}

SUITE(web_visualizations) {
    CHECK(cor_hexadecimal("a '#fff' b") != NULL);
    CHECK(cor_hexadecimal("'#1f2328'") != NULL);
    CHECK(cor_hexadecimal("'#/habitos' '#habito-editar' '#abcd'") == NULL);

    static vis_linha linhas[VIS_MAX];
    size_t len = 0, n = 0;
    char *index = fx_read_file(VIS_DIR "/index.js", &len);
    CHECK(index != NULL);
    if (index != NULL) n = ler_tabela(index, linhas, VIS_MAX);
    free(index);
    CHECK(n > 0);

    for (unsigned v = 0; v < VIEW_COUNT; v++) {
        const char *nome = view_name((view_id)v);
        bool existe = false;
        for (size_t i = 0; i < n; i++) existe = existe || strcmp(linhas[i].id, nome) == 0;
        confere(existe, "visualização \"%s\" do servidor fora da tabela", nome);
    }
    for (size_t i = 0; i < n; i++) {
        confere_tipos(&linhas[i]);
        if (strcmp(linhas[i].id, "linha_tempo") == 0)
            confere(!cita(linhas[i].tipos, "feito"), "linha_tempo não atende \"feito\"");
    }
    for (size_t t = 0; t < measure_count(); t++) {
        const char *nome = measure_at(t)->nome;
        bool atendido = false;
        for (size_t i = 0; i < n; i++) atendido = atendido || cita(linhas[i].tipos, nome);
        confere(atendido, "tipo \"%s\" sem visualização", nome);
    }
}
