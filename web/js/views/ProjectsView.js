// ProjectsView.js — lista de projetos por status e criação.
import {
  computed, nextTick, ref,
} from '/vendor/vue.esm-browser.prod.js';
import { api, mensagemDe, t } from '../api.js';
import ProjectForm from '../components/ProjectForm.js';
import { STATUS_PROJETO } from '../projects.js';
import { irPara } from '../router.js';

export default {
  components: { ProjectForm },
  setup() {
    const raiz = ref(null);
    const projetos = ref(null);
    const falha = ref(null);
    const filtro = ref('ativo');
    const criando = ref(false);

    const visiveis = computed(() =>
      projetos.value.filter(({ status }) => status === filtro.value));

    async function ler() {
      falha.value = null;
      try {
        ({ projetos: projetos.value } = await api('GET', '/api/projects'));
      } catch (motivo) {
        falha.value = mensagemDe(motivo);
      }
    }

    async function cancelar() {
      criando.value = false;
      await nextTick();
      raiz.value?.querySelector('#projeto-novo')?.focus();
    }

    ler();

    return {
      cancelar, criando, falha, filtro, ler, projetos, raiz, STATUS_PROJETO, t, visiveis,
      criado({ id }) { irPara(`projetos/${id}`); },
    };
  },
  template: `
    <div ref="raiz">
      <h1 tabindex="-1">{{ t('area.projetos') }}</h1>
      <template v-if="falha">
        <p class="mensagem" role="alert">{{ falha }}</p>
        <div class="acoes">
          <button type="button" @click="ler">{{ t('ui.tentar_novamente') }}</button>
        </div>
      </template>
      <p v-else-if="!projetos" role="status">{{ t('ui.carregando') }}</p>
      <template v-else>
        <ProjectForm v-if="criando" @salvo="criado" @cancelar="cancelar"></ProjectForm>
        <div v-else class="acoes">
          <button id="projeto-novo" type="button" class="principal" @click="criando = true">
            {{ t('projeto.novo') }}
          </button>
        </div>
        <div class="alternador" role="group" :aria-label="t('projeto.status')">
          <button v-for="status in STATUS_PROJETO" :key="status" type="button"
            :aria-pressed="status === filtro" @click="filtro = status">
            {{ t('projeto.filtro_' + status) }}
          </button>
        </div>
        <p v-if="visiveis.length === 0" role="status">{{ t('projeto.nenhum_' + filtro) }}</p>
        <ul v-else class="linhas">
          <li v-for="cada in visiveis" :key="cada.id" class="linha">
            <div class="linha-topo">
              <div class="linha-texto">
                <a class="nome" :href="'#/projetos/' + cada.id">{{ cada.nome }}</a>
                <span class="apoio numero">
                  {{ t('projeto.datas', { inicio: cada.inicio, prazo: cada.prazo }) }}
                </span>
              </div>
            </div>
          </li>
        </ul>
      </template>
    </div>
  `,
};
