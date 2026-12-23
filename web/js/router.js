// router.js — rotas por hash (#/nome e #/<item>/<id>) e regras de acesso.
// Tabelas em specs/006-ui-shell-auth-quiz/data-model.md ("Rota" e "Itens de navegação").
import { ref, watch } from '/vendor/vue.esm-browser.prod.js';

const ITEM_DA_AREA = {
  tarefas: 'tarefas',
  projetos: 'projetos',
  habitos_criar: 'habitos',
  habitos_perder: 'habitos',
};

export const rota = ref('');
export const parametro = ref(null); // id em #/<item>/<id>; null nas demais rotas

// Item de navegação → rota da página de um dos seus elementos.
const PAGINAS_COM_ID = { habitos: 'habito', projetos: 'projeto' };
const COM_ID = /^(\w+)\/([0-9a-f]{16})$/;

let sessaoAtual = null;

export function itensNavegacao(config) {
  const areas = (config?.areas ?? []).filter((area) => area.visivel);
  // Set mantém a ordem de inserção: os dois tipos de hábito geram um item, na posição do primeiro.
  return [...new Set(['hoje', ...areas.map((area) => ITEM_DA_AREA[area.id]), 'personalizacao'])];
}

export function telaInicial(sessao) {
  return sessao.config?.quiz_concluido === false ? 'quiz' : 'hoje';
}

export function destino(nome, sessao) {
  const deEntrada = nome === 'entrar' || nome === 'cadastro';
  if (!sessao.ativa) return deEntrada ? nome : 'entrar';
  if (deEntrada) return telaInicial(sessao);
  if (nome === 'quiz') return sessao.config ? 'quiz' : 'hoje';
  // "habitos/<id>" vale onde "habitos" vale; outro texto depois da barra cai na lista.
  const [antes] = nome.split('/');
  const item = Object.hasOwn(PAGINAS_COM_ID, antes) ? antes : nome;
  // Sem configuração legível não se sabe o que está oculto: as áreas seguem acessíveis por link.
  const semConfig = sessao.config === null && Object.values(ITEM_DA_AREA).includes(item);
  if (!semConfig && !itensNavegacao(sessao.config).includes(item)) return 'hoje';
  return COM_ID.test(nome) ? nome : item;
}

function aplicar() {
  const pedida = location.hash.replace(/^#\/?/, '');
  const permitida = destino(pedida, sessaoAtual);
  // Correções substituem a entrada do histórico, para não prender o botão voltar.
  if (permitida !== pedida) location.replace(`#/${permitida}`);
  const [, item, id = null] = COM_ID.exec(permitida) ?? [];
  parametro.value = id;
  rota.value = id ? PAGINAS_COM_ID[item] : permitida;
}

export function irPara(nome, { substituir = false } = {}) {
  if (substituir) location.replace(`#/${nome}`);
  else location.hash = `#/${nome}`;
  aplicar();
}

export function iniciarRotas(sessao) {
  sessaoAtual = sessao;
  window.addEventListener('hashchange', aplicar);
  // Entrar leva à tela inicial; sair ou perder a sessão leva ao login.
  watch(() => sessao.ativa, aplicar);
  aplicar();
}
