/*
 * fixtures.h — árvore temporária de arquivos estáticos para os testes de servidor.
 *
 * fixture_create cria `tmp/nl-XXXXXX/` (o Makefile garante que tmp/ existe) com:
 *   web/index.html, web/css/base.css, web/js/app.js, web/img/icone.svg, web/dados.json,
 *   web/arquivo.bin, web/CAIXA.CSS, web/grande.bin (> 16 KiB), web/sub/ (diretório),
 *   vendor/vue.esm-browser.prod.js, segredo.txt (fora das raízes, com FIX_SECRET_MARK),
 *   symlink interno web/interno.css -> css/base.css,
 *   symlinks de escape web/fuga.txt -> ../segredo.txt, web/fugadir -> .. e
 *   web/makefile.txt -> ../../../Makefile.
 * fixture_destroy remove exatamente esses itens (sem nftw).
 *
 * Posse: o struct é do chamador; nada é alocado no heap. Uso só pela thread principal.
 */
#ifndef NOTCHLOG_TESTS_FIXTURES_H
#define NOTCHLOG_TESTS_FIXTURES_H

#include <stddef.h>
#include <stdint.h>

#include "server.h"

#define FIX_SECRET_MARK "SEGREDO-NAO-VAZAR"
/* Trecho do Makefile do repositório que nunca pode aparecer numa resposta. */
#define FIX_MAKEFILE_MARK "TEST_BIN  := notchlog_tests"

extern const char FIX_INDEX_HTML[];
extern const char FIX_BASE_CSS[];
extern const char FIX_APP_JS[];
extern const char FIX_ICONE_SVG[];
extern const char FIX_DADOS_JSON[];
extern const char FIX_ARQUIVO_BIN[]; /* conteúdo textual simples */
extern const char FIX_CAIXA_CSS[];
extern const char FIX_VUE_JS[];
#define FIX_GRANDE_LEN (100u * 1024u + 7u)

typedef struct {
    char base[64];
    char web_root[96];
    char vendor_root[96];
} fixture;

/* Cria a árvore. Retorna 0 ou −1 (e tenta limpar o que criou). */
int fixture_create(fixture *f);

/* Remove a árvore. */
void fixture_destroy(fixture *f);

/* Byte i do arquivo web/grande.bin (padrão determinístico). */
unsigned char fixture_grande_byte(size_t i);

/* Sobe um servidor na porta efêmera servindo a fixture, com log NULL. NULL em falha. */
server *fixture_server_start(const fixture *f, unsigned threads, int read_timeout_ms,
                             int deadline_ms);

#endif
