# Notchlog

Notchlog é um site de acompanhamento cru de hábitos, tarefas e projetos. Você registra o que
aconteceu e ele mostra os registros: datas, contagens, somas e gráficos.

São quatro áreas, e cada pessoa escolhe quais usar, em que ordem e com que aparência:

- **Hábitos a criar**: o que você quer fazer com alguma frequência, medido como fizer sentido
  (feito, quantidade, duração, escala ou sessão com itens).
- **Hábitos a perder**: o que você quer deixar de fazer, com o total registrado e os dias desde a
  última ocorrência.
- **Tarefas**: coisas a fazer uma vez, com ou sem data prevista.
- **Projetos**: conjuntos de tarefas com escopo, início e prazo, e os hábitos ligados a eles.

Não há gamificação. O Notchlog não dá pontos nem medalhas, não mostra sequências nem recordes, não
manda mensagens motivacionais, não calcula nota, percentual nem previsão e não usa cor para julgar.
Um dia sem registro é só um dia sem registro. Tirar conclusões cabe a quem lê os dados.

Tudo roda na sua máquina e fica gravado em arquivos de texto legíveis. O servidor é C11 puro
(Linux/POSIX, pthreads e Monocypher incluído no repositório) e a interface é Vue 3 sem etapa de
build, também incluído. Não há serviços externos.

## Começar

### Requisitos

Linux, ou Windows com WSL2, com `gcc` (ou `clang`) e `make`. Nenhuma outra dependência.

> **No Windows**, rode os comandos deste arquivo a partir da raiz do repositório com o prefixo
> `wsl`: `wsl make`, `wsl ./notchlog`. Os que têm `|` ou variáveis vão inteiros entre aspas:
> `wsl bash -c "…"`.

### Compilar

```sh
make
```

Gera o binário `notchlog`. O build usa `-std=c11 -Wall -Wextra -Werror`, então qualquer aviso
interrompe a compilação. `make clean` apaga o que foi gerado.

### Criar a primeira conta

O cadastro pela web vem desligado. Crie a conta pelo terminal, com o servidor parado (a pasta de
dados fica travada enquanto ele roda):

```sh
./notchlog user-add ana
```

A senha é pedida duas vezes, sem aparecer na tela. O nome tem 3 a 32 caracteres entre `a-z`,
`0-9`, `_` e `-` (maiúsculas viram minúsculas); a senha, 8 a 1024 bytes.

### Rodar

```sh
./notchlog
```

Abra `http://127.0.0.1:8080` no navegador e entre com a conta criada. No primeiro acesso, um quiz
curto monta a configuração inicial; ele pode ser deixado para depois e repetido em Personalização.
`Ctrl+C` (ou `SIGTERM`) encerra o servidor de forma limpa.

## Áreas e telas

| Endereço | Tela |
|---|---|
| `#/entrar`, `#/cadastro` | Entrada e criação de conta (esta só funciona com `--allow-signup`) |
| `#/hoje` | Hábitos esperados, livres e a perder e tarefas previstas até o dia; registro, correção e outra data |
| `#/habitos` | Criar, editar, arquivar e desarquivar hábitos |
| `#/habitos/<id>` | Um hábito: registro com data, edição e histórico em calendário, linha no tempo ou lista crua |
| `#/projetos` | Projetos por status e criação de projeto |
| `#/projetos/<id>` | Um projeto: escopo, datas, status, gráfico de tarefas concluídas e total no tempo, tarefas e hábitos ligados |
| `#/tarefas` | Tarefas avulsas: criar, editar, concluir, reabrir, descartar e mover para um projeto |
| `#/quiz` | Quiz inicial e sua repetição, com prévia do que será substituído |
| `#/personalizacao` | Áreas (ordem, visibilidade, visualização), paleta, fonte e densidade |

As rotas ficam depois do `#` porque o servidor responde 404 a caminhos desconhecidos. Sem sessão,
tudo leva à entrada; área oculta ou inexistente leva a Hoje; o quiz pendente abre ao entrar e ao
recarregar, sem bloquear a navegação. As datas da interface são sempre as do fuso do navegador.

Nada é excluído, salvo um registro de hábito: hábitos são arquivados, projetos são abandonados e
tarefas, descartadas.

## Opções do servidor

