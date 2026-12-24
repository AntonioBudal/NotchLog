// LedgerBar.js — faixa superior: brasão, nome da conta, contagens do dia e data local.
// Só existe com a sessão aberta: montar é entrar, e desmontar descarta tudo da conta anterior.
import {
  computed, onBeforeUnmount, ref, watch,
} from '/vendor/vue.esm-browser.prod.js';
import { api, gravacoes, t } from '../api.js';
import { dataLocal, formatarDataCurta, observarDia } from '../dates.js';
import { areasVisiveis } from '../habits.js';
import Crest from './Crest.js';

const SEM_VALOR = '–';

export default {
  components: { Crest },
  setup() {
    const usuario = ref('');
    const hoje = ref(dataLocal());
    const dia = ref(null); // resposta de /api/today, ou null se não pôde ser lida
    const projetos = ref(null); // idem, de /api/projects
    let consulta = 0;

    // A falha de uma leitura não esconde a outra; as telas já explicam o que não pôde ser lido.
    const tentar = (caminho) => api('GET', caminho).catch(() => null);

    async function ler() {
      consulta += 1;
      const minha = consulta;
      const [doDia, lista] = await Promise.all([
        tentar(`/api/today?date=${hoje.value}`), tentar('/api/projects'),
      ]);
      if (minha !== consulta) return; // resposta atrasada
      dia.value = doDia;
      projetos.value = lista?.projetos ?? null;
    }

    async function lerUsuario() {
      usuario.value = (await tentar('/api/auth/me'))?.username ?? '';
    }

    const contagens = {
      habitos_criar() {
        const esperados = dia.value?.esperados;
        if (!esperados) return SEM_VALOR;
        return `${esperados.filter(({ registros }) => registros.length > 0).length}/${esperados.length}`;
      },
      tarefas: () => dia.value?.tarefas.length ?? SEM_VALOR,
      projetos: () => projetos.value?.filter(({ status }) => status === 'ativo').length ?? SEM_VALOR,
    };

    // Ordem fixa; como no resto da interface, o que é de uma área oculta não aparece.
    const contadores = computed(() => [
      ['habitos_criar', 'ui.hoje'], ['tarefas', 'area.tarefas'], ['projetos', 'area.projetos'],
    ].filter(([area]) => areasVisiveis().includes(area))
      .map(([area, rotulo]) => ({ area, rotulo: t(rotulo), valor: contagens[area]() })));

    watch(gravacoes, () => {
      ler();
      if (!usuario.value) lerUsuario();
    });
    onBeforeUnmount(observarDia(() => {
      if (hoje.value === dataLocal()) return;
      hoje.value = dataLocal();
      ler();
    }));
    ler();
    lerUsuario();

    return { contadores, formatarDataCurta, hoje, usuario };
  },
  template: `
    <div class="faixa">
      <Crest :usuario="usuario"></Crest>
      <p class="estandarte" :title="usuario"><span>{{ usuario }}</span></p>
      <ul class="contadores">
        <li v-for="cada in contadores" :key="cada.area">
          {{ cada.rotulo }}: <strong>{{ cada.valor }}</strong>
        </li>
      </ul>
      <time class="data-local" :datetime="hoje">{{ formatarDataCurta(hoje) }}</time>
    </div>
  `,
};
