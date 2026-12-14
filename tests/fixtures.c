/*
 * fixtures.c — cria e remove a árvore de fixtures em tmp/. Contratos em fixtures.h.
 */
#include "fixtures.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

const char FIX_INDEX_HTML[] = "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
                              "<title>fixture</title></head><body>oi</body></html>\n";
const char FIX_BASE_CSS[] = "body { margin: 0; }\n";
const char FIX_APP_JS[] = "export const x = 1;\n";
const char FIX_ICONE_SVG[] = "<svg xmlns=\"http://www.w3.org/2000/svg\"></svg>\n";
const char FIX_DADOS_JSON[] = "{\"a\":1}\n";
const char FIX_ARQUIVO_BIN[] = "binario\001\002\003";
const char FIX_CAIXA_CSS[] = "p { color: black; }\n";
const char FIX_VUE_JS[] = "export function createApp() {}\n";

static const char *const files[] = {
    "web/index.html", "web/css/base.css", "web/js/app.js", "web/img/icone.svg",
    "web/dados.json", "web/arquivo.bin",  "web/CAIXA.CSS", "web/grande.bin",
    "vendor/vue.esm-browser.prod.js",     "segredo.txt",
};
static const char *const links[][2] = {
    {"web/interno.css", "css/base.css"},
    {"web/fuga.txt", "../segredo.txt"},
    {"web/fugadir", ".."},
    {"web/makefile.txt", "../../../Makefile"},
};
static const char *const dirs[] = {"web/css", "web/js", "web/img", "web/sub", "web", "vendor"};

unsigned char fixture_grande_byte(size_t i) { return (unsigned char)((i * 31u + 7u) % 251u); }

static int write_file(const fixture *f, const char *rel, const void *data, size_t n) {
    char p[256];
    snprintf(p, sizeof p, "%s/%s", f->base, rel);
    FILE *fp = fopen(p, "wb");
    if (fp == NULL) return -1;
    size_t w = fwrite(data, 1, n, fp);
    int rc = fclose(fp);
    return (w == n && rc == 0) ? 0 : -1;
}

static int mk(const fixture *f, const char *rel) {
    char p[256];
    snprintf(p, sizeof p, "%s/%s", f->base, rel);
    return mkdir(p, 0755);
}

int fixture_create(fixture *f) {
    memset(f, 0, sizeof *f);
    strcpy(f->base, "tmp/nl-XXXXXX");
    if (mkdtemp(f->base) == NULL) {
        perror("mkdtemp");
        return -1;
    }
    snprintf(f->web_root, sizeof f->web_root, "%s/web", f->base);
    snprintf(f->vendor_root, sizeof f->vendor_root, "%s/vendor", f->base);

    /* dirs[] está em ordem de remoção; cria na ordem inversa. */
    for (size_t i = sizeof dirs / sizeof dirs[0]; i-- > 0;)
        if (mk(f, dirs[i]) != 0) goto fail;

    unsigned char *big = malloc(FIX_GRANDE_LEN);
    if (big == NULL) goto fail;
    for (size_t i = 0; i < FIX_GRANDE_LEN; i++) big[i] = fixture_grande_byte(i);
    int rc = write_file(f, "web/grande.bin", big, FIX_GRANDE_LEN);
    free(big);
    if (rc != 0) goto fail;

    static const char secret[] = "conteudo " FIX_SECRET_MARK "\n";
    if (write_file(f, "web/index.html", FIX_INDEX_HTML, sizeof FIX_INDEX_HTML - 1) ||
        write_file(f, "web/css/base.css", FIX_BASE_CSS, sizeof FIX_BASE_CSS - 1) ||
        write_file(f, "web/js/app.js", FIX_APP_JS, sizeof FIX_APP_JS - 1) ||
        write_file(f, "web/img/icone.svg", FIX_ICONE_SVG, sizeof FIX_ICONE_SVG - 1) ||
        write_file(f, "web/dados.json", FIX_DADOS_JSON, sizeof FIX_DADOS_JSON - 1) ||
        write_file(f, "web/arquivo.bin", FIX_ARQUIVO_BIN, sizeof FIX_ARQUIVO_BIN - 1) ||
        write_file(f, "web/CAIXA.CSS", FIX_CAIXA_CSS, sizeof FIX_CAIXA_CSS - 1) ||
        write_file(f, "vendor/vue.esm-browser.prod.js", FIX_VUE_JS, sizeof FIX_VUE_JS - 1) ||
        write_file(f, "segredo.txt", secret, sizeof secret - 1))
        goto fail;

    for (size_t i = 0; i < sizeof links / sizeof links[0]; i++) {
        char p[256];
        snprintf(p, sizeof p, "%s/%s", f->base, links[i][0]);
        if (symlink(links[i][1], p) != 0) goto fail;
    }
    return 0;
fail:
    perror("fixture_create");
    fixture_destroy(f);
    return -1;
}

