// ProjectSlot.js — um projeto na lista: posição, nome, começo do escopo, tarefas em entalhes e a
// janela entre início e prazo em uma régua. Os textos por extenso ficam em title e aria-label.
import { computed } from '/vendor/vue.esm-browser.prod.js';
import { t } from '../api.js';
import { dataLocal, diasEntre, formatarDataCompacta } from '../dates.js';
import { textoInicio, textoPrazo } from '../projects.js';
import StatusIcon from './StatusIcon.js';
import TimeRuler from './TimeRuler.js';

const ENTALHES_MAX = 12; // acima disso, a barra contínua

export default {
  components: { StatusIcon, TimeRuler },
  props: {
    projeto: { type: Object, required: true },
    numero: { type: Number, required: true },
    contagem: { type: Object, default: null }, // {concluidas, total}, ou null se não foi lida
    hoje: { type: String, required: true },
  },
  setup(props) {
    const descricao = computed(() => {
      if (!props.contagem) return null;
      const { total } = props.contagem;
      if (total === 0) return t('projeto.sem_tarefas');
      return t(total === 1 ? 'projeto.contagem_um' : 'projeto.contagem', props.contagem);
    });
    const comEntalhes = computed(() =>
      props.contagem?.total > 0 && props.contagem.total <= ENTALHES_MAX);

    // {dia, selo, extenso}. O dia marcado é hoje nos ativos e o da conclusão nos concluídos; nos
    // abandonados não há registro de quando pararam, e a régua fica sem marca.
    const tempo = computed(() => {
      const { concluido_em: momento, inicio, prazo, status } = props.projeto;
      const { hoje } = props;
      if (status === 'concluido' && momento) {
        const dia = dataLocal(new Date(momento));
        return {
          dia, selo: formatarDataCompacta(dia, hoje), extenso: t('projeto.concluido_em', { data: dia }),
        };
      }
      if (status !== 'ativo') return { dia: null, selo: null, extenso: null };
      const desdeInicio = diasEntre(inicio, hoje);
      if (desdeInicio < 0) {
        return { dia: hoje, selo: `em ${-desdeInicio}d`, extenso: textoInicio(desdeInicio) };
      }
      const atePrazo = diasEntre(hoje, prazo);
      const selo = atePrazo < 0 ? `+${-atePrazo}d` : `${atePrazo}d`;
      return {
        dia: hoje,
        selo: atePrazo === 0 ? t('ui.hoje').toLowerCase() : selo,
        extenso: textoPrazo(atePrazo),
      };
    });
    const janela = computed(() => {
      const { inicio, prazo } = props.projeto;
      return [`${inicio} → ${prazo}`, tempo.value.extenso].filter(Boolean).join(' · ');
    });

    return {
      comEntalhes, descricao, janela, t, tempo,
      compacta: (data) => formatarDataCompacta(data, props.hoje),
      endereco: computed(() => `#/projetos/${props.projeto.id}`),
    };
  },
  template: `
    <li class="slot">
      <span class="slot-numero" aria-hidden="true">{{ numero }}</span>
      <svg class="slot-separador" viewBox="0 0 6 32" aria-hidden="true">
        <path d="M3 6 6 9 3 12 0 9ZM3 20 6 23 3 26 0 23Z"></path>
      </svg>
      <div class="slot-centro">
        <a class="nome" :href="endereco">{{ projeto.nome }}</a>
        <p class="slot-escopo">{{ projeto.escopo }}</p>
        <div v-if="comEntalhes" class="entalhes" role="img" :aria-label="descricao">
          <span v-for="n in contagem.total" :key="n" :class="{ cheio: n <= contagem.concluidas }">
          </span>
        </div>
        <div v-else class="barra">
          <progress v-if="contagem" :max="contagem.total || 1" :value="contagem.concluidas"
            :aria-label="descricao"></progress>
          <template v-if="contagem?.total">
            <span v-for="n in 3" :key="n" class="quartil"></span>
          </template>
        </div>
      </div>
      <a class="slot-dados" :href="endereco" tabindex="-1">
        <span class="slot-contagem" :title="descricao">
          <StatusIcon situacao="concluida"></StatusIcon>
          {{ contagem?.concluidas ?? '–' }}/{{ contagem?.total ?? '–' }}
        </span>
        <span v-if="!projeto.prazo" class="slot-selo"
          :title="t('projeto.marco_inicio', { data: projeto.inicio })">
          <svg class="icone" viewBox="0 0 16 16" width="14" height="14" fill="none"
            stroke="currentColor" aria-hidden="true"><path d="M4 15V1.5L13 5 4 8.5"></path></svg>
          {{ compacta(projeto.inicio) }}
        </span>
        <template v-else>
          <span v-if="tempo.selo" class="slot-selo" :title="janela">
            <StatusIcon v-if="projeto.status === 'concluido'" situacao="concluido"></StatusIcon>
            <svg v-else class="icone" viewBox="0 0 16 16" width="14" height="14" fill="none"
              stroke="currentColor" aria-hidden="true">
              <path d="M2.5 1.5H13.5M2.5 14.5H13.5M4 1.5V4L8 8 4 12V14.5M12 1.5V4L8 8 12 12V14.5"></path>
            </svg>
            {{ tempo.selo }}
          </span>
          <span class="slot-janela" :title="janela">
            <TimeRuler :inicio="projeto.inicio" :prazo="projeto.prazo" :dia="tempo.dia"
              :descricao="janela"></TimeRuler>
            <span class="slot-datas" aria-hidden="true">
              <span>{{ compacta(projeto.inicio) }}</span><span>{{ compacta(projeto.prazo) }}</span>
            </span>
          </span>
        </template>
      </a>
    </li>
  `,
};
