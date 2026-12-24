// StatusIcon.js — situação de uma tarefa ou de um projeto em um losango. Acompanha sempre um texto,
// por isso fica fora da árvore de acessibilidade.
const NUCLEOS = {
  aberta: '',
  ativo: 'M8 5 11 8 8 11 5 8Z',
  concluida: 'M5 8.2 7.2 10.4 11 6.2',
  concluido: 'M5 8.2 7.2 10.4 11 6.2',
  descartada: 'M5 8H11',
  abandonado: 'M2.5 13.5 13.5 2.5',
};

export default {
  props: { situacao: { type: String, required: true } },
  setup(props) {
    return { desenho: () => `M8 .8 15.2 8 8 15.2 .8 8Z${NUCLEOS[props.situacao] ?? ''}` };
  },
  template: `
    <svg class="icone" viewBox="0 0 16 16" width="14" height="14" fill="none"
      stroke="currentColor" aria-hidden="true">
      <path :d="desenho()"></path>
    </svg>
  `,
};
