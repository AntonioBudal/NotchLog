/*
 * storage.c — aleatoriedade, IDs, trava da pasta de dados, documentos atômicos, logs JSONL e
 * mutex por usuário. Contratos em storage.h; decisões em specs/002-storage-auth/research.md
 * (R2–R5, R14).
 */
#include "storage.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#define TMP_TAG ".tmp-"
#define TMP_HEX 8

typedef struct user_mutex {
    char id[STORAGE_ID_LEN + 1];
    pthread_mutex_t mu;
    struct user_mutex *next;
} user_mutex;

struct storage {
    char *dir;      /* caminho real */
    FILE *log;
    int lock_fd;
    pthread_mutex_t reg_mu; /* protege users */
    user_mutex *users;
};

/* ------------------------------------------------------------------------------------ */
/* Mensagens de erro por thread                                                          */

static _Thread_local char last_error[256];

const char *storage_last_error(void) { return last_error; }

static void set_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(last_error, sizeof last_error, fmt, ap);
    va_end(ap);
}

static void warn(const storage *st, const char *fmt, ...) {
    if (st == NULL || st->log == NULL) return;
    va_list ap;
    va_start(ap, fmt);
    fputs("notchlog: aviso: ", st->log);
    vfprintf(st->log, fmt, ap);
    fputc('\n', st->log);
    fflush(st->log);
    va_end(ap);
}

/* ------------------------------------------------------------------------------------ */
/* Aleatoriedade e IDs                                                                   */

int storage_random(void *buf, size_t n) {
    unsigned char *p = buf;
    while (n > 0) {
        ssize_t r = getrandom(p, n, 0);
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        p += r;
        n -= (size_t)r;
    }
    return 0;
}

static void to_hex(const unsigned char *in, size_t n, char *out) {
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        out[2 * i] = hex[in[i] >> 4];
        out[2 * i + 1] = hex[in[i] & 15];
    }
    out[2 * n] = '\0';
}

int storage_new_id(char out[STORAGE_ID_LEN + 1]) {
    unsigned char b[STORAGE_ID_LEN / 2];
    if (storage_random(b, sizeof b) != 0) return -1;
    to_hex(b, sizeof b, out);
    return 0;
}

static bool is_lower_hex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }

bool storage_valid_id(const char *s) {
    if (s == NULL) return false;
    for (size_t i = 0; i < STORAGE_ID_LEN; i++)
        if (!is_lower_hex(s[i])) return false;
    return s[STORAGE_ID_LEN] == '\0';
}

/* name: [a-z0-9_-]+ seguido exatamente de ext (".json" ou ".log"). */
static bool valid_name(const char *name, const char *ext) {
    if (name == NULL) return false;
    size_t n = strlen(name), el = strlen(ext);
    if (n <= el || strcmp(name + n - el, ext) != 0) return false;
    for (size_t i = 0; i < n - el; i++) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return false;
    }
    return true;
}

/* `.<algo>.tmp-<8 hex>` */
static bool is_tmp_name(const char *name) {
    size_t n = strlen(name), tl = strlen(TMP_TAG);
    if (n < 1 + 1 + tl + TMP_HEX || name[0] != '.') return false;
    const char *tag = name + n - TMP_HEX - tl;
    if (strncmp(tag, TMP_TAG, tl) != 0) return false;
    for (size_t i = n - TMP_HEX; i < n; i++)
        if (!is_lower_hex(name[i])) return false;
    return true;
}

/* ------------------------------------------------------------------------------------ */
/* Caminhos e fsync                                                                      */

/* Pasta do documento: raiz (user_id NULL) ou users/<id>. */
static int dir_path(const storage *st, const char *user_id, char *out, size_t cap) {
    int n = user_id == NULL ? snprintf(out, cap, "%s", st->dir)
                            : snprintf(out, cap, "%s/users/%s", st->dir, user_id);
    if (n < 0 || (size_t)n >= cap) {
        errno = ENAMETOOLONG;
        return -1;
    }
    return 0;
}

static int join(char *out, size_t cap, const char *a, const char *b) {
    int n = snprintf(out, cap, "%s/%s", a, b);
    if (n < 0 || (size_t)n >= cap) {
        errno = ENAMETOOLONG;
        return -1;
    }
    return 0;
}

static int fsync_dir(const char *path) {
    int fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return -1;
    int rc;
    do rc = fsync(fd);
    while (rc != 0 && errno == EINTR);
    int saved = errno;
    close(fd);
    errno = saved;
    return rc;
}

