/*
 * server.c — socket de escuta, fila + pool de pthreads, leitura com prazo, roteamento,
 * envio de arquivos estáticos, log e parada limpa. Contratos em server.h.
 */
#include "server.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define QUEUE_CAP 64
#define MAX_THREADS 8
#define MIN_THREADS 4
#define FILE_CHUNK 16384
#define LOG_PATH_MAX 256
#define DRAIN_MAX_MS 1000
#define DRAIN_MAX_BYTES (4u * 1024u * 1024u)

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

typedef struct {
    struct server *s;
    unsigned idx;
} worker_arg;

struct server {
    server_config cfg;
    char *bind_addr;
    char *web_real;
    char *vendor_real;
    size_t web_len, vendor_len;
    int listen_fd, pipe_r, pipe_w;
    uint16_t port;

    pthread_t acceptor;
    bool acceptor_started;
    bool sync_inited; /* mu e condvars inicializados */
    pthread_t workers[MAX_THREADS];
    worker_arg args[MAX_THREADS];
    unsigned workers_started;

    /* Protegidos por mu. */
    pthread_mutex_t mu;
    pthread_cond_t not_empty, not_full;
    int queue[QUEUE_CAP];
    size_t qhead, qcount;
    bool closed;
    int active_fd[MAX_THREADS]; /* conexão em atendimento por worker, ou −1 */
};

/* ------------------------------------------------------------------------------------ */
/* Utilitários                                                                           */

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static void set_timeout(int fd, int opt, long ms) {
    if (ms < 1) ms = 1; /* 0 significaria "sem timeout" */
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, opt, &tv, sizeof tv);
}

