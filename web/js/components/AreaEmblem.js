// AreaEmblem.js — emblema de uma área: selo chanfrado para tarefas, entalhes para projetos e, para
// as duas áreas de hábitos, o emblema de um hábito. O selo também marca cada tarefa em Hoje.
// Só decoração: o nome da área ou da tarefa está sempre ao lado, em texto.
import HabitEmblem from './HabitEmblem.js';

export default {
  components: { HabitEmblem },
  props: {
    area: { type: String, required: true },
    marcado: Boolean, // tarefa concluída
  },
  template: `
    <HabitEmblem v-if="area === 'habitos_criar'" direcao="criar" tipo="feito" frequencia="diaria">
    </HabitEmblem>
    <HabitEmblem v-else-if="area === 'habitos_perder'" direcao="perder" tipo="feito"></HabitEmblem>
    <svg v-else class="emblema" :class="{ marcado }" viewBox="0 0 36 36" width="36" height="36"
      fill="none" stroke="currentColor" aria-hidden="true">
      <path class="emblema-fundo" d="M10 3H26L33 10V26L26 33H10L3 26V10Z"></path>
      <path d="M10 3H26L33 10V26L26 33H10L3 26V10Z"></path>
      <template v-if="area === 'tarefas'">
        <path d="M18 8.5 27.5 18 18 27.5 8.5 18Z"></path>
        <path class="emblema-centro" d="M18 14 22 18 18 22 14 18Z"></path>
      </template>
      <template v-else>
        <path d="M9 13.5h4v9H9ZM16 13.5h4v9h-4ZM23 13.5h4v9h-4Z"></path>
        <path class="emblema-cheio" d="M9 13.5h4v9H9ZM16 13.5h4v9h-4Z"></path>
      </template>
    </svg>
  `,
};