static int write_all(int fd, const char *p, size_t n) {
    while (n > 0) {
        ssize_t w = write(fd, p, n);
        if (w < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

/* ------------------------------------------------------------------------------------ */
/* Abertura, trava e limpeza                                                             */

/* Pastas abertas por este processo (caminhos reais), para recusar abertura dupla. */
typedef struct open_dir {
    char *path;
    struct open_dir *next;
} open_dir;
static pthread_mutex_t open_mu = PTHREAD_MUTEX_INITIALIZER;
static open_dir *open_list = NULL;

static bool open_list_add(const char *path) {
    pthread_mutex_lock(&open_mu);
    for (open_dir *o = open_list; o != NULL; o = o->next) {
        if (strcmp(o->path, path) == 0) {
            pthread_mutex_unlock(&open_mu);
            errno = EBUSY;
            return false;
        }
    }
    open_dir *o = malloc(sizeof *o);
    char *p = strdup(path);
    if (o == NULL || p == NULL) {
        free(o);
        free(p);
        pthread_mutex_unlock(&open_mu);
        errno = ENOMEM;
        return false;
    }
    o->path = p;
    o->next = open_list;
    open_list = o;
    pthread_mutex_unlock(&open_mu);
    return true;
}

static void open_list_remove(const char *path) {
    pthread_mutex_lock(&open_mu);
    for (open_dir **pp = &open_list; *pp != NULL; pp = &(*pp)->next) {
        if (strcmp((*pp)->path, path) == 0) {
            open_dir *o = *pp;
            *pp = o->next;
            free(o->path);
            free(o);
            break;
        }
    }
    pthread_mutex_unlock(&open_mu);
}

/* Cria a pasta com 0700 se não existir; avisa se já existe com modo aberto demais. */
static int ensure_dir(const storage *st, const char *path, bool check_mode) {
    if (mkdir(path, 0700) == 0) return 0;
    if (errno != EEXIST) return -1;
    struct stat sb;
    if (stat(path, &sb) != 0) return -1;
    if (!S_ISDIR(sb.st_mode)) {
        errno = ENOTDIR;
        return -1;
    }
    if (check_mode && (sb.st_mode & 077) != 0)
        warn(st, "pasta de dados '%s' tem permissões %03o (recomendado 700)", path,
             (unsigned)(sb.st_mode & 0777));
    return 0;
}

/* Remove temporários órfãos de uma pasta. */
static void clean_tmp(const storage *st, const char *path) {
    DIR *d = opendir(path);
    if (d == NULL) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (!is_tmp_name(e->d_name)) continue;
        char full[PATH_MAX];
        if (join(full, sizeof full, path, e->d_name) != 0) continue;
        if (unlink(full) == 0) warn(st, "temporário órfão removido: %s", full);
    }
    closedir(d);
}

static void clean_all_tmp(const storage *st) {
    clean_tmp(st, st->dir);
    char users[PATH_MAX];
    if (join(users, sizeof users, st->dir, "users") != 0) return;
    DIR *d = opendir(users);
    if (d == NULL) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (!storage_valid_id(e->d_name)) continue;
        char full[PATH_MAX];
        if (join(full, sizeof full, users, e->d_name) == 0) clean_tmp(st, full);
    }
    closedir(d);
}

int storage_open(const char *dir, FILE *log, storage **out, long *holder_pid, char *err,
                 size_t errcap) {
    if (out != NULL) *out = NULL;
    if (holder_pid != NULL) *holder_pid = 0;
    if (err != NULL && errcap > 0) err[0] = '\0';
    if (dir == NULL || *dir == '\0' || out == NULL) {
        errno = EINVAL;
        if (err) snprintf(err, errcap, "pasta de dados inválida");
        return -1;
    }

    storage *st = calloc(1, sizeof *st);
    if (st == NULL) {
        if (err) snprintf(err, errcap, "sem memória");
        return -1;
    }
    st->log = log;
    st->lock_fd = -1;
    bool listed = false;
    int saved;

    if (ensure_dir(st, dir, true) != 0) {
        saved = errno;
        if (err) snprintf(err, errcap, "pasta de dados '%s': %s", dir, strerror(saved));
        goto fail;
    }
    st->dir = realpath(dir, NULL);
    if (st->dir == NULL) {
        saved = errno;
        if (err) snprintf(err, errcap, "pasta de dados '%s': %s", dir, strerror(saved));
        goto fail;
    }
    if (!open_list_add(st->dir)) {
        saved = errno == ENOMEM ? ENOMEM : EBUSY;
        if (saved == EBUSY) {
            if (holder_pid) *holder_pid = (long)getpid();
            if (err)
                snprintf(err, errcap, "pasta de dados '%s' em uso pelo processo %ld", dir,
                         (long)getpid());
        } else if (err) {
            snprintf(err, errcap, "sem memória");
        }
        goto fail;
    }
    listed = true;

    char path[PATH_MAX];
    if (join(path, sizeof path, st->dir, "users") != 0 || ensure_dir(st, path, false) != 0) {
        saved = errno;
        if (err) snprintf(err, errcap, "pasta de dados '%s/users': %s", dir, strerror(saved));
        goto fail;
    }

    if (join(path, sizeof path, st->dir, ".lock") != 0) {
        saved = errno;
        goto fail_msg;
    }
    st->lock_fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (st->lock_fd < 0) {
        saved = errno;
        goto fail_msg;
    }
    struct flock fl;
    memset(&fl, 0, sizeof fl);
    fl.l_type = F_WRLCK;
    fl.l_whence = SEEK_SET;
    if (fcntl(st->lock_fd, F_SETLK, &fl) != 0) {
        if (errno != EACCES && errno != EAGAIN) {
            saved = errno;
            goto fail_msg;
        }
        struct flock q;
        memset(&q, 0, sizeof q);
        q.l_type = F_WRLCK;
        q.l_whence = SEEK_SET;
        long pid = 0;
        if (fcntl(st->lock_fd, F_GETLK, &q) == 0 && q.l_type != F_UNLCK) pid = (long)q.l_pid;
        if (holder_pid) *holder_pid = pid;
        if (err) snprintf(err, errcap, "pasta de dados '%s' em uso pelo processo %ld", dir, pid);
        saved = EBUSY;
        goto fail;
    }
    char pidbuf[32];
    int pl = snprintf(pidbuf, sizeof pidbuf, "%ld\n", (long)getpid());
    if (ftruncate(st->lock_fd, 0) != 0 || pwrite(st->lock_fd, pidbuf, (size_t)pl, 0) != pl) {
        saved = errno;
        goto fail_msg;
    }

    if (pthread_mutex_init(&st->reg_mu, NULL) != 0) {
        saved = ENOMEM;
        goto fail_msg;
    }
    clean_all_tmp(st);
    *out = st;
    return 0;

fail_msg:
    if (err) snprintf(err, errcap, "pasta de dados '%s': %s", dir, strerror(saved));
fail:
    if (st->lock_fd >= 0) close(st->lock_fd);
    if (listed) open_list_remove(st->dir);
    free(st->dir);
    free(st);
    errno = saved;
    return -1;
}

void storage_close(storage *st) {
    if (st == NULL) return;
    user_mutex *u = st->users;
    while (u != NULL) {
        user_mutex *next = u->next;
        pthread_mutex_destroy(&u->mu);
        free(u);
        u = next;
    }
    pthread_mutex_destroy(&st->reg_mu);
    if (st->lock_fd >= 0) close(st->lock_fd); /* fechar o fd libera a trava fcntl */
    open_list_remove(st->dir);
    free(st->dir);
    free(st);
}

const char *storage_dir(const storage *st) { return st->dir; }

FILE *storage_log(const storage *st) { return st->log; }

/* ------------------------------------------------------------------------------------ */
/* Pastas e mutex de usuário                                                             */

int storage_user_create(storage *st, const char *id) {
    if (!storage_valid_id(id)) {
        errno = EINVAL;
        set_error("ID de usuário inválido");
        return -1;
    }
    char users[PATH_MAX], path[PATH_MAX];
    if (join(users, sizeof users, st->dir, "users") != 0 ||
        join(path, sizeof path, users, id) != 0)
        return -1;
    if (mkdir(path, 0700) != 0 && errno != EEXIST) {
        set_error("criar %s: %s", path, strerror(errno));
        return -1;
    }
    if (fsync_dir(users) != 0) {
        set_error("fsync de %s: %s", users, strerror(errno));
        return -1;
    }
    return 0;
}

int storage_user_remove_empty(storage *st, const char *id) {
    if (!storage_valid_id(id)) {
        errno = EINVAL;
        return -1;
    }
    char path[PATH_MAX];
    if (dir_path(st, id, path, sizeof path) != 0) return -1;
    if (rmdir(path) != 0) {
        if (errno == ENOENT) return 0;
        if (errno == EEXIST) errno = ENOTEMPTY;
        return -1;
    }
    char users[PATH_MAX];
    if (join(users, sizeof users, st->dir, "users") == 0) fsync_dir(users);
    return 0;
}

/* Encontra (e cria, se create) o mutex do usuário. Segura reg_mu só durante a busca. */
static user_mutex *find_user(storage *st, const char *id, bool create) {
    pthread_mutex_lock(&st->reg_mu);
    user_mutex *u = st->users;
    while (u != NULL && strcmp(u->id, id) != 0) u = u->next;
    if (u == NULL && create) {
        u = calloc(1, sizeof *u);
        if (u != NULL) {
            if (pthread_mutex_init(&u->mu, NULL) != 0) {
                free(u);
                u = NULL;
            } else {
                memcpy(u->id, id, STORAGE_ID_LEN + 1);
                u->next = st->users;
                st->users = u;
            }
        }
    }
    pthread_mutex_unlock(&st->reg_mu);
    return u;
}

int storage_user_lock(storage *st, const char *id) {
    if (!storage_valid_id(id)) {
        errno = EINVAL;
        return -1;
    }
    user_mutex *u = find_user(st, id, true);
    if (u == NULL) {
        errno = ENOMEM;
        return -1;
    }
    pthread_mutex_lock(&u->mu);
    return 0;
}

void storage_user_unlock(storage *st, const char *id) {
    if (!storage_valid_id(id)) return;
    user_mutex *u = find_user(st, id, false);
    if (u != NULL) pthread_mutex_unlock(&u->mu);
}

/* Verificação (só com hooks) de que o chamador segura o lock do usuário. */
static int check_user_locked(storage *st, const char *user_id) {
#ifdef NOTCHLOG_TEST_HOOKS
    user_mutex *u = find_user(st, user_id, false);
    if (u == NULL) {
        errno = EDEADLK;
        set_error("lock do usuário %s não está seguro", user_id);
        return -1;
    }
    if (pthread_mutex_trylock(&u->mu) == 0) {
        pthread_mutex_unlock(&u->mu);
        errno = EDEADLK;
        set_error("lock do usuário %s não está seguro", user_id);
        return -1;
    }
#else
    (void)st;
    (void)user_id;
#endif
    return 0;
}

/* Valida user_id, nome e lock. 0 ou −1/errno. */
static int check_target(storage *st, const char *user_id, const char *name, const char *ext) {
    if (st == NULL || !valid_name(name, ext) || (user_id != NULL && !storage_valid_id(user_id))) {
        errno = EINVAL;
        set_error("nome de arquivo ou ID inválido");
        return -1;
    }
    if (user_id != NULL && check_user_locked(st, user_id) != 0) return -1;
    return 0;
}

/* true se v é objeto com "v": 1. */
static bool has_v1(const json_value *v) {
    if (v == NULL || json_type_of(v) != JSON_OBJECT) return false;
    const json_value *ver = json_object_get(v, "v");
    return ver != NULL && json_type_of(ver) == JSON_NUMBER && json_number(ver) == 1.0;
}

/* ------------------------------------------------------------------------------------ */
/* Gravação atômica                                                                      */

#ifdef NOTCHLOG_TEST_HOOKS
static storage_stage fail_stage = STORAGE_STAGE_NONE;
static int fail_err = 0;
static bool fail_crash = false;

void storage_test_fail_at(storage_stage stage, int err, bool crash) {
    fail_stage = stage;
    fail_err = err;
    fail_crash = crash;
}

/* true (e errno = err) se a etapa deve falhar agora; consome o gatilho. */
static bool hook_fail(storage_stage stage, bool *crash) {
    if (fail_stage == STORAGE_STAGE_NONE || fail_stage != stage) return false;
    *crash = fail_crash;
    errno = fail_err;
    fail_stage = STORAGE_STAGE_NONE;
    return true;
}
#define HOOK(stage, crashp) hook_fail(stage, crashp)
#else
#define HOOK(stage, crashp) ((void)(crashp), false)
#endif

static int atomic_write(const char *dir, const char *name, const char *data, size_t len) {
    unsigned char rnd[TMP_HEX / 2];
    if (storage_random(rnd, sizeof rnd) != 0) return -1;
    char hex[TMP_HEX + 1];
    to_hex(rnd, sizeof rnd, hex);

    char tmp[PATH_MAX], final[PATH_MAX];
    int n1 = snprintf(tmp, sizeof tmp, "%s/.%s" TMP_TAG "%s", dir, name, hex);
    int n2 = snprintf(final, sizeof final, "%s/%s", dir, name);
    if (n1 < 0 || (size_t)n1 >= sizeof tmp || n2 < 0 || (size_t)n2 >= sizeof final) {
        errno = ENAMETOOLONG;
        return -1;
    }

    bool crash = false;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) {
        set_error("criar temporário em %s: %s", dir, strerror(errno));
        return -1;
    }
    int saved;
    if (HOOK(STORAGE_STAGE_WRITE, &crash)) {
        saved = errno;
        if (crash) (void)!write(fd, data, len / 2); /* queda no meio da escrita */
        goto fail_open;
    }
    if (write_all(fd, data, len) != 0) {
        saved = errno;
        goto fail_open;
    }
    if (HOOK(STORAGE_STAGE_FSYNC, &crash) || fsync(fd) != 0) {
        saved = errno;
        goto fail_open;
    }
    if (HOOK(STORAGE_STAGE_CLOSE, &crash)) {
        saved = errno;
        goto fail_open;
    }
    if (close(fd) != 0) {
        saved = errno;
        goto fail_closed;
    }
    if (HOOK(STORAGE_STAGE_RENAME, &crash) || rename(tmp, final) != 0) {
        saved = errno;
        goto fail_closed;
    }
    if (HOOK(STORAGE_STAGE_DIRSYNC, &crash) || fsync_dir(dir) != 0) {
        saved = errno;
        set_error("fsync da pasta %s: %s", dir, strerror(saved));
        errno = saved;
        return -1;
    }
    return 0;

fail_open:
    close(fd);
fail_closed:
    if (!crash) unlink(tmp);
    set_error("gravar %s: %s", final, strerror(saved));
    errno = saved;
    return -1;
}

