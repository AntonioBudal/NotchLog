# NotchLog

Notchlog é um site de acompanhamento cru de hábitos, tarefas e projetos: mostra os dados sem
pontos, medalhas nem mensagens motivacionais. O backend é C11 puro (Linux/POSIX + pthreads +
Monocypher vendorizado) e o frontend é Vue 3 sem etapa de build.

Esta versão traz o servidor HTTP/1.1 local com a API completa (contas, conteúdo editável,
configuração, hábitos, projetos e tarefas, tudo gravado em texto legível) e a base da
interface: entrada e cadastro, navegação, quiz inicial, personalização, temas, Hoje, Hábitos e o
histórico de cada hábito em calendário, linha no tempo e lista crua. As telas Projetos e Tarefas
ainda mostram só um estado de espera.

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
| `--content-dir DIR` | `<--root>/content` | Conteúdo editável (ver "Conteúdo" abaixo) |
| `--allow-signup` | desligado | Habilita o cadastro pela web (`POST /api/auth/register`) |
| `--secure-cookie` | desligado | Acrescenta `Secure` ao cookie de sessão |
| `--quiet` | desligado | Não registra uma linha por requisição |
| `--help` | — | Mostra a ajuda |

Códigos de saída: 0 (parada normal), 1 (falha ao iniciar, ex.: conteúdo inválido, porta em uso,
pasta de dados em uso por outro processo ou `users.json` inválido), 2 (argumento inválido).

Use `--secure-cookie` sempre que o Notchlog for acessado por HTTPS (por exemplo, atrás de um
proxy reverso com TLS): sem ele o navegador também enviaria o cookie de sessão por HTTP puro.
Não ligue a opção acessando direto por `http://`, senão o navegador não guarda o cookie.

Rotas:

- `GET /api/health` → `{"status":"ok","v":1}`
- `POST /api/auth/register`, `POST /api/auth/login`, `POST /api/auth/logout`,
  `GET /api/auth/me` (ver "Contas" abaixo)
- `GET /api/content`, `/api/content/themes`, `/api/content/strings`, `/api/content/presets`
  (públicas) e `GET /api/quiz`, `POST /api/quiz/preview`, `POST /api/quiz/submit`,
  `GET`/`PUT /api/config` (com sessão) — ver "Conteúdo" e "Configuração" abaixo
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
        ├── config.json        configuração (003)
        ├── habitos.json       hábitos (004)
        ├── registros.log      registros de hábitos, JSONL (004)
        ├── projetos.json      projetos (005)
        └── tarefas.log        eventos de tarefas, JSONL (005)
```

Tudo é texto UTF-8 legível com `"v":1`. Documentos JSON são gravados de forma atômica
(temporário → `fsync` → `rename` → `fsync` da pasta) e logs JSONL são só de acréscimo, com
`fsync` por evento; uma última linha cortada por queda é ignorada na leitura (com aviso) e
removida antes do próximo acréscimo. Se `users.json` estiver inválido, o servidor não inicia
e o arquivo não é alterado. Em testes manuais use `tmp/` ou `data_dev/`, nunca `data/`.

## Conteúdo (`content/`)

Textos, temas, presets e o quiz inicial ficam em JSON, fora do código. O servidor lê a pasta
uma vez ao iniciar; para mudar algo, edite o arquivo e reinicie. Formatos completos em
[specs/003-content-quiz-config/contracts/files.md](specs/003-content-quiz-config/contracts/files.md).

| Arquivo | Controla |
|---|---|
| `strings.json` | Todos os textos da interface (`"textos": {"chave": "texto"}`); os outros arquivos citam só as chaves |
| `themes.json` | Paletas (`temas`), fontes (`fontes`), rótulos das densidades `compacta`/`espacada` e o tema padrão (`padrao`) |
| `presets.json` | Presets; na v1 só `personalizado` |
| `quiz.json` | Perguntas do quiz inicial (`unica` ou `multipla`, com `min`/`max`) e suas opções |
| `quiz_rules.json` | Regras `{"se": [condições em E], "definir": {campo: valor}}`, avaliadas na ordem do arquivo; a última que escreve um campo vence |

Cada tema preenche exatamente estes 13 tokens CSS, e os estilos da interface só consomem
esses tokens: `--bg`, `--surface`, `--text`, `--muted`, `--border`, `--accent`,
`--cal-0` a `--cal-4`, `--font-body`, `--font-mono`. Cada fonte define só `--font-body` e
`--font-mono`. Valores aceitam 1 a 128 caracteres de `A-Z a-z 0-9`, espaço e `# , . % ( ) - _
+ / " '`, com aspas balanceadas e sem `/*`, `url(`, `expression(` ou `image(` (cores como
`#1f2328` ou `rgb(10, 20, 30)` e pilhas de fontes do sistema).

