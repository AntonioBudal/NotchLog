// escala.js — tipo `escala`: um inteiro de min a max. Até 11 opções, um botão para cada uma;
// acima disso (o servidor aceita 0 a 100), campo numérico.
import { computed, ref } from '/vendor/vue.esm-browser.prod.js';
import { t } from '../api.js';
import { formatarNumero, lerNumero } from '../numbers.js';
import { entradaNumerica } from './numerica.js';

const OPCOES_MAX = 11;
const LIMITE = { inteiro: true, min: 0, max: 100 };

const Numerica = entradaNumerica(({ parametros: { min, max } }) => ({
  inteiro: true, min, max, unidade: `(${min}–${max})`, erro: t('erro.vezes', { min, max }),
}));

const Entrada = {
  components: { Numerica },
  props: {
    habito: { type: Object, required: true },
    valor: { default: undefined },
    enviando: Boolean,
    embutida: Boolean, // escolher só seleciona; quem usa lê o valor por ler()
    rotulo: { type: String, required: true },
  },
  emits: ['confirmar', 'cancelar'],
  setup(props, { emit, expose }) {
    const numerica = ref(null);
    const opcoes = computed(() => {
      const { min, max } = props.habito.parametros;
      return Array.from({ length: max - min + 1 }, (_, i) => min + i);
    });
    const escolhido = ref(props.valor);
    expose({
      // Embutida, sempre recebe um valor inicial: há sempre uma opção escolhida.
      ler: () => (numerica.value ? numerica.value.ler() : { valor: escolhido.value }),
      limpar() {
        escolhido.value = props.valor;
        numerica.value?.limpar();
      },
    });
    return {
      atual: computed(() => (props.embutida ? escolhido.value : props.valor)),
      escolher(n) {
        if (props.enviando) return;
        if (props.embutida) escolhido.value = n;
        else emit('confirmar', n);
      },
      numerica,
      opcoes,
      OPCOES_MAX,
    };
  },
  template: `
    <Numerica v-if="opcoes.length > OPCOES_MAX" ref="numerica" v-bind="$props"
      @confirmar="$emit('confirmar', $event)" @cancelar="$emit('cancelar')"></Numerica>
    <div v-else class="opcoes" role="group" :aria-label="rotulo"
      @keydown.esc.prevent="$emit('cancelar')">
      <button v-for="n in opcoes" :key="n" type="button" class="numero" :aria-disabled="enviando"
        :aria-pressed="atual === undefined ? null : n === atual" @click="escolher(n)">
        {{ n }}
      </button>
    </div>
  `,
};

const Parametros = {
  props: {
    rascunho: { type: Object, required: true },
    travado: Boolean,
    erro: { type: Object, default: null },
  },
  setup: () => ({
    campos: [{ nome: 'min', texto: 'medida.minimo' }, { nome: 'max', texto: 'medida.maximo' }], t,
  }),
  template: `
    <div class="em-linha grupo">
      <div v-for="campo in campos" :key="campo.nome" class="campo curto">
        <label :for="'medida-' + campo.nome">{{ t(campo.texto) }}</label>
        <input :id="'medida-' + campo.nome" v-model="rascunho[campo.nome]" type="text"
          inputmode="numeric" autocomplete="off" class="numero" :readonly="travado"
          :aria-invalid="erro !== null && (erro.campo === 'min') === (campo.nome === 'min')"
          :aria-describedby="erro ? 'erro-intervalo' : travado ? 'habito-travado' : null">
      </div>
      <p v-if="erro" id="erro-intervalo" class="mensagem" role="alert">{{ erro.texto }}</p>
    </div>
  `,
};

const CASAS = 2; // o valor do dia e do período é uma média

const parametrosIniciais = ({ min = 1, max = 5 } = {}) => ({ min: String(min), max: String(max) });

export default {
  nome: 'escala',
  registroUnico: true,
  corrigivel: true,
  Entrada,
  Parametros,
  parametrosIniciais,
  travarParametros(rascunho, parametros) {
    Object.assign(rascunho, parametrosIniciais(parametros));
  },
  lerParametros(rascunho) {
    const min = lerNumero(rascunho.min, LIMITE);
    const max = lerNumero(rascunho.max, LIMITE);
    if (min !== null && max !== null && min < max) return { parametros: { min, max } };
    return { erro: { campo: min === null ? 'min' : 'max', texto: t('erro.intervalo') } };
  },
  formatar: (valor) => formatarNumero(valor),
  formatarDia: (valor) => (valor === null ? '' : formatarNumero(valor)),
  unidadeMeta: () => '',
  // Gráficos: specs/008-ui-charts-svg/contracts/ui.md.
  casas: CASAS,
  inteiro: true,
  magnitude: ({ valor }) => valor,
  faixa: ({ min, max }) => ({ min, max }),
  textoDia: ({ valor }) => formatarNumero(valor, CASAS),
  camposSerie: () => null,
  metaNaSerie: ({ meta }) => Boolean(meta), // média: vale para qualquer período
};