int storage_doc_write(storage *st, const char *user_id, const char *name, const json_value *doc) {
    if (check_target(st, user_id, name, ".json") != 0) return -1;
    if (!has_v1(doc)) {
        errno = EINVAL;
        set_error("documento precisa ser objeto com \"v\":1");
        return -1;
    }
    size_t len;
    char *text = json_serialize(doc, &len);
    if (text == NULL) {
        errno = EINVAL;
        set_error("documento não serializável");
        return -1;
    }
    char dir[PATH_MAX];
    int rc = dir_path(st, user_id, dir, sizeof dir);
    if (rc == 0) rc = atomic_write(dir, name, text, len);
    int saved = errno;
    free(text);
    errno = saved;
    return rc;
}

/* Lê o arquivo inteiro (até max bytes; maior → EFBIG). Buffer com NUL extra (free). */
static char *read_all(const char *path, size_t max, size_t *len) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return NULL;
    size_t cap = 4096, n = 0;
    char *buf = malloc(cap + 1);
    int saved = 0;
    while (buf != NULL) {
        if (n == cap) {
            if (cap > max) {
                saved = EFBIG;
                break;
            }
            cap *= 2;
            char *nb = realloc(buf, cap + 1);
            if (nb == NULL) {
                saved = ENOMEM;
                break;
            }
            buf = nb;
        }
        ssize_t r = read(fd, buf + n, cap - n);
        if (r < 0) {
            if (errno == EINTR) continue;
            saved = errno;
            break;
        }
        if (r == 0) break;
        n += (size_t)r;
        if (n > max) {
            saved = EFBIG;
            break;
        }
    }
    if (buf == NULL) saved = ENOMEM;
    close(fd);
    if (saved != 0) {
        free(buf);
        errno = saved;
        return NULL;
    }
    buf[n] = '\0';
    *len = n;
    return buf;
}

