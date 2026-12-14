/*
 * auth.h — contas, senhas, sessões e limitação de tentativas do Notchlog.
 *
 * Responsabilidades:
 * - validar e normalizar nomes de usuário (3–32 bytes, [a-z0-9_-], convertido para minúsculas)
 *   e senhas (8–1024 bytes);
 * - hash de senha com Argon2i (Monocypher) em formato PHC
 *   `$argon2i$v=19$m=<M>,t=<T>,p=1$<sal b64>$<hash b64>` (base64 padrão sem '=');
 * - índice users.json em memória (carregado em auth_open; reescrito atomicamente a cada
 *   cadastro via storage);
 * - cadastro, login com limitação de tentativas por nome, sessões em memória com expiração
 *   absoluta e formatação dos cabeçalhos Set-Cookie.
 * Não conhece sockets: server.c só traduz auth_result em HTTP.
 *
 * Threads e locks (research R14). Um `auth` pode ser usado por várias threads ao mesmo tempo.
 * Locks internos, cada um protegendo só o seu estado:
 *   - índice   (contas em memória + gravação de users.json): pode chamar storage, que toma o
 *              registro interno de usuários → nunca o inverso;
 *   - sessões  (tabela de sessões): folha, nunca segura outro lock;
 *   - tentativas (contadores de login): folha, nunca segura outro lock.
 * REGRA: auth_hash_password e auth_verify_password (Argon2i) NUNCA são chamadas segurando
 * qualquer lock — nem os internos, nem o de usuário do storage. Com NOTCHLOG_TEST_HOOKS isso é
 * verificado e cada violação incrementa auth_test_lock_violations().
 *
 * Segredos: senhas, tokens e hashes nunca são registrados em log; buffers temporários com
 * segredos são apagados com crypto_wipe. As sessões guardam só BLAKE2b-256 do token.
 *
 * Posse: auth_open devolve um `auth` do chamador (auth_close). Todas as demais funções
 * escrevem em buffers do chamador; nenhuma devolve memória alocada.
 */
#ifndef NOTCHLOG_AUTH_H
#define NOTCHLOG_AUTH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "storage.h"

typedef struct auth auth; /* opaco */

#define AUTH_USERNAME_MIN 3
#define AUTH_USERNAME_MAX 32
#define AUTH_PASSWORD_MIN 8
#define AUTH_PASSWORD_MAX 1024
#define AUTH_TOKEN_HEX_LEN 64
#define AUTH_COOKIE_NAME "notchlog_session"
#define AUTH_PHC_MAX 160

/* Usuário autenticado (cópia; sem ponteiros). */
typedef struct {
    char id[STORAGE_ID_LEN + 1];
    char username[AUTH_USERNAME_MAX + 1];
} auth_user;

typedef struct {
    bool allow_signup;            /* cadastro pela web; padrão false */
    bool secure_cookie;           /* acrescenta "; Secure" ao cookie; padrão false */
    uint32_t kdf_blocks;          /* KiB do Argon2i; padrão 65536 (mínimo 8) */
    uint32_t kdf_passes;          /* passadas; padrão 3 (mínimo 1) */
    uint32_t session_ttl_s;       /* expiração absoluta; padrão 2592000 (30 dias) */
    size_t max_sessions_per_user; /* padrão 32; a mais antiga do usuário sai ao exceder */
    size_t max_sessions_total;    /* padrão 10000; varre expiradas, depois sai a mais antiga */
    unsigned throttle_after;      /* falhas seguidas antes do bloqueio; padrão 5 */
    uint32_t throttle_base_ms;    /* primeiro bloqueio; padrão 1000 (dobra a cada falha) */
    uint32_t throttle_max_ms;     /* teto do bloqueio; padrão 300000 */
    size_t throttle_capacity;     /* nomes acompanhados; padrão 4096 (LRU ao encher) */
    double (*clock)(void *ctx);   /* ms monotônicos; NULL = CLOCK_MONOTONIC */
    void *clock_ctx;
} auth_config;

typedef enum {
    AUTH_OK = 0,
    AUTH_ERR_INVALID_USERNAME,
    AUTH_ERR_INVALID_PASSWORD,
    AUTH_ERR_USERNAME_TAKEN,
    AUTH_ERR_SIGNUP_DISABLED,
    AUTH_ERR_INVALID_CREDENTIALS,
    AUTH_ERR_THROTTLED,
    AUTH_ERR_INTERNAL /* E/S, aleatoriedade ou memória; errno preservado */
} auth_result;

/* Preenche *cfg com os padrões acima (data-model.md "Configuração"). */
void auth_config_default(auth_config *cfg);

