// feito.js — tipo `feito`: um acionamento registra; não há valor a corrigir, só a desfazer.
import { t } from '../api.js';

const Entrada = {
  props: {
    habito: { type: Object, required: true },
    valor: { default: undefined },
    enviando: Boolean,
    rotulo: { type: String, required: true },
  },
  emits: ['confirmar', 'cancelar'],
  setup(props, { emit, expose }) {
    expose({ limpar() {} });
    return {
      confirmar() { if (!props.enviando) emit('confirmar', true); },
      texto: () => t(props.habito.direcao === 'criar' ? 'medida.marcar' : 'medida.registrar'),
    };
  },
  template: `
    <button type="button" :aria-disabled="enviando" :aria-label="texto() + ': ' + rotulo"
      @click="confirmar">{{ texto() }}</button>
  `,
};

// Em hábitos a perder contam as ocorrências; a criar, só se houve registro.
const ocorrencias = (total) => (total === 1
  ? t('medida.ocorrencia') : t('medida.ocorrencias', { total }));

export default {
  nome: 'feito',
  registroUnico: true,
  corrigivel: false,
  Entrada,
  Parametros: null,
  parametrosIniciais: () => ({}),
  travarParametros() {},
  lerParametros: () => ({ parametros: {} }),
  formatar: () => t('medida.feito'),
  formatarDia: (valor) => (valor === null ? '' : t('medida.feito')),
  unidadeMeta: ({ meta }) => t(meta.valor === 1 ? 'medida.vez' : 'medida.vezes'),
  // Gráficos: specs/008-ui-charts-svg/contracts/ui.md.
  casas: 6,
  inteiro: true,
  magnitude: ({ registros }, { direcao }) => (direcao === 'perder' ? registros : 1),
  faixa: () => null,
  textoDia: ({ registros }, { direcao }) => (direcao === 'perder'
    ? ocorrencias(registros) : t('medida.feito')),
  camposSerie: () => null,
  metaNaSerie: () => false,
};
