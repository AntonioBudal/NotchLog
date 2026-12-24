// TimeRuler.js — janela entre início e prazo em uma trilha com hastes nas pontas e um losango no dia
// marcado: dentro dela na proporção dos dias; fora dela, encostado por fora na haste mais próxima.
import { computed } from '/vendor/vue.esm-browser.prod.js';
import { diasEntre } from '../dates.js';

const LARGURA = 180;
const ESQUERDA = 11; // hastes: por fora de cada uma cabe o losango inteiro
const DIREITA = LARGURA - ESQUERDA;
const RAIO = 4.5;
const FOLGA = RAIO + 1.5; // do centro do losango encostado até a haste

export default {
  props: {
    inicio: { type: String, required: true },
    prazo: { type: String, required: true },
    dia: { type: String, default: null }, // null: sem marca
    descricao: { type: String, required: true },
  },
  setup(props) {
    // {x, fase}
    const marca = computed(() => {
      const { dia, inicio, prazo } = props;
      if (!dia) return null;
      if (dia < inicio) return { x: ESQUERDA - FOLGA, fase: 'antes' };
      if (dia > prazo) return { x: DIREITA + FOLGA, fase: 'depois' };
      const total = diasEntre(inicio, prazo);
      const parte = total === 0 ? 0.5 : diasEntre(inicio, dia) / total; // um dia só: no meio
      return { x: ESQUERDA + parte * (DIREITA - ESQUERDA), fase: 'durante' };
    });
    return {
      DIREITA, ESQUERDA, LARGURA, marca,
      losango: `M0 ${-RAIO} ${RAIO} 0 0 ${RAIO} ${-RAIO} 0Z`,
    };
  },
  template: `
    <svg class="regua" :viewBox="'0 0 ' + LARGURA + ' 12'" role="img" :aria-label="descricao">
      <path class="regua-trilha"
        :d="'M' + ESQUERDA + ' 1V11M' + ESQUERDA + ' 6H' + DIREITA + 'M' + DIREITA + ' 1V11'"></path>
      <path v-if="marca" class="regua-marca" :class="marca.fase" :d="losango"
        :transform="'translate(' + marca.x + ' 6)'"></path>
    </svg>
  `,
};
