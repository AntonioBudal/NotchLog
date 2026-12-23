// habits.js — o que lista, formulário, página do hábito e Hoje têm em comum sobre um hábito.
import { sessao, t } from './api.js';
import { formatarNumero } from './numbers.js';

// Ordem padrão do servidor, usada quando a configuração não pôde ser lida.
const AREAS_PADRAO = ['tarefas', 'projetos', 'habitos_criar', 'habitos_perder'];
const DIRECAO_DA_AREA = { habitos_criar: 'criar', habitos_perder: 'perder' };

// Ids das áreas visíveis, na ordem escolhida.
export function areasVisiveis() {
  if (!sessao.config) return AREAS_PADRAO;
  return sessao.config.areas.filter((area) => area.visivel).map((area) => area.id);
}

export function direcoesVisiveis() {
  return areasVisiveis().map((id) => DIRECAO_DA_AREA[id]).filter(Boolean);
}

export function textoFrequencia({ frequencia }) {
  if (!frequencia) return '';
  switch (frequencia.tipo) {
    case 'dias_fixos':
      return [...frequencia.dias].sort().map((dia) => t(`habito.dia_${dia}`)).join(', ');
    case 'x_por_semana': return t('habito.vezes_semana', { vezes: frequencia.vezes });
    case 'x_por_mes': return t('habito.vezes_mes', { vezes: frequencia.vezes });
    default: return t(`habito.frequencia_${frequencia.tipo}`);
  }
}

export function textoMeta(habito, medida) {
  const { direcao, meta } = habito;
  if (!meta || !medida) return '';
  const texto = [
    formatarNumero(meta.valor), medida.unidadeMeta(habito), t(`habito.por_${meta.periodo}`),
  ].filter(Boolean).join(' ');
  return direcao === 'perder' ? t('habito.no_maximo', { meta: texto }) : texto;
}
