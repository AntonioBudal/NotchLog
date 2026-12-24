// TodayView.js — Hoje: hábitos esperados, livres e a perder, tarefas previstas e o registro em
// outra data. Toda gravação é seguida de nova leitura de /api/today; as linhas têm o id do hábito
// como chave, então o que está sendo digitado em outras linhas permanece.
import {
  computed, nextTick, onBeforeUnmount, reactive, ref, shallowRef,
} from '/vendor/vue.esm-browser.prod.js';
import {
  api, desatualizado, mensagemDe, pausa, sessao, t,
} from '../api.js';
import AreaEmblem from '../components/AreaEmblem.js';
import HabitRow from '../components/HabitRow.js';
import SelectBox from '../components/SelectBox.js';
import {
  dataLocal, dataValida, formatarData, formatarDataPlaca, observarDia,
} from '../dates.js';
import { areasVisiveis } from '../habits.js';
import { medidaDe } from '../measures/index.js';
import { atraso, atrasoCurto, nomesDeProjeto } from '../projects.js';
import { destino } from '../router.js';

const GRUPOS_DA_AREA = { habitos_criar: ['esperados', 'livres'], habitos_perder: ['perder'] };
const SINAIS = { esperados: '△', livres: '△', perder: '▽', tarefas: '◇' };

const ordemDaTarefa = ({ tarefa }) => `${tarefa.data_prevista} ${tarefa.criada_em}`;

