// router.js — rotas por hash (#/nome) e regras de acesso.
// Tabelas em specs/006-ui-shell-auth-quiz/data-model.md ("Rota" e "Itens de navegação").
import { ref, watch } from '/vendor/vue.esm-browser.prod.js';

const ITEM_DA_AREA = {
  tarefas: 'tarefas',
  projetos: 'projetos',
  habitos_criar: 'habitos',
  habitos_perder: 'habitos',
};

export const rota = ref('');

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
  return itensNavegacao(sessao.config).includes(nome) ? nome : 'hoje';
}

function aplicar() {
  const pedida = location.hash.replace(/^#\/?/, '');
  const permitida = destino(pedida, sessaoAtual);
  // Correções substituem a entrada do histórico, para não prender o botão voltar.
  if (permitida !== pedida) location.replace(`#/${permitida}`);
  rota.value = permitida;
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