Os campos que as regras podem definir são `ordem_areas`, `area_visivel.<área>`,
`visualizacao.<área>`, `tema.paleta`, `tema.fonte` e `tema.densidade`. As áreas
(`tarefas`, `projetos`, `habitos_criar`, `habitos_perder`) e o catálogo de visualizações
(`lista` em tarefas e projetos; `lista`, `calendario`, `linha_tempo` nos hábitos) são
estrutura do produto e ficam no código.

Qualquer erro impede o boot, antes de tocar na pasta de dados, com saída 1 e uma mensagem
que aponta o arquivo e o item. Chaves desconhecidas também são erro (pegam digitação):

```text
notchlog: content/themes.json: tema "escuro": token não permitido "--sombra"
notchlog: content/quiz_rules.json: regra 3: opção desconhecida "talvez" na pergunta "inicio"
notchlog: content/quiz.json: ausente
```

## Configuração do usuário

Cada usuário pode ter `data/users/<id>/config.json` (gravado atomicamente, chaves nesta
ordem):

```json
{"v":1,
 "areas":[{"id":"habitos_criar","visivel":true,"visualizacao":"calendario"}, "...as 4 áreas, na ordem escolhida"],
 "visualizacoes_habitos":{"0f3a9c2e7b1d4e55":"linha_tempo"},
 "tema":{"paleta":"escuro","fonte":"sistema","densidade":"compacta"},
 "quiz_concluido":true,
 "quiz_respostas":{"areas":["tarefas","habitos_criar"],"paleta":"escuro"}}
```

Sem arquivo vale o padrão: as 4 áreas visíveis, a primeira visualização de cada área e o
tema padrão de `themes.json`. Rotas (todas com `"v":1`; erros com detalhe trazem `"campo"`
ou `"pergunta"`):

| Rota | Efeito |
|---|---|
| `GET /api/content` (e `/themes`, `/strings`, `/presets`) | Temas com tokens, fontes, densidades, padrão, catálogo de visualizações, textos e presets; sem sessão, `Cache-Control: no-cache`; nunca expõe perguntas nem regras |
| `GET /api/quiz` | Perguntas e opções com textos resolvidos |
| `POST /api/quiz/preview` | `{"respostas":{…}}` → `{"config","sobrescritas":[{"campo","de","para"}]}`, sem gravar |
| `POST /api/quiz/submit` | Aplica as regras sobre a configuração atual (só os campos tocados mudam), marca `quiz_concluido` e grava; `400 invalid_answers`, `422 invalid_quiz_result` |
| `GET /api/config` | Configuração gravada ou o padrão (nada é criado) |
| `PUT /api/config` | Substitui áreas, visualizações e tema; preserva os campos do quiz; `400 invalid_body`/`invalid_areas`/`invalid_view`/`invalid_palette`/`invalid_font`/`invalid_density` |

Um `config.json` ilegível gera `500 config_unreadable` e nunca é sobrescrito. Uma paleta,
fonte ou visualização removida do conteúdo cai no padrão na leitura, com aviso no log.
Contrato completo em
[specs/003-content-quiz-config/contracts/http-content-quiz-config.md](specs/003-content-quiz-config/contracts/http-content-quiz-config.md).

## Hábitos e registros

