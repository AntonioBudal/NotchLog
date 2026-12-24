// ConfirmDialog.js — caixa de confirmação sobre a página. Existe enquanto a pergunta está aberta:
// quem usa a monta com v-if e a retira ao confirmar ou ao receber `cancelar`.
import { nextTick, onMounted, ref } from '/vendor/vue.esm-browser.prod.js';

export default {
  props: { rotulo: { type: String, required: true } }, // id do elemento com a pergunta
  emits: ['cancelar'],
  setup(props, { emit }) {
    const quadro = ref(null);

    function mostrar() {
      if (quadro.value && !quadro.value.open) quadro.value.showModal();
    }

    // O navegador pode fechar por conta própria (Esc repetido, gesto de voltar). Durante um envio,
    // quem usa recusa o cancelamento, e a caixa volta.
    async function fechada() {
      emit('cancelar');
      await nextTick();
      mostrar();
    }

    onMounted(mostrar);
    return { fechada, quadro };
  },
  template: `
    <dialog ref="quadro" class="confirmacao" :aria-labelledby="rotulo"
      @cancel.prevent="$emit('cancelar')" @close="fechada">
      <slot></slot>
    </dialog>
  `,
};
