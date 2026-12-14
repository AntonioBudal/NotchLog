# NotchLog

Notchlog é um site de acompanhamento cru de hábitos, tarefas e projetos: mostra os dados sem
pontos, medalhas nem mensagens motivacionais. O backend é C11 puro (Linux/POSIX + pthreads +
Monocypher vendorizado) e o frontend é Vue 3 sem etapa de build.

Esta versão traz a base de infraestrutura: um servidor HTTP/1.1 local com pool fixo de
threads, que responde `GET /api/health`, serve a interface (`web/`) e o Vue
(`third_party/vue/`), um leitor/gerador JSON estrito, armazenamento em texto legível com
gravação atômica e contas com login por cookie de sessão.

## Requisitos

Linux ou WSL2 com `gcc` (ou `clang`) e `make`. Nenhuma outra dependência. No Windows, rode
todos os comandos com o prefixo `wsl` a partir da raiz do repositório.

## Compilar

```sh
wsl make
```

Gera o binário `notchlog`. O build usa `-std=c11 -Wall -Wextra -Werror`, então qualquer aviso
interrompe a compilação.

## Rodar

```sh
wsl ./notchlog
```

Por padrão escuta em `http://127.0.0.1:8080` com 4 threads. Abra esse endereço no navegador.
`Ctrl+C` (ou `SIGTERM`) encerra de forma limpa, com código 0.

| Opção | Padrão | Efeito |
|---|---|---|
| `--bind ENDEREÇO` | `127.0.0.1` | Endereço IPv4/IPv6 de escuta |
| `--port PORTA` | `8080` | Porta (0–65535; 0 = efêmera) |
| `--threads N` | `4` | Tamanho do pool de workers (4–8) |
| `--root DIR` | `.` | Base de `web/` e `third_party/vue/` |
| `--data-dir DIR` | `data` | Pasta de dados (criada com 0700 se não existir; relativa ao diretório atual, não a `--root`) |
| `--allow-signup` | desligado | Habilita o cadastro pela web (`POST /api/auth/register`) |
| `--secure-cookie` | desligado | Acrescenta `Secure` ao cookie de sessão |
| `--quiet` | desligado | Não registra uma linha por requisição |
| `--help` | — | Mostra a ajuda |

Códigos de saída: 0 (parada normal), 1 (falha ao iniciar, ex.: porta em uso, pasta de dados
em uso por outro processo ou `users.json` inválido), 2 (argumento inválido).

Use `--secure-cookie` sempre que o Notchlog for acessado por HTTPS (por exemplo, atrás de um
proxy reverso com TLS): sem ele o navegador também enviaria o cookie de sessão por HTTP puro.
Não ligue a opção acessando direto por `http://`, senão o navegador não guarda o cookie.

Rotas:

- `GET /api/health` → `{"status":"ok","v":1}`
- `POST /api/auth/register`, `POST /api/auth/login`, `POST /api/auth/logout`,
  `GET /api/auth/me` (ver "Contas" abaixo)
- `/vendor/<arquivo>` → `third_party/vue/<arquivo>`
- `/<caminho>` → `web/<caminho>` (`/` serve `web/index.html`)

Erros sempre têm corpo `{"error":"<código>","v":1}`. Limites: linha de requisição 8 KiB, 64
cabeçalhos de até 8 KiB, cabeça de 16 KiB, corpo de 1 MiB, 5 s sem dados ou 10 s no total por
requisição.

## Contas

O cadastro pela web vem desligado. Crie a primeira conta pelo terminal, com o servidor parado
(a pasta de dados fica travada enquanto o servidor roda):

```sh
wsl ./notchlog user-add ana                     # pede "Senha:" e "Confirme a senha:" sem eco
wsl bash -c "printf 'minha-senha\n' | ./notchlog user-add --data-dir data_dev ana"
```

No terminal a senha é pedida duas vezes, sem eco (`Ctrl+C` restaura o terminal e sai com
130). Pela entrada padrão é lida uma única linha. Regras: nome com 3 a 32 caracteres `a-z`,
`0-9`, `_` ou `-` (maiúsculas viram minúsculas); senha com 8 a 1024 bytes. Saída 0 em
sucesso, 1 em falha (nome em uso, senha inválida, servidor rodando na mesma pasta), 2 em uso
incorreto.

Rotas de autenticação (todas as rotas `POST`/`PUT`/`PATCH`/`DELETE` em `/api/` exigem
`Content-Type: application/json`, senão `415`):

| Rota | Corpo | Respostas |
|---|---|---|
| `POST /api/auth/register` | `{"username","password"}` | `201 {"id","username","v":1}`; `403 signup_disabled` sem `--allow-signup`; `400 invalid_body`/`invalid_username`/`invalid_password`; `409 username_taken` |
| `POST /api/auth/login` | `{"username","password"}` | `200 {"id","username","v":1}` + `Set-Cookie`; `401 invalid_credentials`; `429 too_many_attempts` + `Retry-After` após 5 falhas seguidas para o mesmo nome (1 s, dobrando até 5 min) |
| `POST /api/auth/logout` | ignorado | sempre `204` + cookie de remoção |
| `GET /api/auth/me` | — | `200 {"id","username","v":1}` ou `401 unauthenticated` |

