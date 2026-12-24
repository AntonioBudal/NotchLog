// App.js — moldura da interface: navegação, tela da rota atual, saída, tema e título.
import {
  computed, nextTick, ref, watch, watchEffect,
} from '/vendor/vue.esm-browser.prod.js';
import { api, conteudo, encerrarSessao, mensagemDe, sessao, t } from './api.js';
import LedgerBar from './components/LedgerBar.js';
import { itensNavegacao, parametro, rota } from './router.js';
import { aplicarTema, previa } from './theme.js';
import AuthView from './views/AuthView.js';
import HabitDetailView from './views/HabitDetailView.js';
import HabitsView from './views/HabitsView.js';
import ProjectDetailView from './views/ProjectDetailView.js';
import ProjectsView from './views/ProjectsView.js';
import QuizView from './views/QuizView.js';
import SettingsView from './views/SettingsView.js';
import TasksView from './views/TasksView.js';
import TodayView from './views/TodayView.js';

// Rota → tela.
const TELAS = {
  entrar: { tela: AuthView, titulo: 'ui.entrar', props: () => ({ modo: 'entrar' }) },
  cadastro: { tela: AuthView, titulo: 'ui.criar_conta', props: () => ({ modo: 'cadastro' }) },
  hoje: { tela: TodayView, titulo: 'ui.hoje' },
  habitos: { tela: HabitsView, titulo: 'ui.habitos' },
  habito: {
    tela: HabitDetailView,
    titulo: 'habito.titulo',
    item: 'habitos', // o que a navegação marca como atual
    props: () => ({ id: parametro.value }),
  },
  projetos: { tela: ProjectsView, titulo: 'area.projetos' },
  projeto: {
    tela: ProjectDetailView,
    titulo: 'projeto.titulo',
    item: 'projetos',
    props: () => ({ id: parametro.value }),
  },
  tarefas: { tela: TasksView, titulo: 'area.tarefas' },
  quiz: { tela: QuizView, titulo: 'quiz.titulo' },
  personalizacao: { tela: SettingsView, titulo: 'ui.personalizacao' },
};

export default {
  components: { LedgerBar },
  setup() {
    const atual = computed(() => TELAS[rota.value]);
    const itemAtual = computed(() => atual.value.item ?? rota.value);
    const itens = computed(() =>
      itensNavegacao(sessao.config).map((nome) => ({ nome, texto: t(TELAS[nome].titulo) })));

    const saindo = ref(false);
    const erroSaida = ref(null);

    async function sair() {
      if (saindo.value) return;
      saindo.value = true;
      erroSaida.value = null;
      try {
        await api('POST', '/api/auth/logout');
        encerrarSessao();
      } catch (erro) {
        // A sessão continua válida no servidor: dizer que a saída não foi concluída.
        if (erro.codigo === 'rede') erroSaida.value = `${mensagemDe(erro)} ${t('erro.generico')}`;
        else erroSaida.value = mensagemDe(erro);
      } finally {
        saindo.value = false;
      }
    }

    // Única chamada de aplicarTema: limpar previa.tema restaura o tema salvo.
    watchEffect(() => {
      aplicarTema(conteudo, previa.tema ?? sessao.config?.tema ?? conteudo.padrao);
    });
    watchEffect(() => {
      document.title = `${t(atual.value.titulo)} - ${t('app.nome')}`;
    });
    watch([rota, parametro], async () => {
      erroSaida.value = null;
      await nextTick();
      document.querySelector('h1')?.focus();
    });

    return {
      atual, erroSaida, itemAtual, itens, parametro, rota, saindo, sair, sessao, t,
    };
  },
  template: `
    <header v-if="sessao.ativa" class="topo">
      <LedgerBar></LedgerBar>
      <nav :aria-label="t('ui.navegacao')">
        <ul>
          <li v-for="item in itens" :key="item.nome">
            <a :href="'#/' + item.nome" :aria-current="item.nome === itemAtual ? 'page' : null">
              {{ item.texto }}
            </a>
          </li>
          <li>
            <button type="button" class="discreto" :aria-disabled="saindo" @click="sair">
              {{ t('ui.sair') }}
            </button>
          </li>
        </ul>
      </nav>
      <p v-if="erroSaida" class="mensagem" role="alert">{{ erroSaida }}</p>
    </header>
    <main>
      <p v-if="sessao.configIlegivel && rota !== 'personalizacao'" class="mensagem" role="status">
        {{ t('erro.config_ilegivel') }}
      </p>
      <component :is="atual.tela" :key="parametro" v-bind="atual.props?.()"></component>
    </main>
  `,
};
