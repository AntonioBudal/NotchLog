/*
 * net_util.c — implementação do cliente TCP de teste. Contratos em net_util.h.
 */
#include "net_util.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

double net_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

void net_sleep_ms(int ms) {
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000L};
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
    }
}

int net_connect(uint16_t port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, (struct sockaddr *)&a, sizeof a) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int net_send_all(int fd, const void *buf, size_t n) {
    const char *p = buf;
    while (n > 0) {
        ssize_t w = send(fd, p, n, MSG_NOSIGNAL);
        if (w < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

int net_send_slow(int fd, const void *buf, size_t n, int delay_ms) {
    const char *p = buf;
    for (size_t i = 0; i < n; i++) {
        if (net_send_all(fd, p + i, 1) != 0) return -1;
        if (i + 1 < n) net_sleep_ms(delay_ms);
    }
    return 0;
}

static void parse_response(net_response *r) {
    const char *end = NULL;
    size_t sep = 0;
    for (size_t i = 0; i + 4 <= r->raw_len; i++) {
        if (memcmp(r->raw + i, "\r\n\r\n", 4) == 0) {
            end = r->raw + i;
            sep = 4;
            break;
        }
    }
    if (end == NULL) return;
    size_t hl = (size_t)(end - r->raw);
    r->head_copy = malloc(hl + 1);
    if (r->head_copy == NULL) return;
    memcpy(r->head_copy, r->raw, hl);
    r->head_copy[hl] = '\0';
    r->body = end + sep;
    r->body_len = r->raw_len - hl - sep;

    char *save = r->head_copy;
    char *line = save;
    char *nl = strstr(line, "\r\n");
    if (nl) *nl = '\0';
    if (strncmp(line, "HTTP/1.1 ", 9) == 0) r->status = atoi(line + 9);
    while (nl && r->header_count < NET_MAX_HEADERS) {
        line = nl + 2;
        nl = strstr(line, "\r\n");
        if (nl) *nl = '\0';
        char *colon = strchr(line, ':');
        if (colon == NULL) continue;
        *colon = '\0';
        char *v = colon + 1;
        while (*v == ' ') v++;
        r->hnames[r->header_count] = line;
        r->hvalues[r->header_count] = v;
        r->header_count++;
    }
}

net_response *net_read_response(int fd, int timeout_ms) {
    net_response *r = calloc(1, sizeof *r);
    if (r == NULL) return NULL;
    size_t cap = 4096;
    r->raw = malloc(cap + 1);
    if (r->raw == NULL) {
        free(r);
        return NULL;
    }
    double t0 = net_now_ms();
    for (;;) {
        double left = (double)timeout_ms - (net_now_ms() - t0);
        if (left <= 0) break;
        struct pollfd pfd = {.fd = fd, .events = POLLIN};
        int pr = poll(&pfd, 1, (int)left + 1);
        if (pr < 0 && errno == EINTR) continue;
        if (pr <= 0) break;
        if (r->raw_len == cap) {
            char *nb = realloc(r->raw, cap * 2 + 1);
            if (nb == NULL) break;
            r->raw = nb;
            cap *= 2;
        }
        ssize_t n = recv(fd, r->raw + r->raw_len, cap - r->raw_len, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            r->eof = true; /* EOF ou RST: o servidor encerrou */
            break;
        }
        r->raw_len += (size_t)n;
    }
    r->elapsed_ms = net_now_ms() - t0;
    r->raw[r->raw_len] = '\0';
    parse_response(r);
    return r;
}

net_response *net_request(uint16_t port, const char *req, size_t len) {
    int fd = net_connect(port);
    if (fd < 0) return NULL;
    net_send_all(fd, req, len); /* o servidor pode recusar antes do fim; lê assim mesmo */
    net_response *r = net_read_response(fd, 5000);
    close(fd);
    return r;
}

net_response *net_request_str(uint16_t port, const char *req) {
    return net_request(port, req, strlen(req));
}

const char *net_header(const net_response *r, const char *name) {
    if (r == NULL) return NULL;
    for (size_t i = 0; i < r->header_count; i++)
        if (strcasecmp(r->hnames[i], name) == 0) return r->hvalues[i];
    return NULL;
}

bool net_body_contains(const net_response *r, const char *needle) {
    if (r == NULL) return false;
    size_t n = strlen(needle);
    /* busca no buffer inteiro, inclusive cabeça, para pegar qualquer vazamento */
    if (n == 0 || n > r->raw_len) return false;
    for (size_t i = 0; i + n <= r->raw_len; i++)
        if (memcmp(r->raw + i, needle, n) == 0) return true;
    return false;
}

void net_response_free(net_response *r) {
    if (r == NULL) return;
    free(r->head_copy);
    free(r->raw);
    free(r);
}