int storage_doc_read(storage *st, const char *user_id, const char *name, json_value **out) {
    if (out != NULL) *out = NULL;
    if (out == NULL) {
        errno = EINVAL;
        return -1;
    }
    if (check_target(st, user_id, name, ".json") != 0) return -1;
    char dir[PATH_MAX], path[PATH_MAX];
    if (dir_path(st, user_id, dir, sizeof dir) != 0 || join(path, sizeof path, dir, name) != 0)
        return -1;
    size_t len = 0;
    char *text = read_all(path, JSON_DEFAULT_MAX_SIZE, &len);
    if (text == NULL) {
        int saved = errno;
        if (saved == EFBIG) {
            set_error("%s: maior que o limite de %u bytes", name, JSON_DEFAULT_MAX_SIZE);
            saved = EINVAL;
        } else {
            set_error("%s: %s", name, strerror(saved));
        }
        errno = saved;
        return -1;
    }
    json_error je;
    json_value *v = json_parse(text, len, NULL, &je);
    free(text);
    if (v == NULL) {
        set_error("JSON inválido (linha %zu, coluna %zu: %s)", je.line, je.column, je.message);
        errno = je.code == JSON_ERR_NOMEM ? ENOMEM : EINVAL;
        return -1;
    }
    if (!has_v1(v)) {
        json_free(v);
        set_error("documento não é objeto com \"v\":1");
        errno = EINVAL;
        return -1;
    }
    *out = v;
    return 0;
}

