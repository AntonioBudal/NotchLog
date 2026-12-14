/*
 * main.c — linha de comando do Notchlog (contrato em specs/001-http-json-core/contracts/cli.md).
 *
 * notchlog [--bind ENDEREÇO] [--port PORTA] [--threads N] [--root DIR] [--quiet] [--help]
 *
 * Códigos de saída: 0 (parada por SIGINT/SIGTERM ou --help), 1 (falha de inicialização),
 * 2 (argumento inválido).
 */
#include <arpa/inet.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "server.h"

static void usage(FILE *f) {
    fputs("uso: notchlog [--bind ENDEREÇO] [--port PORTA] [--threads N] [--root DIR] "
          "[--quiet] [--help]\n"
          "  --bind ENDEREÇO  endereço IPv4/IPv6 de escuta (padrão 127.0.0.1)\n"
          "  --port PORTA     porta 0–65535 (padrão 8080; 0 = efêmera)\n"
          "  --threads N      workers do pool, 4–8 (padrão 4)\n"
          "  --root DIR       base de web/ e third_party/vue/ (padrão .)\n"
          "  --quiet          não registra uma linha por requisição\n"
          "  --help           mostra esta ajuda\n",
          f);
}

static int bad_arg(const char *msg, const char *arg) {
    fprintf(stderr, "notchlog: %s: %s\n", msg, arg ? arg : "(ausente)");
    usage(stderr);
    return 2;
}

/* Converte um inteiro decimal em [min, max]. Retorna 0 ou -1. */
static int parse_long(const char *s, long min, long max, long *out) {
    if (s == NULL || *s == '\0') return -1;
    char *end;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (errno != 0 || *end != '\0' || v < min || v > max) return -1;
    *out = v;
    return 0;
}

static char *join_path(const char *a, const char *b) {
    size_t la = strlen(a), lb = strlen(b);
    char *r = malloc(la + 1 + lb + 1);
    if (r == NULL) return NULL;
    memcpy(r, a, la);
    r[la] = '/';
    memcpy(r + la + 1, b, lb + 1);
    return r;
}

int main(int argc, char **argv) {
    server_config cfg;
    server_config_default(&cfg);
    const char *root = ".";
    bool quiet = false;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        long v;
        if (strcmp(a, "--help") == 0) {
            usage(stdout);
            return 0;
        } else if (strcmp(a, "--quiet") == 0) {
            quiet = true;
        } else if (strcmp(a, "--bind") == 0) {
            const char *val = ++i < argc ? argv[i] : NULL;
            unsigned char tmp[16];
            if (val == NULL ||
                (inet_pton(AF_INET, val, tmp) != 1 && inet_pton(AF_INET6, val, tmp) != 1))
                return bad_arg("endereço inválido para --bind", val);
            cfg.bind_addr = val;
        } else if (strcmp(a, "--port") == 0) {
            const char *val = ++i < argc ? argv[i] : NULL;
            if (parse_long(val, 0, 65535, &v) != 0)
                return bad_arg("porta inválida (0–65535)", val);
            cfg.port = (uint16_t)v;
        } else if (strcmp(a, "--threads") == 0) {
            const char *val = ++i < argc ? argv[i] : NULL;
            if (parse_long(val, 4, 8, &v) != 0)
                return bad_arg("número de threads inválido (4–8)", val);
            cfg.threads = (unsigned)v;
        } else if (strcmp(a, "--root") == 0) {
            const char *val = ++i < argc ? argv[i] : NULL;
            if (val == NULL || *val == '\0') return bad_arg("diretório inválido para --root", val);
            root = val;
        } else {
            return bad_arg("opção desconhecida", a);
        }
    }

    char *web = join_path(root, "web");
    char *vendor = join_path(root, "third_party/vue");
    if (web == NULL || vendor == NULL) {
        fprintf(stderr, "notchlog: sem memória\n");
        free(web);
        free(vendor);
        return 1;
    }
    cfg.web_root = web;
    cfg.vendor_root = vendor;
    cfg.log = quiet ? NULL : stderr;

    signal(SIGPIPE, SIG_IGN);
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    sigaddset(&set, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &set, NULL); /* as threads do servidor herdam a máscara */

    server *s;
    if (server_start(&cfg, &s) != 0) {
        /* Com log ligado, server_start já descreveu a etapa que falhou. */
        if (quiet) fprintf(stderr, "notchlog: falha ao iniciar: %s\n", strerror(errno));
        free(web);
        free(vendor);
        return 1;
    }
    bool v6 = strchr(cfg.bind_addr, ':') != NULL;
    fprintf(stderr, "notchlog: escutando em http://%s%s%s:%u (%u threads)\n", v6 ? "[" : "",
            cfg.bind_addr, v6 ? "]" : "", (unsigned)server_port(s), cfg.threads);

    int sig = 0;
    while (sigwait(&set, &sig) != 0) {
    }
    fprintf(stderr, "notchlog: sinal %d recebido, encerrando\n", sig);
    server_stop(s);
    free(web);
    free(vendor);
    return 0;
}