/*
 * Carrega <data-dir>/users.json via st (st não é copiado e deve viver mais que o auth).
 * Arquivo ausente = índice vazio (não é criado). A config é copiada.
 * Sucesso: 0 e *out (posse do chamador → auth_close).
 * Falha: −1 e mensagem em err[errcap] (se err != NULL); o arquivo nunca é alterado.
 *   errno = EINVAL: config inválida ou users.json inválido (JSON quebrado, "v" != 1, users
 *   não array, conta sem campo obrigatório, ID/nome inválido ou duplicado). Para índice
 *   inválido, err recebe só o motivo (ex.: "nome duplicado: ana").
 *   Outros errno: E/S ou memória.
 */
int auth_open(const auth_config *cfg, storage *st, auth **out, char *err, size_t errcap);

/* Libera tudo (sessões incluídas). NULL é ignorado. Nenhuma outra thread pode estar usando. */
void auth_close(auth *a);

/* Config em uso (emprestada, válida até auth_close). */
const auth_config *auth_get_config(const auth *a);

/* Converte in[0..len) para minúsculas em out (terminado em NUL) e valida (3–32 bytes de
 * [a-z0-9_-] depois da conversão). 0 / −1 (out indefinido). */
int auth_normalize_username(const char *in, size_t len, char out[AUTH_USERNAME_MAX + 1]);

/* true se 8 ≤ len ≤ 1024. */
bool auth_password_len_ok(size_t len);

/*
 * Hash da senha pw[0..len) com sal aleatório de 16 bytes e os parâmetros kdf de a; grava o
 * PHC (terminado em NUL) em out. 0 / −1 com errno (ENOMEM para a área de trabalho, falha de
 * getrandom). Nunca chamar segurando lock.
 */
int auth_hash_password(const auth *a, const uint8_t *pw, size_t len, char out[AUTH_PHC_MAX]);

/*
 * Verifica pw[0..len) contra o PHC em tempo constante (crypto_verify32). Parâmetros vêm do
 * PHC e são limitados: 8 ≤ m ≤ 262144, 1 ≤ t ≤ 10, p = 1, sal de 8 a 64 bytes, hash de 32.
 * Retorna 1 confere, 0 não confere, −1 PHC inválido ou sem memória. Nunca chamar segurando lock.
 */
int auth_verify_password(const char *phc, const uint8_t *pw, size_t len);

/*
 * Cadastro (research R7). Valida nome e senha, verifica unicidade, calcula o hash fora de
 * lock, revalida, cria users/<id>/ e regrava users.json atomicamente antes de inserir na
 * memória. via_cli = true ignora allow_signup.
 * Ordem das validações: signup → nome → senha → unicidade.
 * AUTH_OK: *out preenchido (se out != NULL). AUTH_ERR_INTERNAL: nada muda (memória e disco),
 * a pasta criada é removida.
 */
auth_result auth_create_user(auth *a, const char *username, size_t ulen, const uint8_t *pw,
                             size_t plen, bool via_cli, auth_user *out);

/* true se o nome (já normalizado) existe no índice. */
bool auth_user_exists(auth *a, const char *normalized);

/*
 * Login (research R9). Nome ou senha fora do formato → AUTH_ERR_INVALID_CREDENTIALS sem hash.
 * Bloqueio ativo para o nome, ou outra verificação em andamento para ele → AUTH_ERR_THROTTLED
 * com *retry_after_s ≥ 1 (segundos, arredondado para cima), sem hash.
 * Nome inexistente verifica contra um PHC fantasma de mesmo custo e conta tentativas igual.
 * AUTH_OK: *out e token_hex (64 hex + NUL) preenchidos e sessão criada.
 * AUTH_ERR_INVALID_CREDENTIALS: nada criado. AUTH_ERR_INTERNAL: errno preservado.
 * retry_after_s pode ser NULL.
 */
auth_result auth_login(auth *a, const char *username, size_t ulen, const uint8_t *pw,
                       size_t plen, auth_user *out, char token_hex[AUTH_TOKEN_HEX_LEN + 1],
                       unsigned *retry_after_s);

/* token_hex com exatamente 64 chars [0-9a-f] + NUL. true e *out (se não NULL) se a sessão
 * está ativa; sessão expirada é removida e dá false. Não renova a expiração. */
bool auth_session_get(auth *a, const char *token_hex, auth_user *out);

/* Remove a sessão do token, se existir. Idempotente; token mal formado é ignorado. */
void auth_logout(auth *a, const char *token_hex);

/* Número de sessões na tabela (inclui expiradas ainda não varridas). Para testes. */
size_t auth_session_count(auth *a);

/* Escrevem em out o cabeçalho completo "Set-Cookie: ...\r\n" de criação (com o token) ou de
 * remoção (valor vazio, Max-Age=0), terminado em NUL. Retornam os bytes escritos (sem o NUL)
 * ou 0 se não couber em cap. */
size_t auth_format_set_cookie(const auth *a, const char *token_hex, char *out, size_t cap);
size_t auth_format_clear_cookie(const auth *a, char *out, size_t cap);

#ifdef NOTCHLOG_TEST_HOOKS
/* Número de vezes que Argon2i foi chamado com algum lock interno do auth seguro pela thread. */
unsigned long auth_test_lock_violations(void);
#endif

#endif
