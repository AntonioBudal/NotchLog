// duracao.js — tipo `duracao`: minutos inteiros, de 1 a 1440.
import { t } from '../api.js';
import { formatarNumero } from '../numbers.js';
import { entradaNumerica } from './numerica.js';

const formatar = (valor) => `${formatarNumero(valor)} ${t('medida.min')}`;

export default {
  nome: 'duracao',
  registroUnico: false,
  corrigivel: true,
  Entrada: entradaNumerica(() => ({
    inteiro: true, min: 1, max: 1440, unidade: t('medida.min'), erro: t('erro.minutos'),
  })),
  Parametros: null,
  parametrosIniciais: () => ({}),
  travarParametros() {},
  lerParametros: () => ({ parametros: {} }),
  formatar,
  formatarDia: (valor) => (valor === null ? '' : formatar(valor)),
  unidadeMeta: () => t('medida.min'),
  // Gráficos: specs/008-ui-charts-svg/contracts/ui.md.
  casas: 6,
  inteiro: true,
  magnitude: ({ valor }) => valor,
  faixa: () => null,
  textoDia: ({ valor }) => formatar(valor),
  camposSerie: () => null,
  metaNaSerie: ({ meta }, periodo) => meta?.periodo === periodo,
};