| Opção | Padrão | Efeito |
|---|---|---|
| `--bind ENDEREÇO` | `127.0.0.1` | Endereço IPv4/IPv6 de escuta |
| `--port PORTA` | `8080` | Porta (0–65535; 0 = efêmera) |
| `--threads N` | `4` | Tamanho do pool de workers (4–8) |
| `--root DIR` | `.` | Base de `web/` e `third_party/vue/` |
| `--data-dir DIR` | `data` | Pasta de dados (criada com 0700 se não existir; relativa ao diretório atual, não a `--root`) |
| `--content-dir DIR` | `<--root>/content` | Conteúdo editável (ver [Conteúdo](#conteúdo)) |
| `--allow-signup` | desligado | Habilita o cadastro pela web |
| `--secure-cookie` | desligado | Acrescenta `Secure` ao cookie de sessão |
| `--quiet` | desligado | Não registra uma linha por requisição |
| `--help` | — | Mostra a ajuda |

Códigos de saída: 0 (parada normal), 1 (falha ao iniciar, ex.: conteúdo inválido, porta em uso,
pasta de dados em uso por outro processo ou `users.json` inválido), 2 (argumento inválido).

Use `--secure-cookie` sempre que o Notchlog for acessado por HTTPS (por exemplo, atrás de um proxy
reverso com TLS): sem ele o navegador também enviaria o cookie de sessão por HTTP puro. Não ligue a
opção acessando direto por `http://`, senão o navegador não guarda o cookie.

### `user-add`

```sh
./notchlog user-add [--data-dir DIR] <nome>
printf 'minha-senha\n' | ./notchlog user-add --data-dir data_dev ana
```

No terminal, a senha é pedida sem eco (`Ctrl+C` restaura o terminal e sai com 130). Pela entrada
padrão, é lida uma única linha, sem confirmação. Sai com 0 em sucesso, 1 em falha (nome em uso ou
inválido, senha inválida, servidor rodando na mesma pasta) e 2 em uso incorreto.

## Conteúdo

Textos, temas, presets e o quiz inicial ficam em JSON na pasta `content/`, fora do código. O
servidor lê a pasta uma vez ao iniciar; para mudar algo, edite o arquivo e reinicie. Todo arquivo é
UTF-8, tem até 256 KiB e um objeto na raiz com `"v": 1`.

| Arquivo | Controla |
|---|---|
| `strings.json` | Todos os textos da interface; os outros arquivos citam só as chaves |
| `themes.json` | Paletas, fontes, rótulos das densidades e o tema padrão |
| `presets.json` | Presets; na v1 só `personalizado` |
| `quiz.json` | Perguntas do quiz inicial e suas opções |
| `quiz_rules.json` | O que cada resposta do quiz define na configuração |

Formatos, com um item de cada lista:

```text
strings.json      {"v":1, "textos": {"app.nome": "Notchlog"}}

themes.json       {"v":1,
                   "temas":  [{"id": "claro", "texto": "tema.claro", "tokens": {"--bg": "#f7f7f5", …}}],
                   "fontes": [{"id": "sistema", "texto": "fonte.sistema",
                               "tokens": {"--font-body": "…", "--font-mono": "…"}}],
                   "densidades": {"compacta": "densidade.compacta", "espacada": "densidade.espacada"},
                   "padrao": {"paleta": "claro", "fonte": "sistema", "densidade": "compacta"}}

presets.json      {"v":1, "presets": [{"id": "personalizado", "texto": "preset.personalizado"}]}

quiz.json         {"v":1, "perguntas": [
                    {"id": "areas", "tipo": "multipla", "obrigatoria": true, "min": 1, "max": 4,
                     "texto": "quiz.areas.pergunta",
                     "opcoes": [{"id": "tarefas", "texto": "area.tarefas"}, …]}]}

quiz_rules.json   {"v":1, "regras": [
                    {"se": [{"pergunta": "areas", "opcao": "tarefas"}],
                     "definir": {"area_visivel.tarefas": true}}]}
```

- **Textos**: a chave usa `a-z`, `0-9`, `_` e `.`. Em `themes.json`, `presets.json` e `quiz.json`,
  `texto` é sempre uma chave de `strings.json`.
- **Temas**: cada um preenche exatamente estes 13 tokens CSS, os únicos que os estilos consomem:
  `--bg`, `--surface`, `--text`, `--muted`, `--border`, `--accent`, `--cal-0` a `--cal-4`,
  `--font-body` e `--font-mono`. Cada fonte define só os dois últimos. Valores aceitam 1 a 128
  caracteres de `A-Z a-z 0-9`, espaço e `# , . % ( ) - _ + / " '`, com aspas balanceadas e sem
  `/*`, `url(`, `expression(` ou `image(` (cores como `#1f2328` ou `rgb(10, 20, 30)` e pilhas de
  fontes do sistema).
- **Perguntas**: `unica` ou `multipla`; `min` e `max` são obrigatórios em `multipla` e proibidos em
  `unica`.
- **Regras**: avaliadas na ordem do arquivo. Uma regra vale quando todas as condições de `se` valem
  (lista vazia vale sempre), e a última que escreve um campo vence. Os campos são `ordem_areas`,
  `area_visivel.<área>`, `visualizacao.<área>`, `tema.paleta`, `tema.fonte` e `tema.densidade`.

As áreas (`tarefas`, `projetos`, `habitos_criar`, `habitos_perder`) e o catálogo de visualizações
(`lista` em tarefas e projetos; `lista`, `calendario` e `linha_tempo` nos hábitos) são estrutura do
produto e ficam no código.

Qualquer erro impede o início, antes de tocar na pasta de dados, com saída 1 e uma mensagem que
aponta o arquivo e o item. Chaves desconhecidas também são erro, o que pega erros de digitação:

```text
notchlog: content/themes.json: tema "escuro": token não permitido "--sombra"
notchlog: content/quiz_rules.json: regra 3: opção desconhecida "talvez" na pergunta "inicio"
notchlog: content/quiz.json: ausente
```

## Pasta de dados

```text
data/                  0700
├── .lock              0600  trava entre processos + PID do dono
├── users.json         0600  índice de contas (senhas só como hash Argon2i em formato PHC)
└── users/             0700
    └── <id>/          0700  pasta isolada de cada usuário
        ├── config.json        áreas, tema e respostas do quiz
        ├── habitos.json       hábitos
        ├── registros.log      registros de hábitos, JSONL
        ├── projetos.json      projetos
        └── tarefas.log        eventos de tarefas, JSONL
```

Para fazer uma cópia de segurança, pare o servidor e copie a pasta inteira. Em testes manuais, use
outra pasta (`--data-dir data_dev`), nunca a dos seus dados.

Tudo é texto UTF-8 legível com `"v":1`. Um arquivo ausente equivale a vazio. IDs têm 16 dígitos
hexadecimais minúsculos; datas são `AAAA-MM-DD`; momentos são UTC, como `2026-12-20T19:26:03.123Z`.

- **Documentos `.json`** são gravados de forma atômica: arquivo temporário, `fsync`, `rename` e
  `fsync` da pasta. A ordem da lista é a ordem de criação. Limite de 1 MiB por documento.
- **Logs `.log`** só crescem: um evento por linha, na ordem das operações, com `fsync` antes de
  responder. O estado em memória é a releitura do log.
- **Queda no meio de uma gravação**: uma última linha cortada é ignorada na leitura, com aviso, e
  removida antes do próximo acréscimo.
- **Arquivo danificado ou de versão futura** nunca é reescrito. O servidor avisa no log (arquivo,
  linha e motivo) e responde 500 só ao que depende daquele arquivo. Com `users.json` inválido, ele
  não inicia.

Exemplos, com quebras de linha acrescentadas nos documentos (`config.json`, `habitos.json`,
`projetos.json`):

```json
{"v":1,
 "areas":[{"id":"habitos_criar","visivel":true,"visualizacao":"calendario"}, "…as 4 áreas, na ordem escolhida"],
 "visualizacoes_habitos":{"0f3a9c1b2d4e5f60":"linha_tempo"},
 "tema":{"paleta":"escuro","fonte":"sistema","densidade":"compacta"},
 "quiz_concluido":true,
 "quiz_respostas":{"areas":["tarefas","habitos_criar"],"paleta":"escuro"}}

{"v":1,"habitos":[
  {"id":"0f3a9c1b2d4e5f60","nome":"Ler","direcao":"criar","tipo_medida":"duracao","parametros":{},
   "frequencia":{"tipo":"dias_fixos","dias":[1,2,3,4,5]},"meta":{"valor":30,"periodo":"dia"},
   "projeto_id":"a1b2c3d4e5f60718","preset":"personalizado","arquivado":false}]}

{"v":1,"projetos":[
  {"id":"a1b2c3d4e5f60718","nome":"Curso de C","escopo":"Terminar os 12 capítulos",
   "inicio":"2026-12-01","prazo":"2026-12-31","status":"ativo","concluido_em":null}]}
```

Em `registros.log` os eventos são `add`, `edit` (com o registro completo resultante) e `del`. Em
`tarefas.log` são `criar`, `editar`, `concluir`, `reabrir`, `descartar` e `mover`, sempre com a
tarefa inteira depois da mudança:

```json
{"v":1,"evento":"add","registro":{"id":"9a0b1c2d3e4f5061","habito_id":"0f3a9c1b2d4e5f60","data":"2026-12-20","momento_do_registro":"2026-12-20T19:26:03.123Z","valor":25,"nota":"capítulo 3"}}
{"v":1,"evento":"del","id":"9a0b1c2d3e4f5061"}

{"v":1,"evento":"criar","momento_do_registro":"2026-12-20T19:26:03.123Z","tarefa":{"id":"8b1c2d3e4f506172","titulo":"Ler o capítulo 3","projeto_id":"a1b2c3d4e5f60718","status":"aberta","criada_em":"2026-12-20T19:26:03.123Z","data_evento":"2026-12-20","concluida_em":null,"descartada_em":null,"data_prevista":"2026-12-22"}}
```

Limites por usuário: 1024 hábitos, 1024 projetos e 10.000 tarefas, contando arquivados, encerrados
e descartadas.

## API

A interface usa só esta API, que também serve a scripts. Respostas são JSON com `"v":1`; erros têm
corpo `{"error":"<código>","v":1}` e, quando há detalhe, `campo` ou `pergunta`. A verificação segue
esta ordem: rota inexistente (`404`), método não permitido (`405`, com `Allow`), `POST`, `PUT`,
`PATCH` ou `DELETE` sem `Content-Type: application/json` (`415`), sem sessão (`401`) e, por fim, os
erros da própria rota. O usuário vem sempre da sessão, nunca do corpo, da query ou de cabeçalhos;
dados de outra conta respondem 404, como se não existissem.

Limites: linha de requisição de 8 KiB, 64 cabeçalhos de até 8 KiB, cabeça de 16 KiB, corpo de
1 MiB, 5 s sem dados ou 10 s no total por requisição.

Fora de `/api/`, `/vendor/<arquivo>` serve `third_party/vue/` e `/<caminho>` serve `web/`.
`GET /api/health` responde `{"status":"ok","v":1}`.

### Contas

| Rota | Corpo | Respostas |
|---|---|---|
| `POST /api/auth/register` | `{"username","password"}` | `201 {"id","username","v":1}`; `403 signup_disabled` sem `--allow-signup`; `400 invalid_body`/`invalid_username`/`invalid_password`; `409 username_taken` |
| `POST /api/auth/login` | `{"username","password"}` | `200 {"id","username","v":1}` + `Set-Cookie`; `401 invalid_credentials`; `429 too_many_attempts` + `Retry-After` após 5 falhas seguidas para o mesmo nome (1 s, dobrando até 5 min) |
| `POST /api/auth/logout` | ignorado | sempre `204` + cookie de remoção |
| `GET /api/auth/me` | — | `200 {"id","username","v":1}` ou `401 unauthenticated` |

O cookie é `notchlog_session=<64 hex>; Path=/; Max-Age=2592000; HttpOnly; SameSite=Strict` (mais
`; Secure` com `--secure-cookie`). A sessão vale 30 dias a partir do login, sem renovação, e fica só
na memória: reiniciar o servidor encerra todas as sessões.

### Conteúdo e configuração

| Rota | Efeito |
|---|---|
| `GET /api/content` (e `/themes`, `/strings`, `/presets`) | Temas com tokens, fontes, densidades, padrão, catálogo de visualizações, textos e presets; sem sessão, `Cache-Control: no-cache`; nunca expõe perguntas nem regras |
| `GET /api/quiz` | Perguntas e opções com textos resolvidos |
| `POST /api/quiz/preview` | `{"respostas":{…}}` → `{"config","sobrescritas":[{"campo","de","para"}]}`, sem gravar |
| `POST /api/quiz/submit` | Aplica as regras sobre a configuração atual (só os campos tocados mudam), marca `quiz_concluido` e grava; `400 invalid_answers`, `422 invalid_quiz_result` |
| `GET /api/config` | Configuração gravada ou o padrão (nada é criado) |
| `PUT /api/config` | Substitui `areas`, `visualizacoes_habitos` e `tema`, os três obrigatórios; preserva os campos do quiz; `400 invalid_body`/`invalid_areas`/`invalid_view`/`invalid_palette`/`invalid_font`/`invalid_density` |

Sem arquivo vale o padrão: as 4 áreas visíveis, a primeira visualização de cada área e o tema padrão
de `themes.json`. Um `config.json` ilegível gera `500 config_unreadable`. Uma paleta, fonte ou
visualização removida do conteúdo cai no padrão na leitura, com aviso no log.

### Hábitos e registros

| Rota | Efeito |
|---|---|
| `GET`/`POST /api/habits` | Lista (com arquivados, em ordem de criação) / cria |
| `GET`/`PUT /api/habits/:id` | Lê / substitui a definição inteira (`arquivado` obrigatório; `meta` ou `projeto_id` ausentes são removidos) |
| `POST /api/habits/:id/archive` | Arquiva (idempotente; corpo ignorado) |
| `GET`/`POST /api/habits/:id/entries` | Registros, do mais recente ao mais antigo (`?from=&to=`) / novo registro `{"data","valor","nota"}` |
| `PUT`/`DELETE /api/entries/:id` | Substitui data, valor e nota / exclui (`204`) |
| `GET /api/habits/:id/calendar?from=&to=[&ref=]` | Valor de cada dia com registro (até 366 dias); em `perder`, dias desde a última ocorrência até `ref` |
| `GET /api/habits/:id/series?bucket=week\|month&from=&to=[&field=&op=&item=]` | Um ponto por semana ISO ou mês (até 3660 dias) |
| `GET /api/today?date=AAAA-MM-DD` | O dia em `esperados`, `livres` e `perder`, com contagem do período e acumulado da meta, e em `tarefas` |

Um hábito tem `nome` (até 100 caracteres), `direcao` (`criar` ou `perder`), `tipo_medida`,
`parametros`, `frequencia`, `meta` opcional, `projeto_id` opcional e `arquivado`. A frequência é
obrigatória em `criar` e proibida em `perder`: `{"tipo":"diaria"}`, `{"tipo":"livre"}`,
`{"tipo":"dias_fixos","dias":[1,3,5]}` (1 = segunda), `{"tipo":"x_por_semana","vezes":3}` ou
`{"tipo":"x_por_mes","vezes":10}`. A meta é `{"valor","periodo"}`, com `dia`, `semana` ou `mes`.

| Tipo | Parâmetros | Valor de um registro | Dia | Semana/mês |
|---|---|---|---|---|
| `feito` | — | `true` | `true` | `criar`: dias distintos; `perder`: registros |
| `quantidade` | `unidade` | número > 0, até 6 casas | soma | soma |
| `duracao` | — | minutos, 1–1440 | soma | soma |
| `escala` | `min`, `max` (padrão 1–5) | inteiro no intervalo | média | média |
| `estruturado` | `campos` (`numero`/`texto`) | `{"itens":[{"nome","valores":{…}}]}` | lista de sessões | sessões, ou `field` + `op` (`sum`/`max`) + `item` |

A data de um registro vai até amanhã (UTC) e a nota tem até 2000 caracteres. Depois do primeiro
registro, mesmo excluído, direção, tipo e os parâmetros que mudam o sentido dos dados ficam travados
(`409 habit_locked`, com `campo`); no `estruturado` ainda se pode acrescentar, ocultar e reordenar
campos.

Outros erros: `400 invalid_name`, `invalid_direction`, `invalid_measure`, `invalid_params`,
`invalid_frequency`, `invalid_goal`, `invalid_project`, `invalid_preset`, `invalid_value`,
`invalid_note`, `invalid_date`, `invalid_range`, `invalid_query`, `invalid_field`;
`404 habit_not_found`, `entry_not_found`; `409 habit_archived`, `habit_change_not_allowed`,
`entry_deleted`, `limit_reached`; `500 habits_unreadable`, `entries_unreadable`.

### Projetos e tarefas

| Rota | Efeito |
|---|---|
| `GET`/`POST /api/projects` | Lista (todos os status, em ordem de criação) / cria (`ativo`) |
| `GET`/`PUT /api/projects/:id` | Projeto com contagem de tarefas e hábitos vinculados / substitui a definição inteira (`status` obrigatório) |
| `GET /api/projects/:id/history?date=AAAA-MM-DD` | Situação do escopo no dia: dias desde o início e até o prazo, tarefas concluídas e total, e a série com um ponto por dia em que algo mudou |
| `GET`/`POST /api/tasks` | Lista (`?project_id=` ou `?unassigned=1`, e `?status=`) / cria (`aberta`) |
| `PUT /api/tasks/:id` | Edita, move, conclui, descarta ou reabre; exige os cinco campos |

Um projeto tem `nome` (até 100 caracteres), `escopo` (até 4000, com quebras de linha), `inicio`,
`prazo` e `status` (`ativo`, `concluido` ou `abandonado`). Uma tarefa tem `titulo` (até 200),
`projeto_id` e `data_prevista` (ou `null`), `status` (`aberta`, `concluida` ou `descartada`) e
`data_evento`:

```json
{"titulo":"Ler o capítulo 3","projeto_id":null,"data_prevista":null,"status":"concluida","data_evento":"2026-12-22"}
```

- `data_evento` é o dia em que a mudança aconteceu: pode ser passado (anotação retroativa) e vai até
  amanhã (UTC). Mudanças de status ou de projeto não podem ser anteriores à última da mesma tarefa
  (`400 invalid_date`). Um `PUT` que não muda nada responde 200 e não grava.
- Tarefas descartadas não entram no total. A série é recalculada a partir das datas dos eventos.
- Em `GET /api/today`, `tarefas` traz as abertas com data prevista até o dia, com `projeto_nome` e
  `dias_atraso`; as de projetos concluídos ou abandonados ficam de fora.

Outros erros: `400 invalid_name`, `invalid_scope`, `invalid_title`, `invalid_deadline`,
`invalid_status`, `invalid_project`, `invalid_range`, `invalid_query`; `404 project_not_found`,
`task_not_found`; `409 limit_reached`; `500 projects_unreadable`, `tasks_unreadable`.

## Mapa das pastas

| Caminho | Conteúdo |
|---|---|
| `src/` | Servidor em C11; cada `.h` documenta o módulo, o contrato das funções, quem libera a memória e os retornos |
| `web/` | Interface: `web/index.html`, `web/css/` e `web/js/` |
| `content/` | Conteúdo editável: textos, temas, presets, quiz e regras |
| `tests/` | Mini-harness em C e uma suíte por área |
| `third_party/` | Monocypher e Vue, sem modificações (somente leitura) |
| `Makefile` | Alvos `all`, `test`, `test-asan`, `test-tsan` e `clean` |

`build/`, `tmp/`, `data/`, `data_dev/` e os binários são gerados e ficam fora do repositório.

### Servidor

| Caminho | Conteúdo |
|---|---|
| `src/main.c`, `src/cli.c` | Linha de comando, sinais e o subcomando `user-add` |
| `src/server.c` | Socket, fila e pool de threads, leitura com prazo, tabela de rotas `/api/`, sessão, arquivos estáticos confinados, log e parada limpa |
| `src/http.c` | Parser da cabeça HTTP/1.x com limites, decodificação e validação de caminho, MIME, formatação de resposta (sem I/O) |
| `src/json.c` | Leitor JSON estrito (profundidade 32, 1 MiB, erros com posição) e gerador compacto |
| `src/storage.c` | IDs, trava da pasta de dados, documentos atômicos, logs JSONL, mutex por usuário |
| `src/auth.c` | Nomes e senhas, Argon2i/PHC, `users.json`, cadastro, login com limitação de tentativas, sessões e cookies |
| `src/content.c` | Leitura e validação de `content/` ao iniciar e respostas públicas já serializadas; imutável depois disso |
| `src/config.c` | Configuração do usuário: catálogo de visualizações, padrão, leitura tolerante, gravação estrita |
| `src/quiz.c` | Motor do quiz: respostas normalizadas, regras em ordem, campos tocados, sobrescritas |
| `src/calendar_math.c` | Datas civis sem fuso, semana ISO, mês, momento UTC |
| `src/measures.c`, `src/measure_*.c` | Tabela dos tipos de medida, utilitários comuns e um arquivo por tipo |
| `src/habits.c` | Hábitos e registros: validação, estado em memória, arquivos, travamento, calendário, série e Hoje |
| `src/projects.c`, `src/scope.c` | Projetos e tarefas: validação, estado em memória, arquivos, tarefas de Hoje; série de escopo (cálculo puro) |
| `src/domain_util.c` | Auxiliares comuns a hábitos e projetos |

### Interface

Página única em Vue 3, com ES Modules nativos e sem build: editar o arquivo e recarregar basta. Tudo
vem do próprio servidor, sem pedidos a outros endereços.

| Caminho | Papel |
|---|---|
| `web/js/main.js` | Abertura: conteúdo e sessão, depois a montagem |
| `web/js/App.js`, `web/js/router.js` | Navegação e tela de cada rota; regras de acesso |
| `web/js/api.js` | Único cliente de `/api/*`; conteúdo, sessão, textos (`t`) e mensagens de erro |
| `web/js/theme.js` | Preenche os tokens e a densidade em `:root` |
| `web/js/dates.js`, `web/js/numbers.js` | Data local (nunca UTC) e números em pt-BR, sem separador de milhar |
| `web/js/habits.js`, `web/js/projects.js` | Textos e regras comuns a várias telas de hábitos e de projetos |
| `web/js/measures/` | Um módulo por tipo de medida e a tabela central, `web/js/measures/index.js` |
| `web/js/visualizations/` | Um módulo por visualização do histórico, a leitura e o eixo comuns e a tabela central, `web/js/visualizations/index.js` |
| `web/js/components/` | Linha de Hoje, formulários de hábito e projeto, lista de tarefas, gráfico de escopo e contenção de falhas |
| `web/js/views/` | Uma tela por arquivo |
| `web/css/base.css` | Estilos comuns a todas as telas e os dois conjuntos de espaçamento |
| `web/css/habitos.css`, `web/css/graficos.css` | Linhas, entradas e formulários; gráficos e as únicas cores do SVG |

- **Cores e fontes** vêm só dos 13 tokens de `content/themes.json`.
- **Espaçamentos** vêm só de `--esp-1` a `--esp-4`; a densidade escolhe um dos dois conjuntos.
- **Textos**: acrescente a chave a `content/strings.json`, reinicie o servidor e use
  `t('ui.minha_chave')`. Chave ausente aparece como a própria chave.
- **Visualização nova do histórico**: crie o componente em `web/js/visualizations/`, que recebe
  `habito`, `hoje` e `versao`, acrescente a importação e uma linha à tabela, com os tipos de medida
  que atende, e os textos. Para poder ser salva como preferida, o `id` também precisa constar do
  catálogo de `src/config.c`.

## Como adicionar um tipo de medida

As telas e as rotas não têm `if` por tipo: tudo passa por uma tabela no servidor e outra na
interface. O exemplo cria um tipo `<nome>` cujo valor é um número. Use só letras minúsculas de `a` a
`z` no nome, porque ele também vira nome de arquivo e de variável.

### 1. Servidor

1. Copie o tipo mais parecido para `src/measure_<nome>.c`. `src/measure_duracao.c` é o mais simples:
   um inteiro, sem parâmetros. `src/measure_quantidade.c` e `src/measure_escala.c` têm parâmetros.
2. No arquivo novo, exporte `const measure_type measure_<nome>` com o nome e cinco funções,
   descritas em `src/measures.h`:

   | Função | Faz |
   |---|---|
   | `validate_params` | Valida os parâmetros do hábito e devolve uma cópia normalizada |
   | `validate_value` | O mesmo para o valor de um registro |
   | `params_locked_change` | Diz se uma mudança de parâmetros é aceitável em um hábito que já tem registros |
   | `aggregate_day` | Valor de um dia, com um ou mais registros |
   | `aggregate_bucket` | Valor de uma semana ou mês, talvez sem registros; comece por `measure_no_query` se o tipo não aceita `field`, `op` nem `item` |

   Os utilitários do mesmo cabeçalho cobrem o comum: `measure_integer`, `measure_decimal`,
   `measure_text`, `measure_sum_entries`, `measure_fail` e `measure_give`.
3. Declare `extern const measure_type measure_<nome>;` no fim de `src/measures.h` e acrescente
   `&measure_<nome>` à tabela `types` de `src/measures.c`. O `Makefile` compila o arquivo novo
   sozinho.

### 2. Interface

1. Copie o módulo mais parecido, como `web/js/measures/duracao.js`, para
   `web/js/measures/<nome>.js` e ajuste:

   | Membro | O que é |
   |---|---|
   | `nome` | O mesmo nome do servidor |
   | `registroUnico` | Em hábitos a criar, se um registro no dia troca a entrada pela correção |
   | `corrigivel` | `false` quando só cabe desfazer o registro |
   | `Entrada` | Componente de registro e correção; para um número digitado, use `entradaNumerica`, de `web/js/measures/numerica.js` |
   | `Parametros` | Componente dos parâmetros no formulário do hábito, ou `null` |
   | `parametrosIniciais`, `travarParametros`, `lerParametros` | Rascunho dos parâmetros, volta ao valor gravado do que está travado e leitura final (`{parametros}` ou `{erro}`) |
   | `formatar(valor, parametros)` | Texto de um registro |
   | `formatarDia(valor, parametros)` | Texto do valor do dia; vazio para `null` |
   | `unidadeMeta(habito)` | Texto que acompanha a meta |
   | `casas`, `inteiro` | Casas decimais dos valores agregados; se as marcas do eixo são inteiras |
   | `magnitude(dia, habito)` | Número ≥ 0 que define o tom do dia no calendário; `dia` é `{valor, registros}` |
   | `faixa(parametros)` | `{min, max}` fixos do tipo, ou `null` para calcular a partir dos dados |
   | `textoDia(dia, habito)` | Texto do dia ao inspecionar o calendário |
   | `camposSerie(parametros)` | Campos numéricos que a linha no tempo pode mostrar, ou `null` |
   | `metaNaSerie(habito, periodo, campo)` | Se a linha da meta aparece na linha no tempo |

2. Em `web/js/measures/index.js`, acrescente `import <nome> from './<nome>.js';` e uma linha
   `  <nome>,` à lista `medidas`, cuja ordem é a do formulário.
3. Em `web/js/visualizations/index.js`, acrescente `'<nome>'` ao `supportedTypes` de cada
   visualização que serve ao tipo. Pelo menos uma é obrigatória; `lista` e `calendario` servem a
   qualquer um, e `linha_tempo`, aos que têm valor numérico por semana e mês.

### 3. Textos

Em `content/strings.json`, acrescente `"medida.<nome>"`, o nome que aparece no formulário, e as
outras chaves que o módulo usar em `t('…')`, como unidade e mensagem de erro. Reinicie o servidor
para ele ler os textos.

### 4. Testes

1. Em `tests/test_measures.c`, na suíte `measures_validate`, acrescente o nome a `nomes`, na posição
   da tabela, e atualize a quantidade de tipos (são três lugares: `measure_count`, o limite do laço e
   `measure_at`).
2. No mesmo arquivo, acrescente casos do tipo novo com os auxiliares que os outros tipos usam:
   `params`, `value` e `locked` em `measures_validate` e `agg` na suíte de agregação.
3. Rode `make test-asan`. As suítes `web_measures` e `web_visualizations` falham se faltar o módulo,
   a linha em uma das tabelas ou o texto.

## Como adicionar um preset

Preset é a origem declarada de um hábito, gravada no campo `preset`. A v1 só tem `personalizado` e
**não oferece a escolha na interface**: um preset novo passa a existir em `GET /api/content/presets`
e a ser aceito em `POST /api/habits` e `PUT /api/habits/:id`, mas nenhuma tela o mostra.

Mudar só os JSON não basta: o servidor recusa qualquer id além de `personalizado` e não inicia.

1. **Entrada**: em `content/presets.json`, acrescente `{"id": "<id>", "texto": "preset.<id>"}`. O id
   usa `a-z`, `0-9` e `_`, até 32 caracteres.
2. **Texto**: em `content/strings.json`, acrescente `"preset.<id>"`.
3. **Leitura do conteúdo**: em `load_presets`, de `src/content.c`, inclua o id na comparação com
   `"personalizado"` e troque a exigência de exatamente um preset (`n_presets != 1`) pela quantidade
   nova.
4. **Hábitos**: em `src/habits.c`, três pontos conhecem só `personalizado`:
   - `habit_def` não guarda o preset: acrescente o campo (zero deve significar `personalizado`, o
     valor de quem não envia preset);
   - `parse_def` recusa os outros ids com `invalid_preset`: aceite o novo e preencha o campo;
   - `habit_json` grava sempre `"personalizado"`: grave o do campo.
5. **Testes**: `tests/content_fixture.c` tem o conteúdo mínimo usado pelas suítes; acrescente o
   preset a `CF_PRESETS` e o texto a `CF_STRINGS`. Em `tests/test_content.c`, ajuste os casos de
   "Presets da v1", e em `tests/test_config_api.c`, o corpo esperado de `presets`. Em
   `tests/test_habits.c`, acrescente a criação de um hábito com o preset novo; o caso que espera
   `HABITS_ERR_INVALID_PRESET` deve continuar com um id inexistente.
6. Rode `make test-asan` e reinicie o servidor.

## Testar

```sh
make test        # suíte normal
make test-asan   # AddressSanitizer + UndefinedBehaviorSanitizer
make test-tsan   # ThreadSanitizer
```

Os três alvos compilam todos os `tests/*.c` num único binário (`notchlog_tests`) e terminam com
`N checks, M failed`; o código de saída é 0 só quando `M` é 0. Os testes criam arquivos temporários
em `tmp/` e os removem ao final.

Para iterar, `NOTCHLOG_SUITES` roda só as suítes citadas; antes de entregar uma mudança, rode todas:

```sh
NOTCHLOG_SUITES=habits_crud,habits_api_crud make test-asan
```

Uma suíte nova é escrita com `SUITE(nome)` em um `tests/test_*.c` e registrada em
`tests/test_main.c`. Os arquivos `tests/*_fixture.c` são bases comuns: pastas de dados em `tmp/`,
conteúdo mínimo, relógio falso e contas com Argon2i barato.

- Os alvos de teste compilam com `-DNOTCHLOG_TEST_HOOKS`, que liga a injeção de falhas de E/S, a
  verificação de locks (Argon2i nunca sob lock; arquivos de um usuário só com o lock dele) e rotas
  `/api/_test/*` usadas nos testes de isolamento. O binário `notchlog` não recebe esse define.
- `make test-tsan` roda o binário com `setarch -R` (ASLR desligado só nessa execução), porque o TSan
  do gcc 13 aborta com `unexpected memory mapping` em kernels com ASLR de alta entropia.
- Em `/mnt/c` (disco do Windows sem a opção `metadata`) as permissões POSIX não são guardadas; a
  suíte detecta isso, avisa e pula só as verificações de modo.
- `web_files` percorre os arquivos reais de `web/` contra o servidor: entrega e tipo de cada um,
  referências existentes e locais, estilos só com tokens, sem sombra, gradiente nem animação,
  nenhuma cor literal nem `style=` em `.js` e textos presentes em `strings.json`.
- `web_measures` exige, para cada tipo de medida do servidor, o módulo, a linha na tabela e o nome em
  `strings.json`. `web_visualizations` exige que a tabela tenha toda visualização aceita pelo
  servidor, cite só tipos existentes e atenda todos eles.
- `readme` confere que os caminhos citados neste arquivo existem.

Não há teste automatizado do comportamento no navegador: depois de mudar `web/`, confira as telas
alteradas com o console aberto, em 360px e em desktop, por teclado e com mais de um tema.