export default {
  components: { AreaEmblem, HabitRow, SelectBox },
  setup() {
    const raiz = ref(null);
    const dia = shallowRef(null); // última resposta de /api/today
    const erro = ref(null); // a leitura falhou
    const aviso = ref('');
    const { lerNomes, nomeDoProjeto } = nomesDeProjeto();
    let consulta = 0;

    /* ---------------------------------- leitura ---------------------------------- */

    const linhas = new Map(); // id do hábito → HabitRow montada
    const guardarLinha = (id, linha) => {
      if (linha) linhas.set(id, linha);
      else linhas.delete(id);
    };

    // Hábito que deixou de ser esperado na virada do dia, mas tem preenchimento em andamento.
    function manterPreenchidos(novo, anterior) {
      if (!anterior) return novo;
      const presentes = new Set(['esperados', 'livres', 'perder']
        .flatMap((grupo) => novo[grupo].map(({ habito }) => habito.id)));
      const sobras = anterior.esperados
        .filter(({ habito }) => !presentes.has(habito.id) && linhas.get(habito.id)?.preenchendo())
        .map(({ habito }) => ({ habito, registros: [], valor_do_dia: null }));
      return { ...novo, esperados: [...novo.esperados, ...sobras] };
    }

    // true se a tela passou a mostrar o que o servidor tem agora.
    async function ler() {
      consulta += 1;
      const minha = consulta;
      let resposta;
      try {
        resposta = await api('GET', `/api/today?date=${dataLocal()}`);
      } catch (falha) {
        if (minha === consulta) erro.value = mensagemDe(falha);
        return false;
      }
      if (minha !== consulta) return false; // resposta atrasada
      if (dia.value && dia.value.data !== resposta.data) visitadas.clear();
      for (const [id, { tarefa }] of visitadas) {
        if (tarefa.status === 'aberta') visitadas.delete(id);
      }
      dia.value = manterPreenchidos(resposta, dia.value);
      erro.value = null;
      lerNomes(['esperados', 'livres', 'perder']
        .flatMap((grupo) => resposta[grupo].map(({ habito }) => habito)));
      return true;
    }

    async function gravado(texto) {
      aviso.value = '';
      if (await ler()) aviso.value = texto;
    }

    // Outra aba mudou os dados: explicar e mostrar o estado atual.
    async function reler(texto) {
      aviso.value = '';
      await ler();
      aviso.value = texto ?? '';
    }

    /* ------------------------------- virada do dia ------------------------------- */

    onBeforeUnmount(observarDia(() => {
      if (dia.value && dia.value.data !== dataLocal()) ler();
    }));

    /* ----------------------------------- tarefas ---------------------------------- */

    // Itens mudados nesta visita, por id: /api/today só devolve tarefas abertas.
    const visitadas = reactive(new Map());
    const enviandoTarefas = reactive(new Set()); // ids
    const erroTarefa = ref(null); // {id, texto}

    const tarefas = computed(() => {
      const itens = new Map(dia.value.tarefas.map((item) => [item.tarefa.id, item]));
      for (const [id, item] of visitadas) itens.set(id, item);
      return [...itens.values()].sort((a, b) =>
        (ordemDaTarefa(a) < ordemDaTarefa(b) ? -1 : 1));
    });

    async function alternarTarefa(item) {
      const { id, titulo, projeto_id, data_prevista, status } = item.tarefa;
      if (enviandoTarefas.has(id)) return;
      const novo = status === 'concluida' ? 'aberta' : 'concluida';
      enviandoTarefas.add(id);
      erroTarefa.value = null;
      try {
        const { tarefa } = await api('PUT', `/api/tasks/${id}`, {
          titulo, projeto_id, data_prevista, status: novo, data_evento: dia.value.data,
        });
        visitadas.set(id, { ...item, tarefa });
        await Promise.all([
          gravado(t(novo === 'aberta' ? 'hoje.tarefa_reaberta' : 'hoje.tarefa_concluida',
            { tarefa: titulo })),
          pausa(),
        ]);
      } catch (falha) {
        if (desatualizado(falha)) {
          visitadas.delete(id);
          await reler(mensagemDe(falha));
        } else {
          erroTarefa.value = { id, texto: mensagemDe(falha) };
        }
      } finally {
        enviandoTarefas.delete(id);
      }
    }

    /* ----------------------------------- seções ----------------------------------- */

    const secoes = computed(() => areasVisiveis()
      .flatMap((area) => GRUPOS_DA_AREA[area] ?? (area === 'tarefas' ? ['tarefas'] : []))
      .map((id) => ({ id, itens: id === 'tarefas' ? tarefas.value : dia.value[id] }))
      .filter(({ itens }) => itens.length > 0));

    // Mesma conta da faixa superior: hábitos esperados com registro. As tarefas ficam de fora porque
    // /api/today só devolve as abertas, e o total encolheria a cada conclusão.
    const contagem = computed(() => {
      const { esperados } = dia.value;
      if (esperados.length === 0 || !areasVisiveis().includes('habitos_criar')) return null;
      return `${esperados.filter(({ registros }) => registros.length > 0).length}/${esperados.length}`;
    });

    const comHabitos = destino('habitos', sessao) === 'habitos';

    /* --------------------------------- outra data --------------------------------- */

    // null com o painel fechado; `habitos` é null enquanto a lista não chega.
    const outra = ref(null);
    const entradaOutra = ref(null);
    const escolhido = computed(() =>
      outra.value.habitos?.find(({ id }) => id === outra.value.habitoId) ?? null);
    const medidaOutra = computed(() => medidaDe(escolhido.value?.tipo_medida));

    async function carregarHabitos() {
      const painel = outra.value;
      painel.falha = null;
      try {
        const { habitos } = await api('GET', '/api/habits');
        painel.habitos = habitos.filter(({ arquivado }) => !arquivado);
        await nextTick();
        raiz.value?.querySelector('#outra-habito')?.focus();
      } catch (falha) {
        painel.falha = mensagemDe(falha);
      }
    }

    function alternarOutra() {
      if (outra.value) {
        outra.value = null;
        return;
      }
      outra.value = {
        habitos: null, habitoId: '', data: '', falha: null, erro: null, erroData: null,
        aviso: '', enviando: false,
      };
      carregarHabitos();
    }

    async function registrarOutra(valor) {
      const painel = outra.value;
      if (painel.enviando) return;
      painel.erro = null;
      painel.erroData = null;
      painel.aviso = '';
      const { data } = painel;
      if (!dataValida(data) || data > dataLocal()) {
        painel.erroData = t('hoje.outra_data_invalida');
        raiz.value?.querySelector('#outra-data')?.focus();
        return;
      }
      const { id, nome } = escolhido.value;
      painel.enviando = true;
      try {
        await api('POST', `/api/habits/${id}/entries`, { data, valor });
        entradaOutra.value?.limpar();
        // Confirmado no próprio painel: o aviso da tela pode estar fora da vista.
        painel.aviso = t('hoje.outra_data_registrado', { habito: nome, data: formatarData(data) });
        await Promise.all([
          gravado(''),
          pausa(),
        ]);
      } catch (falha) {
        painel.erro = mensagemDe(falha);
        if (desatualizado(falha)) await Promise.all([carregarHabitos(), ler()]);
      } finally {
        painel.enviando = false;
      }
    }

    ler();

    return {
      alternarOutra, alternarTarefa, atraso, atrasoCurto, aviso, carregarHabitos, comHabitos, contagem,
      dataLocal, dia, entradaOutra, enviandoTarefas, erro, erroTarefa, escolhido, formatarDataPlaca, gravado,
      guardarLinha, ler, medidaOutra, nomeDoProjeto, outra, raiz, registrarOutra, reler, secoes,
      SINAIS, t,
    };
  },
  template: `
    <div ref="raiz">
      <h1 tabindex="-1">{{ t('ui.hoje') }}</h1>
      <template v-if="erro">
        <p class="mensagem" role="alert">
          <template v-if="dia">{{ t('hoje.desatualizada') }} </template>{{ erro }}
        </p>
        <div class="acoes">
          <button type="button" @click="ler">{{ t('ui.tentar_novamente') }}</button>
        </div>
      </template>
      <p v-if="!dia && !erro" role="status">{{ t('ui.carregando') }}</p>
      <template v-if="dia">
        <div class="cabeca-dia">
          <div class="chanfro placa">
            <p class="chanfro-corpo">
              <time :datetime="dia.data">{{ formatarDataPlaca(dia.data) }}</time>
              <span v-if="contagem" class="placa-contagem" :title="t('hoje.esperados')">
                {{ contagem }}
              </span>
            </p>
          </div>
          <p class="apoio aviso" role="status">{{ aviso }}</p>
        </div>

        <template v-if="secoes.length === 0">
          <p class="vazio">{{ t('hoje.vazio') }}</p>
          <p v-if="comHabitos"><a href="#/habitos">{{ t('hoje.criar_habito') }}</a></p>
        </template>
        <details v-for="secao in secoes" :key="secao.id" open>
          <summary class="trilho">
            <span class="sinal" aria-hidden="true">{{ SINAIS[secao.id] }}</span>
            <h2>{{ t('hoje.' + secao.id) }}</h2>
            <span class="contagem">{{ secao.itens.length }}</span>
          </summary>
          <ul v-if="secao.id === 'tarefas'" class="plaquetas">
            <li v-for="item in secao.itens" :key="item.tarefa.id" class="plaqueta"
              :class="{ feita: item.tarefa.status === 'concluida' }">
              <div class="plaqueta-corpo">
                <AreaEmblem area="tarefas" :marcado="item.tarefa.status === 'concluida'"></AreaEmblem>
                <div class="plaqueta-cima">
                  <span class="nome">{{ item.tarefa.titulo }}</span>
                  <span v-if="item.projeto_nome" class="etiqueta">{{ item.projeto_nome }}</span>
                  <span v-if="item.dias_atraso > 0" class="etiqueta" role="img"
                    :title="atraso(item.dias_atraso)" :aria-label="atraso(item.dias_atraso)">
                    {{ atrasoCurto(item.dias_atraso) }}
                  </span>
                </div>
                <div class="plaqueta-baixo">
                  <p class="estado">
                    {{ t(item.tarefa.status === 'concluida' ? 'hoje.concluida' : 'hoje.pendente') }}
                  </p>
                  <div class="linha-controles">
                    <button type="button" :aria-disabled="enviandoTarefas.has(item.tarefa.id)"
                      :class="{ discreto: item.tarefa.status === 'concluida' }"
                      :aria-label="t(item.tarefa.status === 'concluida' ? 'hoje.desfazer' : 'hoje.concluir') + ': ' + item.tarefa.titulo"
                      @click="alternarTarefa(item)">
                      {{ t(item.tarefa.status === 'concluida' ? 'hoje.desfazer' : 'hoje.concluir') }}
                    </button>
                  </div>
                </div>
                <p v-if="erroTarefa?.id === item.tarefa.id" class="mensagem" role="alert">
                  {{ erroTarefa.texto }}
                </p>
              </div>
            </li>
          </ul>
          <ul v-else class="plaquetas">
            <HabitRow v-for="item in secao.itens" :key="item.habito.id" :item="item"
              :esperado="secao.id === 'esperados'" :projeto="nomeDoProjeto(item.habito)"
              :data="dia.data"
              :ref="(linha) => guardarLinha(item.habito.id, linha)"
              @gravado="gravado" @desatualizado="reler"></HabitRow>
          </ul>
        </details>

        <div class="caixa gaveta" :class="{ aberta: outra }">
          <button type="button" class="caixa-topo" :aria-expanded="outra !== null"
            @click="alternarOutra">{{ t('hoje.outra_data') }}</button>
          <section v-if="outra" class="caixa-corpo" :aria-label="t('hoje.outra_data')">
            <template v-if="outra.falha">
              <p class="mensagem" role="alert">{{ outra.falha }}</p>
              <button type="button" @click="carregarHabitos">{{ t('ui.tentar_novamente') }}</button>
            </template>
            <p v-else-if="!outra.habitos" role="status">{{ t('ui.carregando') }}</p>
            <p v-else-if="outra.habitos.length === 0" class="vazio">{{ t('habito.nenhum') }}</p>
            <template v-else>
              <div class="em-linha grupo">
                <div class="campo largo">
                  <label for="outra-habito">{{ t('hoje.outra_data_habito') }}</label>
                  <SelectBox>
                    <select id="outra-habito" v-model="outra.habitoId">
                      <option value="" disabled>{{ t('hoje.outra_data_escolher') }}</option>
                      <option v-for="opcao in outra.habitos" :key="opcao.id" :value="opcao.id">
                        {{ opcao.nome }}
                      </option>
                    </select>
                  </SelectBox>
                </div>
                <div class="campo">
                  <label for="outra-data">{{ t('hoje.outra_data_data') }}</label>
                  <input id="outra-data" v-model="outra.data" type="date" class="numero"
                    :max="dataLocal()" :aria-invalid="outra.erroData !== null"
                    :aria-describedby="outra.erroData ? 'erro-outra-data' : null">
                </div>
              </div>
              <p v-if="outra.erroData" id="erro-outra-data" class="mensagem" role="alert">
                {{ outra.erroData }}
              </p>
              <template v-if="escolhido">
                <component v-if="medidaOutra" :is="medidaOutra.Entrada" :key="escolhido.id"
                  ref="entradaOutra" :habito="escolhido" :enviando="outra.enviando"
                  :rotulo="escolhido.nome" @confirmar="registrarOutra"></component>
                <p v-else class="apoio">{{ t('medida.desconhecida') }}</p>
              </template>
              <p v-if="outra.erro" class="mensagem" role="alert">{{ outra.erro }}</p>
              <p class="apoio aviso" role="status">{{ outra.aviso }}</p>
            </template>
          </section>
        </div>
      </template>
    </div>
  `,
};
