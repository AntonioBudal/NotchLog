// StatusTabs.js — abas que filtram uma lista por situação, uma por vez. Quem usa guarda a atual.
import StatusIcon from './StatusIcon.js';

export default {
  components: { StatusIcon },
  props: {
    rotulo: { type: String, required: true },
    opcoes: { type: Array, required: true }, // {id, texto}; o id é a situação do ícone
    atual: { type: String, required: true },
  },
  emits: ['escolher'],
  template: `
    <div class="abas" role="group" :aria-label="rotulo">
      <button v-for="opcao in opcoes" :key="opcao.id" type="button" class="aba"
        :aria-pressed="opcao.id === atual" @click="$emit('escolher', opcao.id)">
        <svg v-for="lado in ['esquerda', 'direita']" :key="lado" class="cantoneira" :class="lado"
          viewBox="0 0 12 12" aria-hidden="true">
          <path d="M.5 11.5V.5H11.5V7.5H4.5V4.5H8"></path>
        </svg>
        <StatusIcon :situacao="opcao.id"></StatusIcon>
        <span>{{ opcao.texto }}</span>
      </button>
    </div>
  `,
};