static int send_all(int fd, const void *buf, size_t n) {
    const char *p = buf;
    while (n > 0) {
        ssize_t w = send(fd, p, n, MSG_NOSIGNAL);
        if (w < 0) {
            if (errno == EINTR) continue;
            return -1; /* EPIPE, ECONNRESET, EAGAIN (timeout de envio)… */
        }
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

static void set_cloexec(int fd) {
    int f = fcntl(fd, F_GETFD);
    if (f >= 0) fcntl(fd, F_SETFD, f | FD_CLOEXEC);
}

static void set_nonblock(int fd, bool on) {
    int f = fcntl(fd, F_GETFL);
    if (f < 0) return;
    fcntl(fd, F_SETFL, on ? (f | O_NONBLOCK) : (f & ~O_NONBLOCK));
}

/* ------------------------------------------------------------------------------------ */
/* Resposta e log                                                                        */

typedef struct {
    server *s;
    int fd;
    double t0;
    bool head_only;    /* requisição HEAD: cabeçalhos sem corpo */
    int status;        /* 0 = nenhuma resposta enviada */
    size_t body_bytes; /* bytes de corpo efetivamente enviados */
    bool aborted;      /* falha de envio: só fechar */
} conn;

static void send_response(conn *c, int status, const char *ctype, const char *body,
                          size_t blen, const char *extra) {
    char head[1024];
    size_t hl = http_format_head(head, sizeof head, status, ctype, blen, extra);
    c->status = status;
    if (hl == 0 || send_all(c->fd, head, hl) != 0) {
        c->aborted = true;
        return;
    }
    if (c->head_only || blen == 0) return;
    if (send_all(c->fd, body, blen) != 0) {
        c->aborted = true;
        return;
    }
    c->body_bytes = blen;
}

static void send_error(conn *c, int status, const char *extra) {
    char body[96];
    int n = snprintf(body, sizeof body, "{\"error\":\"%s\",\"v\":1}", http_error_code(status));
    send_response(c, status, "application/json", body, (size_t)n, extra);
}

static void log_request(const conn *c, const char *method, const char *target, size_t tlen) {
    FILE *log = c->s->cfg.log;
    if (log == NULL || c->status == 0) return;

    char path[LOG_PATH_MAX * 3 + 8];
    size_t o = 0;
    if (target == NULL || tlen == 0) {
        path[o++] = '-';
    } else {
        size_t lim = tlen > LOG_PATH_MAX ? LOG_PATH_MAX : tlen;
        for (size_t i = 0; i < lim; i++) {
            unsigned char b = (unsigned char)target[i];
            if (b >= 0x21 && b <= 0x7e) {
                path[o++] = (char)b;
            } else {
                static const char hex[] = "0123456789ABCDEF";
                path[o++] = '%';
                path[o++] = hex[b >> 4];
                path[o++] = hex[b & 15];
            }
        }
        if (tlen > LOG_PATH_MAX) {
            memcpy(path + o, "\xe2\x80\xa6", 3); /* … */
            o += 3;
        }
    }
    path[o] = '\0';

    char when[32];
    time_t t = time(NULL);
    struct tm tm;
    if (gmtime_r(&t, &tm) == NULL || strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%SZ", &tm) == 0)
        strcpy(when, "-");

    fprintf(log, "%s %s %s %d %zu %.1fms\n", when, method ? method : "-", path, c->status,
            c->body_bytes, now_ms() - c->t0);
}

/* ------------------------------------------------------------------------------------ */
/* Leitura com prazo                                                                     */

#define RECV_TIMEOUT (-2)
#define RECV_CLOSED (-1)

/* recv com SO_RCVTIMEO = min(read_timeout, restante do prazo total). Retorna bytes lidos
 * (> 0), RECV_TIMEOUT ou RECV_CLOSED (EOF ou erro). */
static ssize_t recv_deadline(conn *c, char *p, size_t n) {
    for (;;) {
        double remaining = (double)c->s->cfg.request_deadline_ms - (now_ms() - c->t0);
        if (remaining <= 0) return RECV_TIMEOUT;
        long to = c->s->cfg.read_timeout_ms;
        if (remaining < (double)to) to = (long)remaining + 1;
        set_timeout(c->fd, SO_RCVTIMEO, to);
        ssize_t r = recv(c->fd, p, n, 0);
        if (r > 0) return r;
        if (r == 0) return RECV_CLOSED;
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            if ((double)c->s->cfg.request_deadline_ms - (now_ms() - c->t0) <= 0 ||
                to >= c->s->cfg.read_timeout_ms)
                return RECV_TIMEOUT;
            continue; /* acordou um pouco antes do prazo por arredondamento */
        }
        return RECV_CLOSED;
    }
}

/* Depois da resposta: fecha a escrita e descarta o que o cliente ainda mandar, por pouco
 * tempo, para o close não gerar RST e apagar a resposta no cliente. */
static void linger_drain(int fd, int read_timeout_ms) {
    shutdown(fd, SHUT_WR);
    long limit = read_timeout_ms < DRAIN_MAX_MS ? read_timeout_ms : DRAIN_MAX_MS;
    double start = now_ms();
    size_t total = 0;
    char tmp[4096];
    while (total < DRAIN_MAX_BYTES) {
        double left = (double)limit - (now_ms() - start);
        if (left <= 0) break;
        set_timeout(fd, SO_RCVTIMEO, (long)left + 1);
        ssize_t r = recv(fd, tmp, sizeof tmp, 0);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        total += (size_t)r;
    }
}

/* ------------------------------------------------------------------------------------ */
/* Rotas                                                                                 */

static const char HEALTH_BODY[] = "{\"status\":\"ok\",\"v\":1}";

static bool under_root(const char *path, const char *root, size_t root_len) {
    if (root_len == 1 && root[0] == '/') return path[0] == '/';
    return strncmp(path, root, root_len) == 0 && (path[root_len] == '\0' || path[root_len] == '/');
}

static void serve_static(conn *c, const char *method, const char *path) {
    if (strcmp(method, "GET") != 0 && strcmp(method, "HEAD") != 0) {
        send_error(c, 405, "Allow: GET, HEAD\r\n");
        return;
    }
    server *s = c->s;
    const char *root, *rel;
    size_t root_len;
    if (strncmp(path, "/vendor/", 8) == 0) {
        root = s->vendor_real;
        root_len = s->vendor_len;
        rel = path + 7;
    } else {
        root = s->web_real;
        root_len = s->web_len;
        rel = strcmp(path, "/") == 0 ? "/index.html" : path;
    }

    char full[PATH_MAX];
    int n = snprintf(full, sizeof full, "%s%s", root, rel);
    if (n < 0 || (size_t)n >= sizeof full) {
        send_error(c, 404, NULL);
        return;
    }
    char resolved[PATH_MAX];
    if (realpath(full, resolved) == NULL || !under_root(resolved, root, root_len)) {
        send_error(c, 404, NULL); /* inexistente ou symlink que sai da raiz: não abre */
        return;
    }
    int ffd = open(resolved, O_RDONLY | O_CLOEXEC);
    if (ffd < 0) {
        send_error(c, 404, NULL);
        return;
    }
    struct stat st;
    if (fstat(ffd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0) {
        close(ffd);
        send_error(c, 404, NULL);
        return;
    }
    char *chunk = c->head_only ? NULL : malloc(FILE_CHUNK);
    if (!c->head_only && chunk == NULL) {
        close(ffd);
        send_error(c, 500, NULL);
        return;
    }

    size_t size = (size_t)st.st_size;
    char head[1024];
    size_t hl = http_format_head(head, sizeof head, 200, http_mime_for_path(rel), size, NULL);
    c->status = 200;
    if (hl == 0 || send_all(c->fd, head, hl) != 0) {
        c->aborted = true;
    } else if (!c->head_only) {
        size_t left = size;
        while (left > 0) {
            ssize_t r = read(ffd, chunk, left < FILE_CHUNK ? left : FILE_CHUNK);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0 || send_all(c->fd, chunk, (size_t)r) != 0) {
                c->aborted = true; /* cabeça já enviada: só resta fechar */
                break;
            }
            left -= (size_t)r;
            c->body_bytes += (size_t)r;
        }
    }
    free(chunk);
    close(ffd);
}

static void route(conn *c, const http_request *req) {
    char *path = malloc(req->target_len + 1);
    if (path == NULL) {
        send_error(c, 500, NULL);
        return;
    }
    if (http_decode_path(req->target, req->target_len, path, req->target_len + 1) != 0) {
        send_error(c, 400, NULL);
    } else if (strncmp(path, "/api/", 5) == 0) {
        if (strcmp(path, "/api/health") != 0) {
            send_error(c, 404, NULL);
        } else if (strcmp(req->method, "GET") != 0) {
            send_error(c, 405, "Allow: GET\r\n");
        } else {
            send_response(c, 200, "application/json", HEALTH_BODY, sizeof HEALTH_BODY - 1,
                          NULL);
        }
    } else {
        serve_static(c, req->method, path);
    }
    free(path);
}

/* Atende uma conexão inteira. Não fecha o fd (a worker fecha). */
static void handle_connection(server *s, int fd) {
    conn c = {.s = s, .fd = fd, .t0 = now_ms()};
    const http_limits *lim = &s->cfg.limits;
    size_t cap = lim->max_head + 1;
    char *buf = malloc(cap);
    char *body = NULL;
    http_request *req = malloc(sizeof *req);
    bool have_req = false;
    size_t len = 0;

    set_timeout(fd, SO_SNDTIMEO, s->cfg.read_timeout_ms);
    if (buf == NULL || req == NULL) {
        send_error(&c, 500, NULL);
        goto done;
    }

    for (;;) {
        if (len >= cap) { /* não deveria ocorrer: o parser rejeita antes */
            send_error(&c, 431, NULL);
            goto done;
        }
        ssize_t r = recv_deadline(&c, buf + len, cap - len);
        if (r == RECV_TIMEOUT) {
            if (len > 0) send_error(&c, 408, NULL);
            goto done;
        }
        if (r < 0) goto done;
        len += (size_t)r;
        int st = 0;
        http_parse_result pr = http_parse_head(buf, len, lim, req, &st);
        if (pr == HTTP_PARSE_OK) break;
        if (pr == HTTP_PARSE_ERROR) {
            send_error(&c, st, NULL);
            goto done;
        }
    }
    have_req = true;
    c.head_only = strcmp(req->method, "HEAD") == 0;

    if (req->has_content_length && req->content_length > 0) {
        size_t cl = req->content_length;
        body = malloc(cl);
        if (body == NULL) {
            send_error(&c, 500, NULL);
            goto done;
        }
        size_t have = len - req->head_len;
        if (have > cl) have = cl;
        memcpy(body, buf + req->head_len, have);
        while (have < cl) {
            ssize_t r = recv_deadline(&c, body + have, cl - have);
            if (r == RECV_TIMEOUT) {
                send_error(&c, 408, NULL);
                goto done;
            }
            if (r < 0) goto done;
            have += (size_t)r;
        }
    }

    route(&c, req);

done:
    if (c.status != 0 && !c.aborted) linger_drain(fd, s->cfg.read_timeout_ms);
    if (have_req)
        log_request(&c, req->method, req->target, req->target_len);
    else
        log_request(&c, NULL, NULL, 0);
    free(body);
    free(req);
    free(buf);
}

/* ------------------------------------------------------------------------------------ */
/* Threads                                                                               */

static void *worker_main(void *arg) {
    worker_arg *wa = arg;
    server *s = wa->s;
    for (;;) {
        pthread_mutex_lock(&s->mu);
        while (s->qcount == 0 && !s->closed) pthread_cond_wait(&s->not_empty, &s->mu);
        if (s->closed) {
            while (s->qcount > 0) {
                close(s->queue[s->qhead]);
                s->qhead = (s->qhead + 1) % QUEUE_CAP;
                s->qcount--;
            }
            pthread_mutex_unlock(&s->mu);
            break;
        }
        int fd = s->queue[s->qhead];
        s->qhead = (s->qhead + 1) % QUEUE_CAP;
        s->qcount--;
        s->active_fd[wa->idx] = fd;
        pthread_cond_signal(&s->not_full);
        pthread_mutex_unlock(&s->mu);

        handle_connection(s, fd);

        pthread_mutex_lock(&s->mu);
        s->active_fd[wa->idx] = -1;
        pthread_mutex_unlock(&s->mu);
        close(fd);
    }
    return NULL;
}

static void *acceptor_main(void *arg) {
    server *s = arg;
    struct pollfd fds[2] = {{.fd = s->listen_fd, .events = POLLIN},
                            {.fd = s->pipe_r, .events = POLLIN}};
    for (;;) {
        int pr = poll(fds, 2, -1);
        if (pr < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (fds[1].revents != 0) break;
        if (!(fds[0].revents & POLLIN)) continue;

        int c = accept(s->listen_fd, NULL, NULL);
        if (c < 0) {
            if (errno == EMFILE || errno == ENFILE || errno == ENOBUFS || errno == ENOMEM) {
                struct timespec ts = {0, 50 * 1000 * 1000};
                nanosleep(&ts, NULL);
            }
            continue;
        }
        set_cloexec(c);
        set_nonblock(c, false);
        int one = 1; /* cabeça e corpo saem em send()s separados: sem Nagle */
        setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);

        pthread_mutex_lock(&s->mu);
        while (s->qcount == QUEUE_CAP && !s->closed) pthread_cond_wait(&s->not_full, &s->mu);
        if (s->closed) {
            pthread_mutex_unlock(&s->mu);
            close(c);
            continue;
        }
        s->queue[(s->qhead + s->qcount) % QUEUE_CAP] = c;
        s->qcount++;
        pthread_cond_signal(&s->not_empty);
        pthread_mutex_unlock(&s->mu);
    }
    return NULL;
}

/* ------------------------------------------------------------------------------------ */
/* Ciclo de vida                                                                         */

void server_config_default(server_config *cfg) {
    cfg->bind_addr = "127.0.0.1";
    cfg->port = 8080;
    cfg->threads = MIN_THREADS;
    cfg->web_root = "web";
    cfg->vendor_root = "third_party/vue";
    cfg->read_timeout_ms = 5000;
    cfg->request_deadline_ms = 10000;
    http_limits_default(&cfg->limits);
    cfg->log = stderr;
}

uint16_t server_port(const server *s) { return s->port; }

/* Para e junta as threads já criadas e libera tudo. Preserva errno. */
static void teardown(server *s) {
    int saved = errno;
    if (s->sync_inited) {
        pthread_mutex_lock(&s->mu);
        s->closed = true;
        for (unsigned i = 0; i < MAX_THREADS; i++)
            if (s->active_fd[i] >= 0) shutdown(s->active_fd[i], SHUT_RD);
        pthread_cond_broadcast(&s->not_empty);
        pthread_cond_broadcast(&s->not_full);
        pthread_mutex_unlock(&s->mu);
    }
    if (s->acceptor_started) {
        char b = 'x';
        while (write(s->pipe_w, &b, 1) < 0 && errno == EINTR) {
        }
        pthread_join(s->acceptor, NULL);
    }
    for (unsigned i = 0; i < s->workers_started; i++) pthread_join(s->workers[i], NULL);
    if (s->sync_inited) {
        pthread_cond_destroy(&s->not_full);
        pthread_cond_destroy(&s->not_empty);
        pthread_mutex_destroy(&s->mu);
    }

    if (s->listen_fd >= 0) close(s->listen_fd);
    if (s->pipe_r >= 0) close(s->pipe_r);
    if (s->pipe_w >= 0) close(s->pipe_w);
    free(s->bind_addr);
    free(s->web_real);
    free(s->vendor_real);
    free(s);
    errno = saved;
}

static void report(const server_config *cfg, const char *stage) {
    int saved = errno;
    if (cfg->log != NULL) fprintf(cfg->log, "notchlog: %s: %s\n", stage, strerror(saved));
    errno = saved;
}

static char *resolve_dir(const char *path) {
    char *r = realpath(path, NULL);
    if (r == NULL) return NULL;
    struct stat st;
    if (stat(r, &st) != 0 || !S_ISDIR(st.st_mode)) {
        free(r);
        errno = ENOTDIR;
        return NULL;
    }
    return r;
}

int server_start(const server_config *cfg, server **out) {
    if (out != NULL) *out = NULL;
    if (cfg == NULL || out == NULL || cfg->bind_addr == NULL || cfg->web_root == NULL ||
        cfg->vendor_root == NULL || cfg->threads < MIN_THREADS || cfg->threads > MAX_THREADS ||
        cfg->read_timeout_ms <= 0 || cfg->request_deadline_ms < cfg->read_timeout_ms ||
        cfg->limits.max_head == 0) {
        errno = EINVAL;
        if (cfg != NULL) report(cfg, "configuração inválida");
        return -1;
    }

    struct sockaddr_storage ss;
    memset(&ss, 0, sizeof ss);
    socklen_t sslen;
    struct sockaddr_in *v4 = (struct sockaddr_in *)&ss;
    struct sockaddr_in6 *v6 = (struct sockaddr_in6 *)&ss;
    if (inet_pton(AF_INET, cfg->bind_addr, &v4->sin_addr) == 1) {
        v4->sin_family = AF_INET;
        v4->sin_port = htons(cfg->port);
        sslen = sizeof *v4;
    } else if (inet_pton(AF_INET6, cfg->bind_addr, &v6->sin6_addr) == 1) {
        v6->sin6_family = AF_INET6;
        v6->sin6_port = htons(cfg->port);
        sslen = sizeof *v6;
    } else {
        errno = EINVAL;
        report(cfg, "endereço de bind inválido");
        return -1;
    }

    server *s = calloc(1, sizeof *s);
    if (s == NULL) return -1;
    s->cfg = *cfg;
    s->listen_fd = s->pipe_r = s->pipe_w = -1;
    for (unsigned i = 0; i < MAX_THREADS; i++) s->active_fd[i] = -1;

    s->bind_addr = strdup(cfg->bind_addr);
    if (s->bind_addr == NULL) goto fail;
    s->cfg.bind_addr = s->bind_addr;
    s->web_real = resolve_dir(cfg->web_root);
    if (s->web_real == NULL) {
        report(cfg, cfg->web_root);
        goto fail;
    }
    s->vendor_real = resolve_dir(cfg->vendor_root);
    if (s->vendor_real == NULL) {
        report(cfg, cfg->vendor_root);
        goto fail;
    }
    s->cfg.web_root = s->web_real;
    s->cfg.vendor_root = s->vendor_real;
    s->web_len = strlen(s->web_real);
    s->vendor_len = strlen(s->vendor_real);

    s->listen_fd = socket(ss.ss_family, SOCK_STREAM, 0);
    if (s->listen_fd < 0) {
        report(cfg, "socket");
        goto fail;
    }
    set_cloexec(s->listen_fd);
    int one = 1;
    setsockopt(s->listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (bind(s->listen_fd, (struct sockaddr *)&ss, sslen) != 0) {
        report(cfg, "bind");
        goto fail;
    }
    if (listen(s->listen_fd, 128) != 0) {
        report(cfg, "listen");
        goto fail;
    }
    struct sockaddr_storage bound;
    socklen_t blen = sizeof bound;
    if (getsockname(s->listen_fd, (struct sockaddr *)&bound, &blen) != 0) goto fail;
    s->port = ntohs(bound.ss_family == AF_INET ? ((struct sockaddr_in *)&bound)->sin_port
                                               : ((struct sockaddr_in6 *)&bound)->sin6_port);
    set_nonblock(s->listen_fd, true);

    int p[2];
    if (pipe(p) != 0) goto fail;
    s->pipe_r = p[0];
    s->pipe_w = p[1];
    set_cloexec(p[0]);
    set_cloexec(p[1]);

    if (pthread_mutex_init(&s->mu, NULL) != 0) goto fail;
    if (pthread_cond_init(&s->not_empty, NULL) != 0) {
        pthread_mutex_destroy(&s->mu);
        goto fail;
    }
    if (pthread_cond_init(&s->not_full, NULL) != 0) {
        pthread_cond_destroy(&s->not_empty);
        pthread_mutex_destroy(&s->mu);
        goto fail;
    }
    s->sync_inited = true;

    for (unsigned i = 0; i < cfg->threads; i++) {
        s->args[i].s = s;
        s->args[i].idx = i;
        int e = pthread_create(&s->workers[i], NULL, worker_main, &s->args[i]);
        if (e != 0) {
            errno = e;
            goto fail_threads;
        }
        s->workers_started++;
    }
    int e = pthread_create(&s->acceptor, NULL, acceptor_main, s);
    if (e != 0) {
        errno = e;
        goto fail_threads;
    }
    s->acceptor_started = true;
    *out = s;
    return 0;

fail_threads:
    report(cfg, "pthread_create");
fail:
    teardown(s);
    return -1;
}

void server_stop(server *s) {
    if (s == NULL) return;
    teardown(s);
}