/* ------------------------------------------------------------------------------------ */
/* Logs JSONL                                                                            */

#define LOG_CHUNK 65536

/* Valida o alvo de um log (sempre por usuário) e monta pasta e caminho. */
static int log_target(storage *st, const char *user_id, const char *name, char *dir,
                      size_t dcap, char *path, size_t pcap) {
    if (user_id == NULL) {
        errno = EINVAL;
        set_error("logs são sempre por usuário");
        return -1;
    }
    if (check_target(st, user_id, name, ".log") != 0) return -1;
    if (dir_path(st, user_id, dir, dcap) != 0 || join(path, pcap, dir, name) != 0) return -1;
    return 0;
}

typedef enum {
    LINE_OK,     /* JSON válido com "v":1 */
    LINE_BROKEN, /* não é JSON: resto de queda se for a última linha */
    LINE_DAMAGE, /* íntegra, mas esta versão não a entende (outra versão, longa, profunda) */
    LINE_NOMEM
} line_kind;

/* Classifica uma linha completa (sem o '\n'). Com LINE_OK e out != NULL, *out recebe a árvore
 * (posse do chamador). */
static line_kind classify_line(const char *line, size_t len, json_value **out) {
    if (out != NULL) *out = NULL;
    if (len > STORAGE_LOG_LINE_MAX) return LINE_DAMAGE;
    json_error je;
    json_value *v = json_parse(line, len, NULL, &je);
    if (v == NULL) {
        if (je.code == JSON_ERR_NOMEM) return LINE_NOMEM;
        return je.code == JSON_ERR_DEPTH ? LINE_DAMAGE : LINE_BROKEN;
    }
    if (!has_v1(v)) {
        json_free(v);
        return LINE_DAMAGE;
    }
    if (out != NULL) *out = v;
    else json_free(v);
    return LINE_OK;
}

