// HabitDetailView.js — página de um hábito: cabeçalho, edição e a área reservada ao histórico.
// A spec 008 troca só o conteúdo de <section class="historico">, com um componente que recebe
// `habito`.
import {
  computed, nextTick, ref,
} from '/vendor/vue.esm-browser.prod.js';
import { api, mensagemDe, t } from '../api.js';
import HabitForm from '../components/HabitForm.js';
import { textoFrequencia, textoMeta } from '../habits.js';
import { medidaDe } from '../measures/index.js';

export default {
  components: { HabitForm },
  props: { id: { type: String, required: true } },
  setup(props) {
    const raiz = ref(null);
    const dados = ref(null); // o hábito
    const falha = ref(null); // {texto, inexistente}
    const editando = ref(false);
    const aviso = ref('');

    const medida = computed(() => medidaDe(dados.value?.tipo_medida));
    const itens = computed(() => {
      const { arquivado, direcao } = dados.value;
      return [
        ['habito.direcao', t(`habito.direcao_${direcao}`)],
        ['habito.tipo_medida', t(medida.value ? `medida.${medida.value.nome}` : 'medida.desconhecida')],
        ['habito.frequencia', textoFrequencia(dados.value)],
        [direcao === 'perder' ? 'habito.maximo' : 'habito.meta',
          textoMeta(dados.value, medida.value)],
        ['habito.situacao', arquivado ? t('habito.arquivado') : ''],
      ].filter(([, texto]) => texto);
    });

    async function ler() {
      falha.value = null;
      try {
        ({ habito: dados.value } = await api('GET', `/api/habits/${props.id}`));
      } catch (motivo) {
        falha.value = { texto: mensagemDe(motivo), inexistente: motivo.status === 404 };
      }
    }

    function editar() {
      aviso.value = '';
      editando.value = true;
    }

    async function fechar() {
      editando.value = false;
      await nextTick();
      raiz.value?.querySelector('#habito-editar')?.focus();
    }

    async function salvo(habito) {
      dados.value = habito;
      aviso.value = t('habito.salvo', { habito: habito.nome });
      await fechar();
    }

    ler();

    return { aviso, dados, editando, editar, falha, fechar, itens, ler, medida, raiz, salvo, t };
  },
  template: `
    <div ref="raiz">
      <h1 tabindex="-1">{{ dados?.nome ?? t('habito.titulo') }}</h1>
      <template v-if="falha">
        <p class="mensagem" role="alert">{{ falha.texto }}</p>
        <p v-if="falha.inexistente"><a href="#/habitos">{{ t('habito.ver_lista') }}</a></p>
        <div v-else class="acoes">
          <button type="button" @click="ler">{{ t('ui.tentar_novamente') }}</button>
        </div>
      </template>
      <p v-else-if="!dados" role="status">{{ t('ui.carregando') }}</p>
      <template v-else>
        <dl>
          <div v-for="[rotulo, texto] in itens" :key="rotulo">
            <dt>{{ t(rotulo) }}</dt><dd class="numero">{{ texto }}</dd>
          </div>
        </dl>
        <HabitForm v-if="editando" :habito="dados" @salvo="salvo" @cancelar="fechar"></HabitForm>
        <div v-else-if="medida" class="acoes">
          <button id="habito-editar" type="button" @click="editar">{{ t('habito.editar') }}</button>
        </div>
        <p class="apoio aviso" role="status">{{ aviso }}</p>
        <section class="historico">
          <h2>{{ t('habito.historico') }}</h2>
          <p class="apoio">{{ t('habito.historico_espera') }}</p>
        </section>
      </template>
    </div>
  `,
};