Cada hábito tem nome, direção (`criar` ou `perder`), tipo de medida, parâmetros do tipo,
frequência (só em `criar`), meta opcional, `projeto_id` opcional (de um projeto existente do
usuário, ver "Projetos e tarefas") e `arquivado`. Cada
registro guarda a data a que se refere (até amanhã, UTC), o momento em que foi feito, o valor
e uma nota opcional. O usuário vem sempre da sessão.

| Tipo | Parâmetros | Valor | Dia | Semana/mês |
|---|---|---|---|---|
| `feito` | — | `true` | `true` | `criar`: dias distintos; `perder`: registros |
| `quantidade` | `unidade` | número > 0, até 6 casas | soma | soma |
| `duracao` | — | minutos, 1–1440 | soma | soma |
| `escala` | `min`, `max` (padrão 1–5) | inteiro no intervalo | média | média |
| `estruturado` | `campos` (`numero`/`texto`) | sessão com itens | lista de sessões | sessões, ou `field` + `op` (`sum`/`max`) + `item` |

Depois do primeiro registro (mesmo excluído), direção, tipo e os parâmetros que mudam o
sentido dos dados ficam travados (`409 habit_locked` com `campo`); no `estruturado` ainda se
pode acrescentar, ocultar e reordenar campos. Nenhuma resposta traz sequência, recorde ou
juízo de valor.

| Rota | Efeito |
|---|---|
| `GET`/`POST /api/habits` | Lista (com arquivados, em ordem de criação) / cria |
| `GET`/`PUT /api/habits/:id` | Lê / substitui a definição inteira (`arquivado` obrigatório) |
| `POST /api/habits/:id/archive` | Arquiva (idempotente; corpo ignorado) |
| `GET`/`POST /api/habits/:id/entries` | Registros (`?from=&to=`) / novo registro |
| `PUT`/`DELETE /api/entries/:id` | Edita data, valor e nota / exclui (`204`, exige `Content-Type: application/json`) |
| `GET /api/habits/:id/calendar?from=&to=[&ref=]` | Valor de cada dia com registro (até 366 dias); em `perder`, dias desde a última ocorrência |
| `GET /api/habits/:id/series?bucket=week\|month&from=&to=[&field=&op=&item=]` | Um ponto por semana ISO ou mês (até 3660 dias) |
| `GET /api/today?date=AAAA-MM-DD` | O dia em `esperados`, `livres` e `perder`, com contagem do período e acumulado da meta, e em `tarefas` |

Erros 400 de validação trazem `campo`. Contrato completo em
[specs/004-habits-measures/contracts/http-habits.md](specs/004-habits-measures/contracts/http-habits.md).

Arquivos por usuário (formatos em
[specs/004-habits-measures/contracts/files.md](specs/004-habits-measures/contracts/files.md)):

- `habitos.json`: documento atômico com os hábitos em ordem de criação; até 1024 hábitos e
  1 MiB.
- `registros.log`: JSONL só de acréscimo, um evento `add`, `edit` ou `del` por linha, com
  `fsync` antes de responder. O estado em memória é a releitura desse log.

Um arquivo danificado gera `500 habits_unreadable` ou `entries_unreadable`, com aviso no log
do servidor (arquivo, linha e motivo), e nunca é reescrito. A única exceção é uma última linha
cortada por queda, ignorada na leitura e descartada antes do próximo acréscimo.

### Acrescentar um tipo de medida

1. Crie `src/measure_<nome>.c` com um `const measure_type measure_<nome>` que implemente as
   seis entradas de `src/measures.h`: `validate_params`, `validate_value`,
   `params_locked_change`, `aggregate_day` e `aggregate_bucket` (use `measure_no_query` se o
   tipo não aceita `field`/`op`/`item`), mais o nome.
2. Declare-o com `extern` em `src/measures.h` e acrescente-o à tabela de `src/measures.c`.
3. Cubra validação e agregação em `tests/test_measures.c`.

`habits.c` não tem `if` por tipo: o novo tipo passa a valer em todas as rotas. O Makefile
pega o arquivo novo sozinho.

## Projetos e tarefas