static int pread_all(int fd, char *buf, size_t n, off_t off) {
    while (n > 0) {
        ssize_t r = pread(fd, buf, n, off);
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (r == 0) {
            errno = EIO;
            return -1;
        }
        buf += r;
        off += r;
        n -= (size_t)r;
    }
    return 0;
}

/* *start = posição logo após o último '\n' antes de end (0 se não houver). 0 / −1. */
static int line_start(int fd, off_t end, off_t *start) {
    char buf[4096];
    *start = 0;
    while (end > 0) {
        off_t from = end > (off_t)sizeof buf ? end - (off_t)sizeof buf : 0;
        size_t n = (size_t)(end - from);
        if (pread_all(fd, buf, n, from) != 0) return -1;
        for (size_t i = n; i-- > 0;) {
            if (buf[i] == '\n') {
                *start = from + (off_t)i + 1;
                return 0;
            }
        }
        end = from;
    }
    return 0;
}

/* Classifica a linha completa que termina no '\n' em end − 1; *start recebe o seu início.
 * 0 / −1 com errno. */
static int classify_at(int fd, off_t end, off_t *start, line_kind *kind) {
    if (line_start(fd, end - 1, start) != 0) return -1;
    size_t len = (size_t)(end - 1 - *start);
    if (len > STORAGE_LOG_LINE_MAX) {
        *kind = LINE_DAMAGE;
        return 0;
    }
    char *line = malloc(len + 1);
    if (line == NULL) return -1;
    int rc = pread_all(fd, line, len, *start);
    if (rc == 0) {
        *kind = classify_line(line, len, NULL);
        if (*kind == LINE_NOMEM) {
            errno = ENOMEM;
            rc = -1;
        }
    }
    int saved = errno;
    free(line);
    errno = saved;
    return rc;
}

/*
 * Confere o fim do arquivo antes de anexar e corta o resto de uma queda: um fragmento sem '\n' ou
 * uma última linha completa que não é JSON. A linha anterior ao corte precisa ser válida; senão,
 * ou se a última linha for dano, −1/EBADMSG sem tocar no arquivo. *size = tamanho final.
 */
