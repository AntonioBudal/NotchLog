/*
 * storage.h — armazenamento em texto legível do Notchlog.
 *
 * Responsabilidades: aleatoriedade (getrandom), IDs de 16 hex, trava da pasta de dados entre
 * processos, documentos JSON gravados atomicamente, logs JSONL append-only e o registro de
 * mutex por usuário. Não conhece contas, senhas nem HTTP.
 *
 * Layout da pasta de dados (data-model.md):
 *
 *   <data-dir>/              0700
 *   ├── .lock                0600  trava fcntl + PID do dono
 *   ├── users.json           0600  índice de usuários (gravado pelo módulo auth)
 *   └── users/               0700
 *       └── <id>/            0700  pasta isolada de cada usuário
 *           ├── <doc>.json         documentos (substituição atômica)
 *           └── <log>.log          logs JSONL (append-only, fsync por evento)
 *
 * Temporários da gravação atômica: `.<nome>.tmp-<8 hex>` na mesma pasta do destino; nunca são
 * lidos e storage_open remove os órfãos.
 *
 * Threads e ordem de locks (research R14):
 * - storage_random, storage_new_id e storage_valid_id são reentrantes e sem estado.
 * - Um `storage` pode ser usado por várias threads ao mesmo tempo.
 * - Funções de documento/log POR USUÁRIO (user_id != NULL) exigem que o chamador segure o
 *   mutex desse usuário (storage_user_lock). Com NOTCHLOG_TEST_HOOKS isso é verificado e a
 *   chamada falha com EDEADLK se o lock não estiver seguro.
 * - Documentos na raiz (user_id == NULL) são serializados pelo chamador (o módulo auth grava
 *   users.json sob o mutex do índice).
 * - Ordem permitida: index (auth) → registro interno de usuários → user[id]. Nunca o inverso.
 *
 * Convenção de retorno: int 0 em sucesso, −1 com errno em falha, salvo indicação.
 * Mensagens de erro detalhadas (em português) ficam em storage_last_error(), por thread.
 */
#ifndef NOTCHLOG_STORAGE_H
#define NOTCHLOG_STORAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "json.h"

typedef struct storage storage; /* opaco */

#define STORAGE_ID_LEN 16 /* chars hex, sem NUL */

/* Tamanho máximo de uma linha de log (sem o '\n'); linhas maiores são inválidas. */
#define STORAGE_LOG_LINE_MAX (1024u * 1024u)

/* Preenche buf com n bytes de getrandom (repete em EINTR/leitura curta). 0 / −1 com errno.
 * Nunca usa fonte mais fraca como alternativa. */
int storage_random(void *buf, size_t n);

/* Gera um ID: 16 hex minúsculos + NUL em out[17]. 0 / −1 (falha de getrandom). */
int storage_new_id(char out[STORAGE_ID_LEN + 1]);

/* true se s tem exatamente 16 chars [0-9a-f] seguidos de NUL. NULL → false. */
bool storage_valid_id(const char *s);

/*
 * Abre a pasta de dados `dir`:
 * - cria `dir` e `dir/users` com 0700 se não existirem (uma pasta pré-existente com modo mais
 *   aberto que 0700 não é alterada, mas gera um aviso em log);
 * - cria/abre `.lock` (0600), toma a trava fcntl(F_SETLK, F_WRLCK) sem esperar e grava o PID;
 * - recusa abrir duas vezes o mesmo caminho real no mesmo processo;
 * - remove temporários órfãos `.*.tmp-*` da raiz e de cada `users/<id>/`.
 * log: destino de avisos (pode ser NULL); não é copiado, deve viver até storage_close.
 * Sucesso: 0 e *out (posse do chamador → storage_close).
 * Falha: −1 com errno (EBUSY = trava em uso; *holder_pid recebe o PID do dono se
 * holder_pid != NULL) e mensagem sem prefixo em err[errcap] (se err != NULL), por exemplo
 * "pasta de dados 'data' em uso pelo processo 1234".
 */
int storage_open(const char *dir, FILE *log, storage **out, long *holder_pid, char *err,
                 size_t errcap);

/* Libera a trava, destrói os mutexes de usuário e libera st. NULL é ignorado.
 * Nenhuma outra thread pode estar usando st. */
void storage_close(storage *st);

/* Caminho real (absoluto) da pasta de dados. Emprestado, válido até storage_close. */
const char *storage_dir(const storage *st);

/* Destino dos avisos passado a storage_open (pode ser NULL). */
FILE *storage_log(const storage *st);

/* Cria users/<id>/ (0700) e faz fsync de users/. Já existir não é erro.
 * EINVAL se id inválido (nada é tocado). */
int storage_user_create(storage *st, const char *id);

/* Remove users/<id>/ se estiver vazia (desfaz um cadastro que falhou). Ausente não é erro.
 * ENOTEMPTY se houver arquivos; EINVAL se id inválido. */
