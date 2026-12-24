// HabitEmblem.js — emblema de um hábito, em três camadas: o triângulo é a direção (para cima, a
// criar; para baixo, a perder), o centro é o tipo de medida e o anel é a frequência (contínuo todos
// os dias, segmentado em dias ou vezes, tracejado e aberto sem frequência fixa).
// Acompanha sempre os mesmos dados em texto, por isso fica fora da árvore de acessibilidade.
// As cores e o preenchimento vêm das classes de web/css/molduras.css.
import { computed } from '/vendor/vue.esm-browser.prod.js';

const TRIANGULOS = {
  criar: 'M18 5 29.3 24.5H6.7Z',
  perder: 'M18 31 6.7 11.5H29.3Z',
};

// Cabem no círculo inscrito no triângulo: raio 6,5 em torno de 18,18.
const CENTROS = {
  feito: 'M15 18a3 3 0 1 0 6 0a3 3 0 1 0-6 0Z',
  quantidade: 'M13.4 18.5h2v3h-2ZM17 16.5h2v5h-2ZM20.6 14.5h2v7h-2Z',
  duracao: 'M14.7 14H21.3L14.7 22H21.3Z',
  escala: 'M13 18H23M13 16V20M15.5 17V19M18 16V20M20.5 17V19M23 16V20',
  estruturado: 'M18 14.4 14.6 20.2H21.4Z'
    + 'M16.6 14.4a1.4 1.4 0 1 0 2.8 0a1.4 1.4 0 1 0-2.8 0Z'
    + 'M13.2 20.2a1.4 1.4 0 1 0 2.8 0a1.4 1.4 0 1 0-2.8 0Z'
    + 'M20 20.2a1.4 1.4 0 1 0 2.8 0a1.4 1.4 0 1 0-2.8 0Z',
};

const SEGMENTADAS = ['dias_fixos', 'x_por_semana', 'x_por_mes'];

export default {
  props: {
    direcao: { type: String, required: true },
    tipo: { type: String, required: true }, // tipo de medida; um desconhecido fica sem centro
    frequencia: { type: String, default: null }, // só hábitos a criar têm
    marcado: Boolean, // já registrado hoje
    lado: { type: Number, default: 36 },
  },
  setup(props) {
    const anel = computed(() => {
      if (props.direcao === 'perder') return 'aberto';
      if (props.frequencia === 'diaria') return 'continuo';
      return SEGMENTADAS.includes(props.frequencia) ? 'segmentado' : 'aberto';
    });
    return { anel, CENTROS, TRIANGULOS };
  },
  template: `
    <svg class="emblema" :class="{ marcado }" viewBox="0 0 36 36" :width="lado" :height="lado"
      fill="none" stroke="currentColor" aria-hidden="true">
      <circle class="emblema-fundo" cx="18" cy="18" r="16.5"></circle>
      <circle v-if="anel === 'continuo'" cx="18" cy="18" r="16.5"></circle>
      <template v-else-if="anel === 'segmentado'">
        <circle cx="18" cy="18" r="16.5" pathLength="60" stroke-dasharray="7 3"
          stroke-dashoffset="-1.5"></circle>
        <path class="emblema-marcas" d="M34.5 18h.01M26.25 32.29h.01M9.75 32.29h.01M1.5 18h.01M9.75 3.71h.01M26.25 3.71h.01"></path>
      </template>
      <path v-else d="M9.75 32.29A16.5 16.5 0 1 1 26.25 32.29" stroke-dasharray="3 2.6"></path>
      <path :d="TRIANGULOS[direcao]"></path>
      <path v-if="CENTROS[tipo]" class="emblema-centro" :d="CENTROS[tipo]"></path>
    </svg>
  `,
};
