// numerica.js — Entrada comum aos tipos cujo valor é um número digitado.
// regras(habito) → {inteiro, min, max, unidade, erro}, com `erro` já em texto.
import { computed, ref, useId } from '/vendor/vue.esm-browser.prod.js';
import { t } from '../api.js';
import { formatarNumero, lerNumero } from '../numbers.js';

export function entradaNumerica(regras) {
  return {
    props: {
      habito: { type: Object, required: true },
      valor: { default: undefined },
      enviando: Boolean,
      embutida: Boolean, // quem usa tem o próprio Salvar e lê o valor por ler()
      rotulo: { type: String, required: true },
    },
    emits: ['confirmar', 'cancelar'],
    setup(props, { emit, expose }) {
      const inicial = () => (props.valor === undefined ? '' : formatarNumero(props.valor));
      const idErro = useId();
      const campo = ref(null);
      const texto = ref(inicial());
      const erro = ref(null);
      const regra = computed(() => regras(props.habito));
      const acao = computed(() => t(props.valor === undefined ? 'medida.registrar' : 'ui.salvar'));

      function limpar() {
        texto.value = inicial();
        erro.value = null;
      }

      // {valor}, ou null depois de indicar e focar o erro.
      function ler() {
        const valor = lerNumero(texto.value, regra.value);
        erro.value = valor === null ? regra.value.erro : null;
        if (valor !== null) return { valor };
        campo.value?.focus();
        return null;
      }

      function confirmar() {
        if (props.enviando) return;
        if (props.embutida) {
          emit('confirmar');
          return;
        }
        const lido = ler();
        if (lido) emit('confirmar', lido.valor);
      }

      function cancelar() {
        limpar();
        emit('cancelar');
      }

      expose({ ler, limpar });
      return { acao, campo, cancelar, confirmar, erro, idErro, regra, texto };
    },
    template: `
      <form class="entrada" novalidate @submit.prevent="confirmar" @keydown.esc.prevent="cancelar">
        <input ref="campo" v-model="texto" type="text" class="numero" autocomplete="off"
          :inputmode="regra.inteiro ? 'numeric' : 'decimal'" :aria-label="rotulo"
          :aria-invalid="erro !== null" :aria-describedby="erro ? idErro : null"
          @input="erro = null">
        <span v-if="regra.unidade" class="apoio">{{ regra.unidade }}</span>
        <button v-if="!embutida" type="submit" :aria-disabled="enviando"
          :aria-label="acao + ': ' + rotulo">
          {{ acao }}
        </button>
        <p v-if="erro" :id="idErro" class="mensagem" role="alert">{{ erro }}</p>
      </form>
    `,
  };
}