Um projeto tem nome, escopo (texto livre), início, prazo e status (`ativo`, `concluido` ou
`abandonado`). Uma tarefa tem título, data prevista opcional, status (`aberta`, `concluida` ou
`descartada`) e pertence a um projeto ou é avulsa. Nada é excluído: projetos são abandonados e
tarefas, descartadas. As respostas trazem contagens e dias com sinal, sem percentual, previsão
nem juízo.

| Rota | Efeito |
|---|---|
| `GET`/`POST /api/projects` | Lista (todos os status, em ordem de criação) / cria (`ativo`) |
| `GET`/`PUT /api/projects/:id` | Projeto com contagem de tarefas e hábitos vinculados / substitui a definição inteira (`status` obrigatório) |
| `GET /api/projects/:id/history?date=AAAA-MM-DD` | Situação do escopo no dia: dias desde o início e até o prazo, tarefas concluídas e total, e a série com um ponto por dia em que algo mudou |
| `GET`/`POST /api/tasks` | Lista (`?project_id=` ou `?unassigned=1`, e `?status=`) / cria (`aberta`) |
| `PUT /api/tasks/:id` | Edita, move, conclui, descarta ou reabre; exige todos os campos, inclusive `data_evento` |

- `data_evento` é o dia em que a mudança aconteceu: pode ser passado (anotação retroativa) e vai
  até amanhã (UTC). Mudanças de status ou de projeto não podem ser anteriores à última da mesma
  tarefa (`400 invalid_date`). Um `PUT` que não muda nada responde 200 e não grava.
- Tarefas descartadas não entram no total. A série é recalculada a partir das datas dos eventos.
- Em `GET /api/today`, `tarefas` traz as abertas com data prevista até o dia, com `projeto_nome` e
  `dias_atraso`; as de projetos concluídos ou abandonados ficam de fora.

Contrato completo em
[specs/005-projects-tasks/contracts/http-projects.md](specs/005-projects-tasks/contracts/http-projects.md).

Arquivos por usuário (formatos em
[specs/005-projects-tasks/contracts/files.md](specs/005-projects-tasks/contracts/files.md)):

- `projetos.json`: documento atômico com os projetos em ordem de criação; até 1024 projetos e
  1 MiB.
- `tarefas.log`: JSONL só de acréscimo, um evento por linha (`criar`, `editar`, `concluir`,
  `reabrir`, `descartar` ou `mover`) com a tarefa inteira depois da mudança e `fsync` antes de
  responder; até 10.000 tarefas.

Um arquivo danificado ou de versão futura gera `500 projects_unreadable` ou `tasks_unreadable`,
com aviso no log do servidor, e nunca é reescrito; vale a mesma exceção da última linha cortada.

## Interface (`web/`)

Página única em Vue 3, com ES Modules nativos e sem build: editar o arquivo e recarregar basta.
Tudo vem do próprio servidor, sem pedidos a outros endereços.

| Rota | Tela |
|---|---|
| `#/entrar`, `#/cadastro` | Entrada e criação de conta |
| `#/hoje` | Hábitos esperados, livres e a perder e tarefas previstas; registro, correção e outra data |
| `#/habitos` | Criar, editar, arquivar e desarquivar hábitos |
| `#/habitos/<id>` | Página de um hábito: registro com data, edição e histórico em calendário, linha no tempo ou lista crua |
| `#/projetos`, `#/tarefas` | Áreas (por enquanto, estado de espera) |
| `#/quiz` | Quiz inicial e sua repetição, com prévia do que será substituído |
| `#/personalizacao` | Áreas (ordem, visibilidade, visualização) e tema |

As rotas ficam no hash porque o servidor responde 404 a caminhos desconhecidos. Sem sessão, tudo
leva à entrada; área oculta ou inexistente leva a Hoje; o quiz pendente abre ao entrar e ao
recarregar, sem bloquear a navegação.

