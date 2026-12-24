// api.js — único ponto de contato com /api/*: cliente HTTP, conteúdo, sessão e textos.
// Contrato: specs/006-ui-shell-auth-quiz/contracts/ui.md.
import { reactive, ref } from '/vendor/vue.esm-browser.prod.js';

// Um pedido sem resposta neste prazo conta como falha de rede (o servidor desiste em 10 s).
const PRAZO_MS = 20000;

const MENSAGENS = {
  invalid_credentials: 'erro.credenciais',
  too_many_attempts: 'erro.tentativas',
  signup_disabled: 'erro.cadastro_desabilitado',
  invalid_username: 'erro.usuario_invalido',
  invalid_password: 'erro.senha_invalida',
  username_taken: 'erro.usuario_em_uso',
  invalid_answers: 'erro.respostas',
  config_unreadable: 'erro.config_ilegivel',
  rede: 'erro.rede',
  unauthenticated: 'erro.sessao',
  habit_locked: 'erro.habito_travado',
  habit_archived: 'erro.habito_arquivado',
  habit_not_found: 'erro.habito_inexistente',
  entry_deleted: 'erro.registro_inexistente',
  entry_not_found: 'erro.registro_inexistente',
  task_not_found: 'erro.tarefa_inexistente',
  limit_reached: 'erro.limite',
  habits_unreadable: 'erro.dados_ilegiveis',
  entries_unreadable: 'erro.dados_ilegiveis',
  projects_unreadable: 'erro.dados_ilegiveis',
  tasks_unreadable: 'erro.dados_ilegiveis',
  invalid_name: 'erro.nome_habito',
  invalid_params: 'erro.parametros',
  invalid_frequency: 'erro.frequencia',
  invalid_goal: 'erro.meta',
  invalid_value: 'erro.valor',
  invalid_date: 'erro.data',
  invalid_note: 'erro.nota',
  invalid_range: 'erro.intervalo_datas',
  invalid_scope: 'erro.escopo',
  invalid_title: 'erro.titulo',
  invalid_deadline: 'erro.prazo',
  invalid_project: 'erro.projeto',
  invalid_status: 'erro.status',
  project_not_found: 'erro.projeto_inexistente',
};

export class ApiErro extends Error {
  constructor({ status = 0, codigo, campo = null, pergunta = null, espera = null }) {
    super(codigo);
    this.status = status;
    this.codigo = codigo;
    this.campo = campo;
    this.pergunta = pergunta;
    this.espera = espera;
  }
}

// Resposta de GET /api/content; preenchida uma vez por carregarConteudo.
export const conteudo = {};

// Invariante: ativa = false implica config = null e configIlegivel = false.
export const sessao = reactive({ ativa: false, config: null, configIlegivel: false, aviso: null });

// Cresce a cada gravação aceita em hábitos, registros, projetos ou tarefas: quem mostra contagens
// fora da tela que gravou observa este número e relê.
export const gravacoes = ref(0);
const GRAVAVEIS = /^\/api\/(?:habits|entries|projects|tasks)\b/;

// Trocado a cada fim de sessão: aborta o que estava pendente, para que nada de uma sessão
// apareça na seguinte e vários 401 simultâneos encerrem a sessão uma vez só.
let pendentes = new AbortController();

export async function api(metodo, caminho, corpo, { publica = false } = {}) {
  const daSessao = pendentes.signal;
  const pedido = new AbortController();
  const abortar = () => pedido.abort();
  const prazo = setTimeout(abortar, PRAZO_MS);
  if (!publica) daSessao.addEventListener('abort', abortar);

  let resposta;
  let dados = null;
  try {
    const opcoes = { method: metodo, credentials: 'same-origin', signal: pedido.signal };
    if (metodo !== 'GET') {
      opcoes.headers = { 'Content-Type': 'application/json' };
      opcoes.body = JSON.stringify(corpo ?? {});
    }
    resposta = await fetch(caminho, opcoes);
    if (resposta.status !== 204) dados = await resposta.json();
  } catch {
    throw new ApiErro({ codigo: !publica && daSessao.aborted ? 'cancelada' : 'rede' });
  } finally {
    clearTimeout(prazo);
    daSessao.removeEventListener('abort', abortar);
  }

  if (!publica && daSessao.aborted) throw new ApiErro({ codigo: 'cancelada' });
  if (resposta.ok) {
    if (metodo !== 'GET' && GRAVAVEIS.test(caminho)) gravacoes.value += 1;
    return dados;
  }
  if (resposta.status === 401 && !publica) encerrarSessao('erro.sessao');
  throw new ApiErro({
    status: resposta.status,
    codigo: dados?.error ?? 'desconhecido',
    campo: dados?.campo,
    pergunta: dados?.pergunta,
    espera: Number(resposta.headers.get('Retry-After')) || null,
  });
}

export async function carregarConteudo() {
  Object.assign(conteudo, await api('GET', '/api/content', undefined, { publica: true }));
}

export async function abrirSessao() {
  let config = null;
  try {
    config = await api('GET', '/api/config', undefined, { publica: true });
  } catch (erro) {
    if (erro.status === 401) {
      if (sessao.ativa) encerrarSessao();
      return false;
    }
    if (erro.codigo !== 'config_unreadable') throw erro;
  }
  Object.assign(sessao, { ativa: true, config, configIlegivel: config === null, aviso: null });
  return true;
}

export function encerrarSessao(aviso = null) {
  pendentes.abort();
  pendentes = new AbortController();
  Object.assign(sessao, { ativa: false, config: null, configIlegivel: false, aviso });
}

export function atualizarConfig(config) {
  sessao.config = config;
}

export function t(chave, valores = {}) {
  const texto = conteudo.textos?.[chave] ?? chave;
  return texto.replace(/\{(\w+)\}/g, (inteiro, nome) => valores[nome] ?? inteiro);
}

export function mensagemDe(erro) {
  if (erro.codigo === 'cancelada') return null;
  return t(MENSAGENS[erro.codigo] ?? 'erro.generico', { segundos: erro.espera ?? 1 });
}

// Recusas que indicam mudança feita em outra aba ou aparelho: quem chama informa e relê.
export function desatualizado(erro) {
  return (erro.status === 404 || erro.status === 409) && erro.codigo !== 'limit_reached';
}

// Depois de gravar, quem chamou recusa novos envios por este tempo: o segundo clique de um clique
// duplo cairia no botão que acabou de aparecer, ou de subir, para o mesmo lugar.
export function pausa() {
  return new Promise((pronto) => { setTimeout(pronto, 400); });
}
