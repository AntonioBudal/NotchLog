# NotchLog

Notchlog é um site de acompanhamento cru de hábitos, tarefas e projetos: mostra os dados sem
pontos, medalhas nem mensagens motivacionais. O backend é C11 puro (Linux/POSIX + pthreads +
Monocypher vendorizado) e o frontend é Vue 3 sem etapa de build.

Esta versão traz a base de infraestrutura: um servidor HTTP/1.1 local com pool fixo de
threads, que responde `GET /api/health`, serve a interface (`web/`) e o Vue
(`third_party/vue/`), e um leitor/gerador JSON estrito.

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
| `--quiet` | desligado | Não registra uma linha por requisição |
| `--help` | — | Mostra a ajuda |

Códigos de saída: 0 (parada normal), 1 (falha ao iniciar, ex.: porta em uso), 2 (argumento
inválido).

Rotas:

- `GET /api/health` → `{"status":"ok","v":1}`
- `/vendor/<arquivo>` → `third_party/vue/<arquivo>`
- `/<caminho>` → `web/<caminho>` (`/` serve `web/index.html`)

Erros sempre têm corpo `{"error":"<código>","v":1}`. Limites: linha de requisição 8 KiB, 64
cabeçalhos de até 8 KiB, cabeça de 16 KiB, corpo de 1 MiB, 5 s sem dados ou 10 s no total por
requisição.

## Testar

```sh
wsl make test        # suíte normal
wsl make test-asan   # AddressSanitizer + UndefinedBehaviorSanitizer
wsl make test-tsan   # ThreadSanitizer
```

Os três alvos compilam todos os `tests/*.c` num único binário (`notchlog_tests`) e terminam
com `N checks, M failed`; o código de saída é 0 só quando `M` é 0. Os testes criam fixtures
temporárias em `tmp/` e as removem ao final.

O alvo `test-tsan` roda o binário com `setarch -R` (ASLR desligado só nessa execução), porque o
TSan do gcc 13 aborta com `unexpected memory mapping` em kernels com ASLR de alta entropia.

## Mapa do código

| Caminho | Conteúdo |
|---|---|
| `src/http.h`, `src/http.c` | Parser da cabeça HTTP/1.x com limites, decodificação e validação de caminho, MIME, formatação de resposta (sem I/O) |
| `src/json.h`, `src/json.c` | Leitor JSON estrito (profundidade 32, 1 MiB, erros com posição) e gerador compacto |
| `src/server.h`, `src/server.c` | Socket, fila + pool de pthreads, leitura com prazo, rotas, estáticos confinados, log, parada limpa |
| `src/main.c` | Linha de comando e sinais |
| `tests/harness.h`, `tests/test_main.c` | Mini-harness (`CHECK*`) e runner com a lista de suites |
| `tests/net_util.*`, `tests/fixtures.*` | Cliente TCP de teste e árvore temporária de arquivos |
| `tests/test_*.c` | Uma suite por área: HTTP, limites, JSON, ciclo de vida, saúde, estáticos, travessia, concorrência |
| `web/` | Interface (por enquanto, uma página placeholder) |
| `third_party/` | Monocypher e Vue vendorizados (somente leitura) |

Cada `.h` documenta o propósito do módulo, o contrato de cada função, quem libera a memória e
os valores de retorno.

## Validação ponta a ponta

O roteiro manual (curl, navegador, opções inválidas) está em
[specs/001-http-json-core/quickstart.md](specs/001-http-json-core/quickstart.md).