| Arquivo | Papel |
|---|---|
| `js/main.js` | Abertura: conteúdo e sessão, depois a montagem |
| `js/api.js` | Único cliente de `/api/*`; conteúdo, sessão, textos (`t`) e mensagens de erro |
| `js/theme.js` | Preenche os tokens e a densidade em `:root` |
| `js/router.js` | Rotas, regras de acesso e itens de navegação |
| `js/App.js` | Navegação, tabela rota → tela, saída e tema |
| `js/dates.js`, `js/numbers.js` | Data local (nunca UTC) e números em pt-BR, sem separador de milhar |
| `js/habits.js` | Áreas visíveis e textos de frequência, meta, valor com unidade e última ocorrência |
| `js/measures/` | Um módulo por tipo de medida e a tabela central, `index.js` |
| `js/visualizations/` | Um módulo por visualização do histórico, a leitura comum (`consulta.js`) e a tabela central, `index.js` |
| `js/components/` | `HabitRow.js` (linha de Hoje) e `HabitForm.js` (criar e editar) |
| `js/views/` | Uma tela por arquivo |
| `css/base.css` | Estilos comuns a todas as telas |
| `css/habitos.css` | Linhas, entradas e formulário de Hoje e Hábitos |
| `css/graficos.css` | Histórico: alternador, grades, linha no tempo e lista crua; únicas cores do SVG |

- **Cores e fontes** vêm só dos 13 tokens de `content/themes.json`.
- **Espaçamentos** vêm só de `--esp-1` a `--esp-4`; a densidade escolhe um dos dois conjuntos,
  definidos num único bloco de `base.css`.
- **Textos**: acrescente a chave a `content/strings.json`, reinicie o servidor e use
  `t('ui.minha_chave')`. Chave ausente aparece como a própria chave.
- **Tipo de medida novo** (depois do tipo em `src/`): crie `js/measures/<nome>.js`, acrescente a
  importação e uma linha à tabela de `js/measures/index.js` e os textos `medida.…`. Nenhuma tela
  muda: elas só conhecem os tipos pela tabela. Os membros usados pelos gráficos (`magnitude`,
  `faixa`, `textoDia` etc.) estão no contrato da 008.
- **Visualização nova**: crie o componente em `js/visualizations/`, que recebe `habito`, `hoje` e
  `versao`, acrescente a importação e uma linha à tabela de `js/visualizations/index.js`, com os
  tipos de medida que atende, e os textos. A página do hábito não muda. Para que possa ser salva
  como preferida, o `id` também precisa constar do catálogo de `src/config.c`.

Contrato dos módulos em
[specs/006-ui-shell-auth-quiz/contracts/ui.md](specs/006-ui-shell-auth-quiz/contracts/ui.md),
[specs/007-ui-today-habits/contracts/ui.md](specs/007-ui-today-habits/contracts/ui.md) e
[specs/008-ui-charts-svg/contracts/ui.md](specs/008-ui-charts-svg/contracts/ui.md).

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

A suíte `web_files` percorre os arquivos reais de `web/` contra o servidor: entrega e tipo de cada
um, referências existentes e locais, estilos só com tokens, sem sombra, gradiente nem animação, e
textos presentes em `strings.json`. A suíte `web_measures` exige, para cada tipo de medida do
servidor, o módulo, a linha na tabela e o nome em `strings.json`. A suíte `web_visualizations`
exige que a tabela tenha toda visualização aceita pelo servidor, cite só tipos de medida existentes
e atenda todos eles, e que nenhum módulo da pasta use cor literal nem `style=`. O comportamento no
navegador é conferido pelos checklists de
[specs/006-ui-shell-auth-quiz/quickstart.md](specs/006-ui-shell-auth-quiz/quickstart.md),
[specs/007-ui-today-habits/quickstart.md](specs/007-ui-today-habits/quickstart.md) e
[specs/008-ui-charts-svg/quickstart.md](specs/008-ui-charts-svg/quickstart.md).