static int repair_tail(const storage *st, int fd, const char *path, off_t *size) {
    struct stat sb;
    if (fstat(fd, &sb) != 0) return -1;
    *size = sb.st_size;
    if (sb.st_size == 0) return 0;

    off_t keep, start;
    line_kind kind;
    if (line_start(fd, sb.st_size, &keep) != 0) return -1;
    if (keep == sb.st_size) { /* termina em '\n' */
        if (classify_at(fd, keep, &start, &kind) != 0) return -1;
        if (kind == LINE_OK) return 0;
        if (kind == LINE_DAMAGE) {
            errno = EBADMSG;
            return -1;
        }
        keep = start;
    }
    if (keep > 0) {
        if (classify_at(fd, keep, &start, &kind) != 0) return -1;
        if (kind != LINE_OK) {
            errno = EBADMSG;
            return -1;
        }
    }
    if (ftruncate(fd, keep) != 0) return -1;
    *size = keep;
    warn(st, "%s: última linha incompleta removida antes de anexar (%lld bytes)", path,
         (long long)(sb.st_size - keep));
    return fsync(fd);
}

#ifdef NOTCHLOG_TEST_HOOKS
static storage_stage append_fail_stage = STORAGE_STAGE_NONE;
static int append_fail_err = 0;

void storage_test_fail_append(storage_stage stage, int err) {
    append_fail_stage = stage;
    append_fail_err = err;
}

/* true (e errno) se a etapa do append deve falhar agora; consome o gatilho. */
static bool append_hook(storage_stage stage) {
    if (append_fail_stage == STORAGE_STAGE_NONE || append_fail_stage != stage) return false;
    append_fail_stage = STORAGE_STAGE_NONE;
    errno = append_fail_err;
    return true;
}
#else
#define append_hook(stage) false
#endif

/* Grava a linha e faz fsync. 0 / −1 com errno; em falha a linha pode ter ficado pela metade. */
static int append_line(int fd, const char *line, size_t len) {
#ifdef NOTCHLOG_TEST_HOOKS
    if (append_fail_stage == STORAGE_STAGE_WRITE) (void)!write(fd, line, len / 2);
#endif
    if (append_hook(STORAGE_STAGE_WRITE) || write_all(fd, line, len) != 0) return -1;
    if (append_hook(STORAGE_STAGE_FSYNC)) return -1;
    int f;
    do f = fsync(fd);
    while (f != 0 && errno == EINTR);
    return f;
}