void fixture_destroy(fixture *f) {
    if (f->base[0] == '\0') return;
    char p[256];
    for (size_t i = 0; i < sizeof links / sizeof links[0]; i++) {
        snprintf(p, sizeof p, "%s/%s", f->base, links[i][0]);
        unlink(p);
    }
    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        snprintf(p, sizeof p, "%s/%s", f->base, files[i]);
        unlink(p);
    }
    for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; i++) {
        snprintf(p, sizeof p, "%s/%s", f->base, dirs[i]);
        rmdir(p);
    }
    rmdir(f->base);
    f->base[0] = '\0';
}

server *fixture_server_start(const fixture *f, unsigned threads, int read_timeout_ms,
                             int deadline_ms) {
    server_config cfg;
    server_config_default(&cfg);
    cfg.port = 0;
    cfg.log = NULL;
    cfg.threads = threads;
    cfg.web_root = f->web_root;
    cfg.vendor_root = f->vendor_root;
    cfg.read_timeout_ms = read_timeout_ms;
    cfg.request_deadline_ms = deadline_ms;
    server *s = NULL;
    if (server_start(&cfg, &s) != 0) return NULL;
    return s;
}

/* ------------------------------------------------------------------------------------ */
/* Pastas de dados temporárias                                                           */

#include <dirent.h>
#include <fcntl.h>

char *fx_data_dir_new(void) {
    char tmpl[] = "tmp/data-XXXXXX";
    if (mkdtemp(tmpl) == NULL) return NULL;
    return strdup(tmpl);
}

static int rm_rec(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0) return errno == ENOENT ? 0 : -1;
    if (!S_ISDIR(st.st_mode)) return unlink(path);
    DIR *d = opendir(path);
    if (d == NULL) return -1;
    int rc = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        size_t n = strlen(path) + strlen(e->d_name) + 2;
        char *child = malloc(n);
        if (child == NULL) {
            rc = -1;
            break;
        }
        snprintf(child, n, "%s/%s", path, e->d_name);
        if (rm_rec(child) != 0) rc = -1;
        free(child);
    }
    closedir(d);
    if (rmdir(path) != 0) rc = -1;
    return rc;
}

int fx_rm_tree(const char *path) {
    if (path == NULL || strncmp(path, "tmp/", 4) != 0 || strstr(path, "..") != NULL) {
        errno = EINVAL;
        return -1;
    }
    return rm_rec(path);
}

char *fx_read_file(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) return NULL;
    size_t cap = 4096, n = 0;
    char *buf = malloc(cap + 1);
    while (buf != NULL) {
        size_t r = fread(buf + n, 1, cap - n, f);
        n += r;
        if (n < cap) break;
        cap *= 2;
        char *nb = realloc(buf, cap + 1);
        if (nb == NULL) {
            free(buf);
            buf = NULL;
            break;
        }
        buf = nb;
    }
    bool err = ferror(f) != 0;
    fclose(f);
    if (buf == NULL || err) {
        free(buf);
        return NULL;
    }
    buf[n] = '\0';
    if (len) *len = n;
    return buf;
}

int fx_write_file(const char *path, const void *bytes, size_t len) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    const char *p = bytes;
    while (len > 0) {
        ssize_t w = write(fd, p, len);
        if (w < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return -1;
        }
        p += w;
        len -= (size_t)w;
    }
    return close(fd);
}

static bool mem_contains(const char *hay, size_t hlen, const void *needle, size_t nlen) {
    if (nlen == 0) return true;
    for (size_t i = 0; i + nlen <= hlen; i++)
        if (memcmp(hay + i, needle, nlen) == 0) return true;
    return false;
}

bool fx_tree_contains(const char *path, const void *needle, size_t len) {
    struct stat st;
    if (lstat(path, &st) != 0) return false;
    if (S_ISREG(st.st_mode)) {
        size_t n;
        char *buf = fx_read_file(path, &n);
        bool found = buf != NULL && mem_contains(buf, n, needle, len);
        free(buf);
        return found;
    }
    if (!S_ISDIR(st.st_mode)) return false;
    DIR *d = opendir(path);
    if (d == NULL) return false;
    bool found = false;
    struct dirent *e;
    while (!found && (e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        size_t n = strlen(path) + strlen(e->d_name) + 2;
        char *child = malloc(n);
        if (child == NULL) break;
        snprintf(child, n, "%s/%s", path, e->d_name);
        found = fx_tree_contains(child, needle, len);
        free(child);
    }
    closedir(d);
    return found;
}

int fx_mode(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return -1;
    return (int)(st.st_mode & 07777);
}

bool fx_fs_has_modes(void) {
    static int cached = -1;
    if (cached >= 0) return cached == 1;
    char path[] = "tmp/modeprobe-XXXXXX";
    if (mkdtemp(path) == NULL) return false;
    bool ok = chmod(path, 0700) == 0 && fx_mode(path) == 0700;
    rmdir(path);
    cached = ok ? 1 : 0;
    if (!ok)
        fprintf(stderr, "aviso: o sistema de arquivos de tmp/ não guarda permissões POSIX "
                        "(ex.: /mnt/c sem metadata); verificações de modo puladas\n");
    return ok;
}