O cookie é `notchlog_session=<64 hex>; Path=/; Max-Age=2592000; HttpOnly; SameSite=Strict`
(mais `; Secure` com `--secure-cookie`). A sessão vale 30 dias a partir do login, sem
renovação, e fica só na memória: reiniciar o servidor encerra todas as sessões. O usuário de
uma requisição vem sempre da sessão, nunca de campos do corpo, da query ou de cabeçalhos.
Contrato completo em
[specs/002-storage-auth/contracts/http-auth.md](specs/002-storage-auth/contracts/http-auth.md).

### Pasta de dados

```text
data/                  0700
├── .lock              0600  trava entre processos + PID do dono
├── users.json         0600  índice de contas (senhas só como hash Argon2i em formato PHC)
└── users/             0700
    └── <id>/          0700  pasta isolada de cada usuário
```

Tudo é texto UTF-8 legível com `"v":1`. Documentos JSON são gravados de forma atômica
(temporário → `fsync` → `rename` → `fsync` da pasta) e logs JSONL são só de acréscimo, com
`fsync` por evento; uma última linha cortada por queda é ignorada na leitura (com aviso) e
removida antes do próximo acréscimo. Se `users.json` estiver inválido, o servidor não inicia
e o arquivo não é alterado. Em testes manuais use `tmp/` ou `data_dev/`, nunca `data/`.

## Testar

```sh
wsl make test        # suíte normal
wsl make test-asan   # AddressSanitizer + UndefinedBehaviorSanitizer
wsl make test-tsan   # ThreadSanitizer
```

Os três alvos compilam todos os `tests/*.c` num único binário (`notchlog_tests`) e terminam
com `N checks, M failed`; o código de saída é 0 só quando `M` é 0. Os testes criam fixtures
temporárias em `tmp/` e as removem ao final.

Os alvos de teste compilam com `-DNOTCHLOG_TEST_HOOKS`, que liga a injeção de falhas de E/S
do `storage`, a verificação de locks (Argon2i nunca sob lock; documentos e logs por usuário
só com o lock do usuário) e rotas `/api/_test/*` usadas nos testes de isolamento. O binário
`notchlog` não recebe esse define. Em `/mnt/c` (sistema de arquivos do Windows sem a opção
`metadata`) as permissões POSIX não são guardadas; a suíte detecta isso, avisa e pula só as
verificações de modo.

O alvo `test-tsan` roda o binário com `setarch -R` (ASLR desligado só nessa execução), porque o
TSan do gcc 13 aborta com `unexpected memory mapping` em kernels com ASLR de alta entropia.

## Mapa do código

| Caminho | Conteúdo |
|---|---|
| `src/http.h`, `src/http.c` | Parser da cabeça HTTP/1.x com limites, decodificação e validação de caminho, MIME, formatação de resposta (sem I/O) |
| `src/json.h`, `src/json.c` | Leitor JSON estrito (profundidade 32, 1 MiB, erros com posição) e gerador compacto |
| `src/server.h`, `src/server.c` | Socket, fila + pool de pthreads, leitura com prazo, tabela de rotas `/api/`, middleware de sessão, estáticos confinados, log, parada limpa |
| `src/storage.h`, `src/storage.c` | `getrandom`, IDs, trava da pasta de dados, documentos atômicos, logs JSONL, mutex por usuário |
| `src/auth.h`, `src/auth.c` | Nomes e senhas, Argon2i/PHC, índice `users.json`, cadastro, login com limitação de tentativas, sessões, cookies |
| `src/cli.h`, `src/cli.c` | Subcomando `user-add` |
| `src/main.c` | Linha de comando e sinais |
| `tests/harness.h`, `tests/test_main.c` | Mini-harness (`CHECK*`) e runner com a lista de suites |
| `tests/net_util.*`, `tests/fixtures.*` | Cliente TCP de teste, árvore temporária de arquivos e pastas de dados em `tmp/` |
| `tests/auth_fixture.*` | storage + auth temporários com Argon2i barato e relógio falso |
| `tests/test_*.c` | Uma suite por área: HTTP, cookies, limites, JSON, ciclo de vida, saúde, estáticos, travessia, storage, logs, senhas, sessões, tentativas, API de contas, isolamento, `user-add`, concorrência |
| `web/` | Interface (por enquanto, uma página placeholder) |
| `third_party/` | Monocypher e Vue vendorizados (somente leitura) |

Cada `.h` documenta o propósito do módulo, o contrato de cada função, quem libera a memória e
os valores de retorno.

## Validação ponta a ponta

Os roteiros manuais (curl, navegador, opções inválidas, contas) estão em
[specs/001-http-json-core/quickstart.md](specs/001-http-json-core/quickstart.md) e
[specs/002-storage-auth/quickstart.md](specs/002-storage-auth/quickstart.md).
