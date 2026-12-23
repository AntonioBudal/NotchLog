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

export function areaDe(direcao) {
  return direcao === 'perder' ? 'habitos_perder' : 'habitos_criar';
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

// Número agregado com a unidade da medida, no singular ou no plural.
export function comUnidade(n, habito, medida) {
  const unidade = medida.unidadeMeta({ ...habito, meta: { valor: n } });
  return [formatarNumero(n, medida.casas), unidade].filter(Boolean).join(' ');
}

// `dias` é dias_desde_ultima_ocorrencia: null se nunca houve; undefined em hábitos a criar.
export function textoUltima(dias) {
  if (dias === undefined) return '';
  if (dias === null) return t('hoje.sem_ocorrencia');
  if (dias === 0) return t('hoje.ultima_hoje');
  return dias === 1 ? t('hoje.ultima_um') : t('hoje.ultima', { dias });
}
