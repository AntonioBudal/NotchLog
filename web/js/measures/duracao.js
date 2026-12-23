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
};
