// quantidade.js — tipo `quantidade`: número maior que zero, com a unidade definida no hábito.
import { t } from '../api.js';
import { formatarNumero } from '../numbers.js';
import { entradaNumerica } from './numerica.js';

const UNIDADE_MAX = 32;

const Parametros = {
  props: {
    rascunho: { type: Object, required: true },
    travado: Boolean,
    erro: { type: Object, default: null },
  },
  setup: () => ({ t, UNIDADE_MAX }),
  template: `
    <div class="campo">
      <label for="medida-unidade">{{ t('medida.unidade') }}</label>
      <input id="medida-unidade" v-model="rascunho.unidade" type="text" autocomplete="off"
        :maxlength="UNIDADE_MAX" :readonly="travado" :aria-invalid="erro !== null"
        :aria-describedby="erro ? 'erro-unidade' : travado ? 'habito-travado' : null">
      <p v-if="erro" id="erro-unidade" class="mensagem" role="alert">{{ erro.texto }}</p>
    </div>
  `,
};

const formatar = (valor, { unidade }) => `${formatarNumero(valor)} ${unidade}`;

export default {
  nome: 'quantidade',
  registroUnico: false,
  corrigivel: true,
  Entrada: entradaNumerica(({ parametros }) => ({
    min: 0.000001, max: 1e9, unidade: parametros.unidade, erro: t('erro.valor'),
  })),
  Parametros,
  parametrosIniciais: ({ unidade = '' } = {}) => ({ unidade }),
  travarParametros(rascunho, { unidade }) { rascunho.unidade = unidade; },
  lerParametros(rascunho) {
    const unidade = rascunho.unidade.trim();
    return unidade
      ? { parametros: { unidade } }
      : { erro: { campo: 'unidade', texto: t('erro.unidade') } };
  },
  formatar,
  formatarDia: (valor, parametros) => (valor === null ? '' : formatar(valor, parametros)),
  unidadeMeta: ({ parametros }) => parametros.unidade,
  // Gráficos: specs/008-ui-charts-svg/contracts/ui.md.
  casas: 6,
  inteiro: false,
  magnitude: ({ valor }) => valor,
  faixa: () => null,
  textoDia: ({ valor }, { parametros }) => formatar(valor, parametros),
  camposSerie: () => null,
  metaNaSerie: ({ meta }, periodo) => meta?.periodo === periodo,
};
