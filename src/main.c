/*
 * main.c — linha de comando do Notchlog (contratos em specs/001-http-json-core/contracts/cli.md,
 * specs/002-storage-auth/contracts/cli.md e specs/003-content-quiz-config/contracts/cli.md).
 *
 * notchlog [--bind ENDEREÇO] [--port PORTA] [--threads N] [--root DIR]
 *          [--data-dir DIR] [--content-dir DIR] [--allow-signup] [--secure-cookie] [--quiet]
 *          [--help]
 * notchlog user-add [--data-dir DIR] <username>        (ver cli.h)
 *
 * Códigos de saída: 0 (parada por SIGINT/SIGTERM ou --help), 1 (falha de inicialização:
 * conteúdo inválido, porta, pasta de dados em uso, users.json inválido…), 2 (argumento
 * inválido).
 *
 * Ordem de inicialização: content_load → storage_open → auth_open → projects_open →
 * habits_open → server_start (o conteúdo é lido antes de tocar na pasta de dados); encerramento na
 * ordem inversa.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "auth.h"
#include "cli.h"
#include "habits.h"
#include "content.h"
#include "projects.h"
#include "server.h"
#include "storage.h"

static void usage(FILE *f) {
    fputs("uso: notchlog [--bind ENDEREÇO] [--port PORTA] [--threads N] [--root DIR]\n"
          "                [--data-dir DIR] [--content-dir DIR] [--allow-signup]\n"
          "                [--secure-cookie] [--quiet] [--help]\n"
          "       notchlog user-add [--data-dir DIR] <username>\n"
          "  --bind ENDEREÇO  endereço IPv4/IPv6 de escuta (padrão 127.0.0.1)\n"
          "  --port PORTA     porta 0–65535 (padrão 8080; 0 = efêmera)\n"
          "  --threads N      workers do pool, 4–8 (padrão 4)\n"
          "  --root DIR       base de web/ e third_party/vue/ (padrão .)\n"
          "  --data-dir DIR   pasta de dados (padrão data; relativa ao diretório atual)\n"
          "  --content-dir DIR conteúdo editável: quiz, regras, temas, textos, presets\n"
          "                   (padrão <--root>/content)\n"
          "  --allow-signup   habilita o cadastro pela web (POST /api/auth/register)\n"
          "  --secure-cookie  acrescenta Secure ao cookie de sessão (atrás de proxy HTTPS)\n"
          "  --quiet          não registra uma linha por requisição\n"
          "  --help           mostra esta ajuda\n"
          "  user-add         cria uma conta pelo terminal (senha sem eco ou pela entrada "
          "padrão)\n",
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
    if (argc >= 2 && strcmp(argv[1], "user-add") == 0)
        return cli_user_add(argc - 1, argv + 1, stdin, stdout, stderr,
                            isatty(STDIN_FILENO) == 1, NULL);

    server_config cfg;
    server_config_default(&cfg);
    auth_config acfg;
    auth_config_default(&acfg);
    const char *root = ".";
    const char *data_dir = "data";
    const char *content_dir = NULL;
    bool quiet = false;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        long v;
        if (strcmp(a, "--help") == 0) {
            usage(stdout);
            return 0;
        } else if (strcmp(a, "--quiet") == 0) {
            quiet = true;
        } else if (strcmp(a, "--allow-signup") == 0) {
            acfg.allow_signup = true;
        } else if (strcmp(a, "--secure-cookie") == 0) {
            acfg.secure_cookie = true;
        } else if (strcmp(a, "--data-dir") == 0) {
            const char *val = ++i < argc ? argv[i] : NULL;
            if (val == NULL || *val == '\0')
                return bad_arg("diretório inválido para --data-dir", val);
            data_dir = val;
        } else if (strcmp(a, "--content-dir") == 0) {
            const char *val = ++i < argc ? argv[i] : NULL;
            if (val == NULL || *val == '\0')
                return bad_arg("diretório inválido para --content-dir", val);
            content_dir = val;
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
    char *content_def = join_path(root, "content");
    if (web == NULL || vendor == NULL || content_def == NULL) {
        fprintf(stderr, "notchlog: sem memória\n");
        free(web);
        free(vendor);
        free(content_def);
        return 1;
    }
    cfg.web_root = web;
    cfg.vendor_root = vendor;
    cfg.log = quiet ? NULL : stderr;

    /* Conteúdo primeiro: inválido → sai sem criar nem travar a pasta de dados. */
    content *ct = NULL;
    char msg[512];
    if (content_load(content_dir ? content_dir : content_def, &ct, msg, sizeof msg) != 0) {
        fprintf(stderr, "notchlog: %s\n", msg);
        free(web);
        free(vendor);
        free(content_def);
        return 1;
    }
    free(content_def);
    cfg.content = ct;

    /* Pasta de dados e contas antes do servidor (a trava recusa outro processo). */
    storage *st = NULL;
    long holder = 0;
    if (storage_open(data_dir, stderr, &st, &holder, msg, sizeof msg) != 0) {
        fprintf(stderr, "notchlog: %s\n", msg);
        content_free(ct);
        free(web);
        free(vendor);
        return 1;
    }
    auth *au = NULL;
    if (auth_open(&acfg, st, &au, msg, sizeof msg) != 0) {
        if (errno == EINVAL)
            fprintf(stderr, "notchlog: %s/users.json inválido: %s (arquivo não alterado)\n",
                    data_dir, msg);
        else
            fprintf(stderr, "notchlog: %s\n", msg);
        storage_close(st);
        content_free(ct);
        free(web);
        free(vendor);
        return 1;
    }
    projects *pj = NULL;
    if (projects_open(st, NULL, NULL, &pj) != 0) {
        fprintf(stderr, "notchlog: falha ao iniciar projetos: %s\n", strerror(errno));
        auth_close(au);
        storage_close(st);
        content_free(ct);
        free(web);
        free(vendor);
        return 1;
    }
    habits *hb = NULL;
    if (habits_open(st, pj, NULL, NULL, &hb) != 0) {
        fprintf(stderr, "notchlog: falha ao iniciar hábitos: %s\n", strerror(errno));
        projects_close(pj);
        auth_close(au);
        storage_close(st);
        content_free(ct);
        free(web);
        free(vendor);
        return 1;
    }
    cfg.auth = au;
    cfg.storage = st;
    cfg.projects = pj;
    cfg.habits = hb;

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
        habits_close(hb);
        projects_close(pj);
        auth_close(au);
        storage_close(st);
        content_free(ct);
        free(web);
        free(vendor);
        return 1;
    }
    bool v6 = strchr(cfg.bind_addr, ':') != NULL;
    fprintf(stderr,
            "notchlog: escutando em http://%s%s%s:%u (%u threads, dados em %s, cadastro web: "
            "%s)\n",
            v6 ? "[" : "", cfg.bind_addr, v6 ? "]" : "", (unsigned)server_port(s), cfg.threads,
            data_dir, acfg.allow_signup ? "ligado" : "desligado");

    int sig = 0;
    while (sigwait(&set, &sig) != 0) {
    }
    fprintf(stderr, "notchlog: sinal %d recebido, encerrando\n", sig);
    server_stop(s);
    habits_close(hb);
    projects_close(pj);
    auth_close(au);
    storage_close(st);
    content_free(ct);
    free(web);
    free(vendor);
    return 0;
}
