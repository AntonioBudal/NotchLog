// projects.js — o que Projetos, página do projeto, tarefas, hábitos e Hoje têm em comum.
import { reactive } from '/vendor/vue.esm-browser.prod.js';
import { api, t } from './api.js';
import { areasVisiveis } from './habits.js';

export const STATUS_PROJETO = ['ativo', 'concluido', 'abandonado'];

// Projetos como opções de um campo: ativos primeiro e, depois, os demais com o status. Nomes
// repetidos ganham as datas. Quem usa decide o que fazer quando a área Projetos está oculta.
export function opcoesDeProjeto(projetos) {
  const vezes = new Map();
  for (const { nome } of projetos) vezes.set(nome, (vezes.get(nome) ?? 0) + 1);
  const ativo = ({ status }) => status === 'ativo';
  return [...projetos.filter(ativo), ...projetos.filter((projeto) => !ativo(projeto))]
    .map((projeto) => {
      const { id, inicio, nome, prazo, status } = projeto;
      const detalhes = [
        vezes.get(nome) > 1 && t('historico.faixa', { menor: inicio, maior: prazo }),
        !ativo(projeto) && t(`projeto.status_${status}`).toLowerCase(),
      ].filter(Boolean).join(', ');
      return { id, texto: detalhes ? `${nome} (${detalhes})` : nome };
    });
}

// `dias` é dias_desde_inicio: negativo antes do início.
export function textoInicio(dias) {
  if (dias === 0) return t('projeto.comeca_hoje');
  if (dias > 0) return dias === 1 ? t('projeto.desde_um') : t('projeto.desde', { dias });
  return dias === -1 ? t('projeto.comeca_um') : t('projeto.comeca', { dias: -dias });
}

// `dias` é dias_ate_prazo: negativo depois do prazo.
export function textoPrazo(dias) {
  if (dias === 0) return t('projeto.prazo_hoje');
  if (dias > 0) return dias === 1 ? t('projeto.faltam_um') : t('projeto.faltam', { dias });
  return dias === -1 ? t('projeto.apos_um') : t('projeto.apos', { dias: -dias });
}

export function atraso(dias) {
  return dias === 1 ? t('hoje.atraso_um') : t('hoje.atraso', { dias });
}

// Forma curta, como nos slots de projetos; vai sempre com a frase inteira de atraso().
export const atrasoCurto = (dias) => `${dias}d`;

// Nomes dos projetos a que os hábitos de uma tela estão ligados. São só um complemento: com a área
// Projetos oculta ou a lista ilegível, o hábito aparece sem o vínculo.
export function nomesDeProjeto() {
  const nomes = reactive(new Map());
  return {
    nomeDoProjeto: ({ projeto_id: id }) => nomes.get(id) ?? null,
    async lerNomes(habitos) {
      if (!areasVisiveis().includes('projetos')) return;
      if (habitos.every(({ projeto_id: id }) => !id || nomes.has(id))) return;
      try {
        const { projetos } = await api('GET', '/api/projects');
        for (const { id, nome } of projetos) nomes.set(id, nome);
      } catch { /* sem os nomes */ }
    },
  };
}