Para iterar, `NOTCHLOG_SUITES=a,b` roda só as suites com esses nomes (ex.:
`NOTCHLOG_SUITES=habits_crud,habits_api_crud wsl make test-asan`); os gates usam sempre a
suíte inteira.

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
| `src/content.h`, `src/content.c` | Leitura e validação de `content/` no boot (tokens, referências, regras compiladas) e respostas públicas pré-serializadas; imutável depois do boot |
| `src/config.h`, `src/config.c` | Configuração do usuário: catálogo de visualizações, padrão, JSON ↔ struct (estrito no PUT, tolerante na leitura), gravação atômica |
| `src/quiz.h`, `src/quiz.c` | Motor do quiz (puro): respostas normalizadas, regras em ordem, campos tocados, sobrescritas |
| `src/calendar_math.h`, `src/calendar_math.c` | Datas civis sem fuso (dias desde 1970), semana ISO, mês, momento UTC |
| `src/measures.h`, `src/measures.c`, `src/measure_*.c` | Interface dos tipos de medida, utilitários numéricos e de texto, e um arquivo por tipo |
| `src/habits.h`, `src/habits.c` | Hábitos e registros: validação, estado em memória por usuário, `habitos.json`, `registros.log`, travamento, calendário, série e Hoje |
| `src/projects.h`, `src/projects.c` | Projetos e tarefas: validação, estado em memória por usuário, `projetos.json`, `tarefas.log`, releitura, tarefas de Hoje e histórico |
| `src/scope.h`, `src/scope.c` | Série de escopo de um projeto (cálculo puro sobre as transições das tarefas) |
| `src/domain_util.h`, `src/domain_util.c` | Auxiliares comuns a hábitos e projetos: JSON, IDs, texto de várias linhas, relógio |
| `src/cli.h`, `src/cli.c` | Subcomando `user-add` |
| `src/main.c` | Linha de comando e sinais |
| `tests/harness.h`, `tests/test_main.c` | Mini-harness (`CHECK*`) e runner com a lista de suites |
| `tests/net_util.*`, `tests/fixtures.*` | Cliente TCP de teste, árvore temporária de arquivos e pastas de dados em `tmp/` |
| `tests/auth_fixture.*` | storage + auth (+ conteúdo) temporários com Argon2i barato e relógio falso |
| `tests/content_fixture.*` | `content/` mínimo e válido em `tmp/`, com troca de arquivos para variantes inválidas |
| `tests/habits_fixture.*` | storage + auth + habits em `tmp/` com relógio falso, atalhos em JSON, comparação memória × disco e servidor com duas contas |
| `tests/projects_fixture.*` | Atalhos de projetos e tarefas sobre `habits_fixture`, eventos de `tarefas.log` e comparação memória × disco |
| `tests/test_*.c` | Uma suite por área: HTTP, cookies, limites, JSON, ciclo de vida, saúde, estáticos, arquivos de `web/`, travessia, storage, logs, senhas, sessões, tentativas, API de contas, isolamento, `user-add`, conteúdo, quiz, configuração, datas, tipos de medida, hábitos (domínio, API, releitura, visões, concorrência), projetos e tarefas (domínio, API, releitura e danos, série de escopo, isolamento, concorrência), concorrência |
| `content/` | Conteúdo editável: textos, temas, presets, quiz e regras |
| `web/` | Interface em Vue 3 sem build (ver "Interface") |
| `third_party/` | Monocypher e Vue vendorizados (somente leitura) |

Cada `.h` documenta o propósito do módulo, o contrato de cada função, quem libera a memória e
os valores de retorno.

## Validação ponta a ponta

Os roteiros manuais (curl, navegador, opções inválidas, contas) estão em
[specs/001-http-json-core/quickstart.md](specs/001-http-json-core/quickstart.md),
[specs/002-storage-auth/quickstart.md](specs/002-storage-auth/quickstart.md) ,
[specs/003-content-quiz-config/quickstart.md](specs/003-content-quiz-config/quickstart.md),
[specs/004-habits-measures/quickstart.md](specs/004-habits-measures/quickstart.md),
[specs/005-projects-tasks/quickstart.md](specs/005-projects-tasks/quickstart.md) e
[specs/006-ui-shell-auth-quiz/quickstart.md](specs/006-ui-shell-auth-quiz/quickstart.md).