int storage_log_append(storage *st, const char *user_id, const char *name,
                       const json_value *event) {
    char dir[PATH_MAX], path[PATH_MAX];
    if (log_target(st, user_id, name, dir, sizeof dir, path, sizeof path) != 0) return -1;
    if (!has_v1(event)) {
        errno = EINVAL;
        set_error("evento precisa ser objeto com \"v\":1");
        return -1;
    }
    size_t len;
    char *text = json_serialize(event, &len);
    if (text == NULL || len > STORAGE_LOG_LINE_MAX) {
        free(text);
        errno = EINVAL;
        set_error("evento não serializável ou maior que o limite de linha");
        return -1;
    }
    char *line = realloc(text, len + 1);
    if (line == NULL) {
        free(text);
        errno = ENOMEM;
        return -1;
    }
    line[len] = '\n';

    bool created = false;
    int fd = open(path, O_RDWR | O_APPEND | O_CLOEXEC);
    if (fd < 0 && errno == ENOENT) {
        fd = open(path, O_RDWR | O_APPEND | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        created = fd >= 0;
    }
    int rc = -1, saved = 0;
    if (fd < 0) {
        saved = errno;
        set_error("abrir %s: %s", path, strerror(saved));
        goto out;
    }
    if (created && fsync_dir(dir) != 0) {
        saved = errno;
        goto out_fd;
    }
    off_t size;
    if (repair_tail(st, fd, path, &size) != 0) {
        saved = errno;
        goto out_fd;
    }
    if (append_line(fd, line, len + 1) != 0) {
        saved = errno;
        /* O evento foi recusado: não pode reaparecer na próxima leitura. */
        if (ftruncate(fd, size) != 0 || fsync(fd) != 0)
            warn(st, "%s: não foi possível desfazer um evento não gravado: %s", path,
                 strerror(errno));
        goto out_fd;
    }
    rc = 0;
out_fd:
    if (rc != 0) set_error("anexar a %s: %s", path, strerror(saved));
    close(fd);
out:
    free(line);
    errno = saved;
    return rc;
}

typedef struct {
    const storage *st;
    const char *path;
    storage_log_cb cb;
    void *ctx;
    size_t line_no;
    size_t pending_bad; /* linha completa inválida ainda sem saber se é a última (0 = nenhuma),
                           ou a linha danificada quando a leitura falha com EBADMSG */
} log_reader;

/* Processa uma linha completa. Retorna 0 para seguir, ≠ 0 para parar com esse valor
 * (−1 com errno = EBADMSG para dano, ou ENOMEM). */
static int log_line(log_reader *lr, const char *line, size_t len, bool too_long) {
    lr->line_no++;
    if (lr->pending_bad != 0) {
        errno = EBADMSG;
        return -1;
    }
    json_value *v = NULL;
    line_kind kind = too_long ? LINE_DAMAGE : classify_line(line, len, &v);
    if (kind == LINE_NOMEM) {
        errno = ENOMEM;
        return -1;
    }
    if (kind != LINE_OK) {
        lr->pending_bad = lr->line_no;
        if (kind == LINE_BROKEN) return 0; /* só é dano se não for a última */
        errno = EBADMSG;
        return -1;
    }
    int rc = lr->cb ? lr->cb(lr->ctx, v, lr->line_no) : 0;
    json_free(v);
    return rc;
}

int storage_log_read(storage *st, const char *user_id, const char *name, storage_log_cb cb,
                     void *ctx, size_t *bad_line) {
    if (bad_line != NULL) *bad_line = 0;
    char dir[PATH_MAX], path[PATH_MAX];
    if (log_target(st, user_id, name, dir, sizeof dir, path, sizeof path) != 0) return -1;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        if (errno == ENOENT) return 0;
        set_error("abrir %s: %s", path, strerror(errno));
        return -1;
    }
    char *chunk = malloc(LOG_CHUNK);
    size_t cap = 4096, ll = 0, partial = 0; /* partial: bytes da linha atual, mesmo além do cap */
    char *line = malloc(cap);
    log_reader lr = {.st = st, .path = path, .cb = cb, .ctx = ctx};
    int rc = 0, saved = 0;
    if (chunk == NULL || line == NULL) {
        saved = ENOMEM;
        rc = -1;
        goto out;
    }
    for (;;) {
        ssize_t r = read(fd, chunk, LOG_CHUNK);
        if (r < 0) {
            if (errno == EINTR) continue;
            saved = errno;
            rc = -1;
            goto out;
        }
        if (r == 0) break;
        size_t i = 0;
        while (i < (size_t)r) {
            char *nl = memchr(chunk + i, '\n', (size_t)r - i);
            size_t n = nl ? (size_t)(nl - (chunk + i)) : (size_t)r - i;
            /* Acumula até STORAGE_LOG_LINE_MAX + 1 bytes; o excesso só é contado. */
            size_t room = STORAGE_LOG_LINE_MAX + 1 > ll ? STORAGE_LOG_LINE_MAX + 1 - ll : 0;
            size_t take = n < room ? n : room;
            if (ll + take > cap) {
                size_t nc = cap;
                while (nc < ll + take) nc *= 2;
                char *nb = realloc(line, nc);
                if (nb == NULL) {
                    saved = ENOMEM;
                    rc = -1;
                    goto out;
                }
                line = nb;
                cap = nc;
            }
            memcpy(line + ll, chunk + i, take);
            ll += take;
            partial += n;
            i += n;
            if (nl != NULL) {
                i++; /* '\n' */
                rc = log_line(&lr, line, ll, partial > STORAGE_LOG_LINE_MAX);
                ll = partial = 0;
                if (rc != 0) {
                    saved = errno;
                    goto out;
                }
            }
        }
    }
    if (partial > 0) {
        if (lr.pending_bad != 0) {
            rc = -1;
            saved = EBADMSG;
            goto out;
        }
        warn(st, "%s: última linha incompleta ignorada (%zu bytes)", path, partial);
    } else if (lr.pending_bad != 0) {
        warn(st, "%s: última linha inválida ignorada (linha %zu)", path, lr.pending_bad);
        lr.pending_bad = 0;
    }
out:
    if (rc == -1 && saved == EBADMSG) {
        if (bad_line != NULL) *bad_line = lr.pending_bad;
        set_error("%s: linha %zu inválida", path, lr.pending_bad);
    } else if (rc == -1) {
        set_error("ler %s: %s", path, strerror(saved));
    }
    free(chunk);
    free(line);
    close(fd);
    if (rc == -1) errno = saved;
    return rc;
}
