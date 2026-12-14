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
 *
 * As funções fx_* (pasta de dados temporária, leitura/escrita de arquivos, busca de bytes)
 * documentam a posse individualmente e são reentrantes.
 */
#ifndef NOTCHLOG_TESTS_FIXTURES_H
#define NOTCHLOG_TESTS_FIXTURES_H

#include <stdbool.h>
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

/* ------------------------------------------------------------------------------------ */
/* Pastas de dados temporárias (002-storage-auth)                                       */

/* Cria tmp/data-XXXXXX via mkdtemp e devolve o caminho (posse do chamador: free), ou NULL.
 * A pasta criada já existe; para testar a criação pelo storage, use um subcaminho dela. */
char *fx_data_dir_new(void);

/* Remove recursivamente path (sem seguir symlinks). Recusa (−1) qualquer caminho que não
 * comece com "tmp/". 0 em sucesso ou se path não existe. */
int fx_rm_tree(const char *path);

/* Lê o arquivo inteiro. Devolve buffer com NUL extra (posse do chamador: free) e o tamanho
 * em *len (se len != NULL), ou NULL se ausente/ilegível. */
char *fx_read_file(const char *path, size_t *len);

/* Cria/substitui path com bytes[0..len) (modo 0600). 0 ou −1. */
int fx_write_file(const char *path, const void *bytes, size_t len);

/* true se algum arquivo regular da árvore em path contém needle[0..len). */
bool fx_tree_contains(const char *path, const void *needle, size_t len);

/* Bits de permissão (st_mode & 07777) de path, ou −1 se não existe. */
int fx_mode(const char *path);

/* true se o sistema de arquivos de tmp/ guarda permissões POSIX. Em /mnt/c do WSL sem a opção
 * metadata tudo aparece como 0777; nesse caso imprime um aviso (uma vez) e as verificações de
 * modo devem ser puladas. */
bool fx_fs_has_modes(void);

/* Verifica o modo só onde o sistema de arquivos guarda permissões. */
#define CHECK_MODE(path, mode)                                                            \
    do {                                                                                  \
        if (fx_fs_has_modes()) CHECK_INT_EQ(fx_mode(path), (mode));                       \
        else CHECK(fx_mode(path) != -1);                                                  \
    } while (0)

#endif
