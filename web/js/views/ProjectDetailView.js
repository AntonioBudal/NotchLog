// ProjectDetailView.js — página de um projeto: dados e status, gráfico de escopo, tarefas e hábitos
// ligados. Só a leitura do projeto impede a página; cada parte falha e é relida por conta própria.
import {
  computed, nextTick, onBeforeUnmount, ref,
} from '/vendor/vue.esm-browser.prod.js';
import {
  api, mensagemDe, pausa, sessao, t,
} from '../api.js';
import Divider from '../components/Divider.js';
import ErrorBoundary from '../components/ErrorBoundary.js';
import ProjectForm from '../components/ProjectForm.js';
import ProjectScopeChart from '../components/ProjectScopeChart.js';
import TaskList from '../components/TaskList.js';
import { dataLocal, observarDia } from '../dates.js';
import { medidaDe } from '../measures/index.js';
import { STATUS_PROJETO } from '../projects.js';
import { destino } from '../router.js';
import CalendarView from '../visualizations/CalendarView.js';

export default {
  components: {
    CalendarView, Divider, ErrorBoundary, ProjectForm, ProjectScopeChart, TaskList,
  },
  props: { id: { type: String, required: true } },
  setup(props) {
    const raiz = ref(null);
    const dados = ref(null); // {projeto, habitos}
    const falha = ref(null); // {texto, inexistente}
    const editando = ref(false);
    const aviso = ref('');
    const versao = ref(0); // muda quando o gráfico precisa ser relido
    const hoje = ref(dataLocal());
    onBeforeUnmount(observarDia(() => { hoje.value = dataLocal(); }));

    const caminho = `/api/projects/${props.id}`;

    // A resposta conta também as tarefas, o que a página não usa: com só elas ilegíveis, projeto e
    // hábitos vêm das listas.
    async function consultar() {
      try {
        return await api('GET', caminho);
      } catch (motivo) {
        if (motivo.codigo !== 'tasks_unreadable') throw motivo;
        const [{ projetos }, { habitos }] = await Promise.all([
          api('GET', '/api/projects'), api('GET', '/api/habits'),
        ]);
        const projeto = projetos.find(({ id }) => id === props.id);
        if (!projeto) throw motivo;
        return { projeto, habitos: habitos.filter((habito) => habito.projeto_id === props.id) };
      }
    }

    async function ler() {
      falha.value = null;
      try {
        const { habitos, projeto } = await consultar();
        dados.value = { projeto, habitos };
      } catch (motivo) {
        falha.value = { texto: mensagemDe(motivo), inexistente: motivo.status === 404 };
      }
    }

    /* ------------------------------- edição e status ------------------------------- */

    // O aviso é esvaziado antes, para que um texto repetido seja anunciado.
    async function gravado(projeto, texto) {
      dados.value.projeto = projeto;
      versao.value += 1;
      aviso.value = '';
      await nextTick();
      aviso.value = texto;
    }

    async function fechar() {
      editando.value = false;
      await nextTick();
      raiz.value?.querySelector('#projeto-editar')?.focus();
    }

    async function salvo(projeto) {
      gravado(projeto, t('projeto.salvo', { projeto: projeto.nome }));
      await fechar();
    }

    const mudando = ref(false);
    const erroStatus = ref(null);

    // O PUT troca a definição inteira: partir da que está no servidor agora.
    async function mudarStatus(status) {
      if (mudando.value || status === dados.value.projeto.status) return;
      mudando.value = true;
      erroStatus.value = null;
      aviso.value = '';
      try {
        const { nome, escopo, inicio, prazo } = (await consultar()).projeto;
        const { projeto } = await api('PUT', caminho, {
          nome, escopo, inicio, prazo, status,
        });
        const texto = t('projeto.status_salvo', { status: t(`projeto.status_${status}`) });
        await Promise.all([gravado(projeto, texto), pausa()]);
      } catch (motivo) {
        erroStatus.value = mensagemDe(motivo);
      } finally {
        mudando.value = false;
      }
    }

    /* ----------------------------------- hábitos ----------------------------------- */

    // Com as duas áreas de hábitos ocultas, o link levaria a Hoje.
    const comLink = computed(() => destino('habitos', sessao) === 'habitos');

    ler();

    return {
      aviso, comLink, dados, editando, erroStatus, falha, fechar, hoje, ler, medidaDe, mudando,
      mudarStatus, raiz, salvo, STATUS_PROJETO, t, versao,
      editar() {
        aviso.value = '';
        editando.value = true;
      },
    };
  },
  template: `
    <div ref="raiz" class="classico">
      <h1 tabindex="-1">{{ dados?.projeto.nome ?? t('projeto.titulo') }}</h1>
      <template v-if="falha">
        <p class="mensagem" role="alert">{{ falha.texto }}</p>
        <p v-if="falha.inexistente"><a href="#/projetos">{{ t('projeto.ver_lista') }}</a></p>
        <div v-else class="acoes">
          <button type="button" @click="ler">{{ t('ui.tentar_novamente') }}</button>
        </div>
      </template>
      <p v-else-if="!dados" role="status">{{ t('ui.carregando') }}</p>
      <template v-else>
        <div class="subtopo">
          <div class="alternador" role="group" :aria-label="t('projeto.status')">
            <button v-for="status in STATUS_PROJETO" :key="status" type="button"
              :aria-pressed="status === dados.projeto.status" :aria-disabled="mudando"
              @click="mudarStatus(status)">{{ t('projeto.status_' + status) }}</button>
          </div>
        </div>
        <p v-if="erroStatus" class="mensagem" role="alert">{{ erroStatus }}</p>
        <div class="ficha">
          <p class="ficha-topo">{{ t('projeto.escopo') }}</p>
          <p class="nota">{{ dados.projeto.escopo }}</p>
        </div>
        <dl class="dados">
          <div v-for="data in ['inicio', 'prazo']" :key="data">
            <dt>{{ t('projeto.' + data) }}</dt><dd class="numero">{{ dados.projeto[data] }}</dd>
          </div>
        </dl>
        <div class="caixa" :class="{ aberta: editando }">
          <button id="projeto-editar" type="button" class="caixa-topo" :aria-expanded="editando"
            @click="editando ? $refs.formulario.cancelar() : editar()">
            {{ t('projeto.editar') }}
          </button>
          <div v-if="editando" class="caixa-corpo">
            <ProjectForm ref="formulario" :projeto="dados.projeto" @salvo="salvo" @cancelar="fechar">
            </ProjectForm>
          </div>
        </div>
        <p class="apoio aviso" role="status">{{ aviso }}</p>

        <Divider></Divider>
        <section>
          <h2>{{ t('projeto.escopo_e_prazo') }}</h2>
          <ErrorBoundary>
            <ProjectScopeChart :projeto="dados.projeto" :hoje="hoje" :versao="versao">
            </ProjectScopeChart>
          </ErrorBoundary>
        </section>
        <Divider></Divider>
        <ErrorBoundary>
          <TaskList :projeto-id="dados.projeto.id" :hoje="hoje" @mudou="versao += 1"></TaskList>
        </ErrorBoundary>
        <Divider></Divider>
        <details class="caixa" open>
          <summary class="caixa-topo">
            <h2>{{ t('projeto.habitos') }}</h2>
            <span class="contagem">{{ dados.habitos.length }}</span>
          </summary>
          <div v-if="dados.habitos.length === 0" class="caixa-corpo">
            <p class="vazio">{{ t('projeto.nenhum_habito') }}</p>
          </div>
          <ul v-else class="linhas caixa-corpo">
            <li v-for="cada in dados.habitos" :key="cada.id" class="linha">
              <div class="linha-topo">
                <div class="linha-texto">
                  <a v-if="comLink" class="nome" :href="'#/habitos/' + cada.id">{{ cada.nome }}</a>
                  <span v-else class="nome">{{ cada.nome }}</span>
                  <span class="apoio">{{ t('habito.direcao_' + cada.direcao) }}</span>
                  <span v-if="cada.arquivado" class="apoio">{{ t('habito.arquivado') }}</span>
                </div>
              </div>
              <p v-if="!medidaDe(cada.tipo_medida)">{{ t('medida.desconhecida') }}</p>
              <ErrorBoundary v-else>
                <CalendarView compacto :habito="cada" :hoje="hoje" :versao="0"></CalendarView>
              </ErrorBoundary>
            </li>
          </ul>
        </details>
      </template>
    </div>
  `,
};