int storage_user_remove_empty(storage *st, const char *id);

/* Mutex do usuário id (criado na primeira chamada e mantido até storage_close).
 * storage_user_lock: 0 ou −1/EINVAL (id inválido) ou ENOMEM. Bloqueia até obter.
 * storage_user_unlock: só pode ser chamada pela thread que segura o lock. */
int storage_user_lock(storage *st, const char *id);
void storage_user_unlock(storage *st, const char *id);

/*
 * Documentos JSON. user_id NULL = raiz da pasta de dados; senão users/<user_id>/ e o chamador
 * precisa segurar o lock do usuário.
 * name: [a-z0-9_-]+\.json (sem '/', sem começar com '.'); senão EINVAL sem tocar no disco.
 *
 * storage_doc_write: doc precisa ser objeto com "v":1 (senão EINVAL). Grava em temporário na
 * mesma pasta → write → fsync → close → rename → fsync da pasta. Erro antes do rename: o
 * temporário é removido e o documento antigo continua intacto. Erro no fsync da pasta: −1,
 * mas o novo conteúdo já está visível (durabilidade não confirmada).
 *
 * storage_doc_read: 0 e *out (posse do chamador → json_free); ENOENT se não existe; EINVAL
 * se não é JSON válido (limites padrão de json_parse), não é objeto ou "v" != 1.
 */
int storage_doc_write(storage *st, const char *user_id, const char *name, const json_value *doc);
int storage_doc_read(storage *st, const char *user_id, const char *name, json_value **out);

/*
 * Logs JSONL (sempre por usuário; exigem o lock do usuário). name: [a-z0-9_-]+\.log.
 *
 * storage_log_append: event é objeto com "v":1 (senão EINVAL). Arquivo criado com 0600 (e
 * fsync da pasta). A linha (JSON compacto + '\n') é gravada numa única escrita e a função só
 * retorna depois do fsync. Antes de anexar, o fim do arquivo é conferido:
 * - fragmento sem '\n', ou última linha completa que não é JSON válido (resto de queda): é
 *   cortado, com aviso em log;
 * - dano (ver storage_log_read) na última linha, ou linha inválida antes do fragmento:
 *   −1/EBADMSG e o arquivo fica intacto.
 * Se a escrita ou o fsync falhar, o arquivo é truncado ao tamanho anterior (melhor esforço), para
 * que um evento recusado não reapareça depois.
 *
 * storage_log_read: chama cb(ctx, evento, número_da_linha) para cada linha completa e válida,
 * na ordem; evento é emprestado só durante a chamada. cb devolvendo ≠ 0 interrompe e esse
 * valor é retornado. A última linha sem '\n' ou que não é JSON válido é ignorada com aviso em log.
 * Retorno: 0; −1/EBADMSG com a linha danificada em *bad_line (se não NULL); −1 com errno de E/S
 * ou ENOMEM. Arquivo inexistente ou vazio = 0 eventos, sem aviso.
 * É dano: linha que não é JSON válido antes do fim do arquivo e, em qualquer posição, inclusive
 * a última, linha completa em JSON válido sem "v":1, acima de STORAGE_LOG_LINE_MAX ou aninhada
 * além do limite de json_parse. Essas são dados que esta versão não entende, não restos de queda.
 */
typedef int (*storage_log_cb)(void *ctx, const json_value *event, size_t line);
int storage_log_append(storage *st, const char *user_id, const char *name,
                       const json_value *event);
int storage_log_read(storage *st, const char *user_id, const char *name, storage_log_cb cb,
                     void *ctx, size_t *bad_line);

/* Mensagem (em português) da última falha de storage nesta thread; "" se nenhuma.
 * Emprestada; válida até a próxima chamada de storage na mesma thread. */
const char *storage_last_error(void);

#ifdef NOTCHLOG_TEST_HOOKS
typedef enum {
    STORAGE_STAGE_NONE,
    STORAGE_STAGE_WRITE,
    STORAGE_STAGE_FSYNC,
    STORAGE_STAGE_CLOSE,
    STORAGE_STAGE_RENAME,
    STORAGE_STAGE_DIRSYNC
} storage_stage;

/* A próxima gravação atômica falha na etapa dada com errno = err (e o gatilho é consumido).
 * crash = true simula queda: o temporário fica no disco e nada é limpo. STORAGE_STAGE_NONE
 * desarma. Só para testes single-thread. */
void storage_test_fail_at(storage_stage stage, int err, bool crash);

/* O próximo storage_log_append falha em STORAGE_STAGE_WRITE (depois de gravar metade da linha) ou
 * STORAGE_STAGE_FSYNC (linha inteira gravada) com errno = err; o gatilho é consumido.
 * STORAGE_STAGE_NONE desarma. Só para testes single-thread. */
void storage_test_fail_append(storage_stage stage, int err);
#endif

#endif
