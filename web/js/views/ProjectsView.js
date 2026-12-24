// ProjectsView.js — lista de projetos por status e criação.
import {
  computed, nextTick, onBeforeUnmount, ref,
} from '/vendor/vue.esm-browser.prod.js';
import { api, mensagemDe, t } from '../api.js';
import Divider from '../components/Divider.js';
import ProjectForm from '../components/ProjectForm.js';
import ProjectSlot from '../components/ProjectSlot.js';
import StatusTabs from '../components/StatusTabs.js';
import { dataLocal, observarDia } from '../dates.js';
import { STATUS_PROJETO } from '../projects.js';
import { irPara } from '../router.js';

export default {
  components: { Divider, ProjectForm, ProjectSlot, StatusTabs },
  setup() {
    const raiz = ref(null);
    const projetos = ref(null);
    const falha = ref(null);
    const tarefas = ref(null);
    const falhaTarefas = ref(null);
    const filtro = ref('ativo');
    const abas = STATUS_PROJETO.map((id) => ({ id, texto: t(`projeto.filtro_${id}`) }));
    const criando = ref(false);
    const hoje = ref(dataLocal());
    onBeforeUnmount(observarDia(() => { hoje.value = dataLocal(); }));

    const visiveis = computed(() =>
      projetos.value.filter(({ status }) => status === filtro.value));

    // {concluidas, total} por projeto. Como no gráfico de escopo, as descartadas ficam de fora.
    const contagens = computed(() => {
      const porProjeto = new Map();
      for (const { projeto_id: id, status } of tarefas.value ?? []) {
        if (status === 'descartada') continue;
        const { concluidas, total } = porProjeto.get(id) ?? { concluidas: 0, total: 0 };
        porProjeto.set(id, {
          concluidas: concluidas + (status === 'concluida' ? 1 : 0), total: total + 1,
        });
      }
      return porProjeto;
    });
    // null enquanto as tarefas não foram lidas: zero seria um dado falso.
    const contagemDe = ({ id }) =>
      (tarefas.value ? contagens.value.get(id) ?? { concluidas: 0, total: 0 } : null);

    // Sem as tarefas, a lista de projetos continua de pé, só que sem as contagens.
    async function lerTarefas() {
      falhaTarefas.value = null;
      try {
        ({ tarefas: tarefas.value } = await api('GET', '/api/tasks'));
      } catch (motivo) {
        falhaTarefas.value = mensagemDe(motivo);
      }
    }

    async function lerProjetos() {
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

    function ler() {
      lerProjetos();
      lerTarefas();
    }

    ler();

    return {
      abas, cancelar, contagemDe, criando, falha, falhaTarefas, filtro, hoje, ler, lerTarefas, projetos,
      raiz, t, visiveis,
      criado({ id }) { irPara(`projetos/${id}`); },
    };
  },
  template: `
    <div ref="raiz" class="classico">
      <h1 tabindex="-1">{{ t('area.projetos') }}</h1>
      <template v-if="falha">
        <p class="mensagem" role="alert">{{ falha }}</p>
        <div class="acoes">
          <button type="button" @click="ler">{{ t('ui.tentar_novamente') }}</button>
        </div>
      </template>
      <p v-else-if="!projetos" role="status">{{ t('ui.carregando') }}</p>
      <template v-else>
        <StatusTabs :rotulo="t('projeto.status')" :opcoes="abas" :atual="filtro"
          @escolher="filtro = $event"></StatusTabs>
        <div class="caixa" :class="{ aberta: criando }">
          <button id="projeto-novo" type="button" class="caixa-topo" :aria-expanded="criando"
            @click="criando ? $refs.formulario.cancelar() : (criando = true)">
            {{ t('projeto.novo') }}
          </button>
          <div v-if="criando" class="caixa-corpo">
            <ProjectForm ref="formulario" @salvo="criado" @cancelar="cancelar"></ProjectForm>
          </div>
        </div>
        <Divider></Divider>
        <template v-if="falhaTarefas">
          <p class="mensagem" role="alert">{{ falhaTarefas }}</p>
          <div class="acoes">
            <button type="button" @click="lerTarefas">{{ t('ui.tentar_novamente') }}</button>
          </div>
        </template>
        <p v-if="visiveis.length === 0" class="vazio" role="status">{{ t('projeto.nenhum_' + filtro) }}</p>
        <ol v-else class="slots">
          <ProjectSlot v-for="(cada, posicao) in visiveis" :key="cada.id" :projeto="cada"
            :numero="posicao + 1" :contagem="contagemDe(cada)" :hoje="hoje"></ProjectSlot>
        </ol>
      </template>
    </div>
  `,
};
