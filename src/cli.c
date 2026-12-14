/*
 * cli.c — subcomando user-add. Contrato em cli.h e specs/002-storage-auth/contracts/cli.md.
 */
#include "cli.h"

#include <errno.h>
#include <signal.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#include "monocypher.h"
#include "storage.h"

#define PW_BUF (AUTH_PASSWORD_MAX + 3) /* senha + "\r\n" + 1 byte para detectar excesso */

static void usage(FILE *err) {
    fputs("uso: notchlog user-add [--data-dir DIR] <username>\n"
          "  cria uma conta; a senha é lida do terminal (sem eco) ou de uma linha da entrada\n"
          "  padrão. Pare o servidor antes: a pasta de dados não pode estar em uso.\n",
          err);
}

/* ------------------------------------------------------------------------------------ */
/* Terminal sem eco                                                                      */

static struct termios saved_tio;
static volatile sig_atomic_t tty_fd = -1;

static void on_signal(int sig) {
    (void)sig;
    if (tty_fd >= 0) tcsetattr(tty_fd, TCSANOW, &saved_tio); /* async-signal-safe */
    _exit(130);
}

/* Lê uma linha de in para buf. Retorna o tamanho sem o fim de linha, ou −1 se a linha for
 * maior que AUTH_PASSWORD_MAX, vazia sem '\n' (EOF imediato), contiver byte nulo ou houver
 * erro de leitura. */
static long read_line(FILE *in, char buf[PW_BUF]) {
    size_t n = 0;
    bool newline = false, too_long = false, nul = false;
    int ch;
    while ((ch = getc(in)) != EOF) {
        if (ch == '\n') {
            newline = true;
            break;
        }
        if (ch == '\0') nul = true;
        if (n < PW_BUF - 1) buf[n++] = (char)ch;
        else too_long = true;
    }
    if (ferror(in) || nul || too_long || (n == 0 && !newline)) return -1;
    if (n > 0 && buf[n - 1] == '\r') n--;
    if (n > AUTH_PASSWORD_MAX) return -1;
    buf[n] = '\0';
    return (long)n;
}

/* Lê a senha do terminal com confirmação. −1 erro de leitura, −2 não conferem. */
static long read_tty_password(FILE *in, FILE *err, char pw[PW_BUF]) {
    int fd = fileno(in);
    struct termios tio;
    bool echo_off = false;
    struct sigaction sa, old_int, old_term;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    if (fd >= 0 && tcgetattr(fd, &saved_tio) == 0) {
        tio = saved_tio;
        tio.c_lflag &= (tcflag_t)~ECHO;
        tty_fd = fd;
        sigaction(SIGINT, &sa, &old_int);
        sigaction(SIGTERM, &sa, &old_term);
        echo_off = tcsetattr(fd, TCSAFLUSH, &tio) == 0;
    }
    char confirm[PW_BUF];
    fputs("Senha: ", err);
    fflush(err);
    long n = read_line(in, pw);
    fputc('\n', err);
    long m = -1;
    if (n >= 0) {
        fputs("Confirme a senha: ", err);
        fflush(err);
        m = read_line(in, confirm);
        fputc('\n', err);
    }
    if (echo_off) tcsetattr(fd, TCSAFLUSH, &saved_tio);
    if (tty_fd >= 0) {
        sigaction(SIGINT, &old_int, NULL);
        sigaction(SIGTERM, &old_term, NULL);
        tty_fd = -1;
    }
    long r = n;
    if (n >= 0 && m < 0) r = -1;
    else if (n >= 0 && (m != n || memcmp(pw, confirm, (size_t)n) != 0)) r = -2;
    crypto_wipe(confirm, sizeof confirm);
    return r;
}

/* ------------------------------------------------------------------------------------ */
/* user-add                                                                              */

int cli_user_add(int argc, char **argv, FILE *in, FILE *out, FILE *err, bool is_tty,
                 const auth_config *kdf) {
    const char *dir = "data", *name = NULL;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--data-dir") == 0) {
            if (++i >= argc || argv[i][0] == '\0') {
                fputs("notchlog: --data-dir exige um diretório\n", err);
                usage(err);
                return 2;
            }
            dir = argv[i];
        } else if (a[0] == '-' && a[1] != '\0') {
            fprintf(err, "notchlog: opção desconhecida: %s\n", a);
            usage(err);
            return 2;
        } else if (name == NULL) {
            name = a;
        } else {
            fprintf(err, "notchlog: argumento a mais: %s\n", a);
            usage(err);
            return 2;
        }
    }
    if (name == NULL) {
        fputs("notchlog: falta o nome de usuário\n", err);
        usage(err);
        return 2;
    }

    char norm[AUTH_USERNAME_MAX + 1];
    if (auth_normalize_username(name, strlen(name), norm) != 0) {
        fprintf(err, "notchlog: nome de usuário inválido: use 3 a 32 caracteres a-z, 0-9, _ "
                     "ou -\n");
        return 1;
    }

    storage *st = NULL;
    long pid = 0;
    char msg[512];
    if (storage_open(dir, err, &st, &pid, msg, sizeof msg) != 0) {
        if (errno == EBUSY)
            fprintf(err, "notchlog: pasta de dados '%s' em uso pelo processo %ld; pare o "
                         "servidor e tente de novo\n", dir, pid);
        else
            fprintf(err, "notchlog: %s\n", msg);
        return 1;
    }
    auth_config def;
    if (kdf == NULL) {
        auth_config_default(&def);
        kdf = &def;
    }
    auth *a = NULL;
    if (auth_open(kdf, st, &a, msg, sizeof msg) != 0) {
        if (errno == EINVAL)
            fprintf(err, "notchlog: %s/users.json inválido: %s (arquivo não alterado)\n", dir,
                    msg);
        else
            fprintf(err, "notchlog: %s\n", msg);
        storage_close(st);
        return 1;
    }

    int code = 1;
    char pw[PW_BUF];
    if (auth_user_exists(a, norm)) {
        fprintf(err, "notchlog: usuário '%s' já existe\n", norm);
        goto done;
    }
    long n = is_tty ? read_tty_password(in, err, pw) : read_line(in, pw);
    if (n == -2) {
        fputs("notchlog: as senhas não conferem\n", err);
        goto done;
    }
    if (n < 0 || !auth_password_len_ok((size_t)n)) {
        fprintf(err, "notchlog: senha inválida: use %d a %d bytes, sem byte nulo\n",
                AUTH_PASSWORD_MIN, AUTH_PASSWORD_MAX);
        goto done;
    }
    auth_user u;
    auth_result r = auth_create_user(a, norm, strlen(norm), (const uint8_t *)pw, (size_t)n,
                                     true, &u);
    if (r == AUTH_OK) {
        fprintf(out, "usuário '%s' criado (id %s)\n", u.username, u.id);
        fflush(out);
        code = 0;
    } else if (r == AUTH_ERR_USERNAME_TAKEN) {
        fprintf(err, "notchlog: usuário '%s' já existe\n", norm);
    } else {
        fprintf(err, "notchlog: falha ao criar o usuário: %s\n", strerror(errno));
    }
done:
    crypto_wipe(pw, sizeof pw);
    auth_close(a);
    storage_close(st);
    return code;
}
