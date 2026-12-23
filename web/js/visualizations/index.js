// index.js — tabela das visualizações do histórico, na ordem do alternador. A página do hábito só
// as conhece por aqui. Contrato: specs/008-ui-charts-svg/contracts/ui.md ("Visualizações").
// Visualização nova: criar o componente, acrescentar uma linha à tabela e os textos. Para poder ser
// salva como preferida, o `id` também precisa constar do catálogo de src/config.c.
import { areaDe } from '../habits.js';
import CalendarView from './CalendarView.js';
import RawListView from './RawListView.js';
import TimelineView from './TimelineView.js';

export const visualizacoes = [
  {
    id: 'calendario',
    label: 'visualizacao.calendario',
    supportedTypes: ['feito', 'quantidade', 'duracao', 'escala', 'estruturado'],
    component: CalendarView,
  },
  {
    id: 'linha_tempo',
    label: 'visualizacao.linha_tempo',
    supportedTypes: ['quantidade', 'duracao', 'escala', 'estruturado'],
    component: TimelineView,
  },
  {
    id: 'lista',
    label: 'visualizacao.lista_crua',
    supportedTypes: ['feito', 'quantidade', 'duracao', 'escala', 'estruturado'],
    component: RawListView,
  },
];

export function compativeis(tipo) {
  return visualizacoes.filter(({ supportedTypes }) => supportedTypes.includes(tipo));
}

// Id que a página abre: a preferida do hábito, a da área ou a primeira da tabela, o que primeiro
// atender o tipo de medida; null se nenhuma atende. `config` é null quando não pôde ser lida.
export function inicial(habito, config) {
  const ids = compativeis(habito.tipo_medida).map(({ id }) => id);
  const area = config?.areas.find(({ id }) => id === areaDe(habito.direcao));
  return [config?.visualizacoes_habitos[habito.id], area?.visualizacao, ...ids]
    .find((id) => ids.includes(id)) ?? null;
}
