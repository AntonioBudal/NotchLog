// TaskList.js — tarefas de um lugar: um projeto ou, com projetoId null, as avulsas.
// Uma leitura traz todos os status; o filtro é local. Toda mudança parte da tarefa como está no
// servidor agora, com só os campos mexidos, e é seguida de nova leitura.
import {
  computed, nextTick, reactive, ref, shallowRef,
} from '/vendor/vue.esm-browser.prod.js';
import {
  api, desatualizado, mensagemDe, pausa, t,
} from '../api.js';
import { dataLocal, dataValida, diasEntre } from '../dates.js';
import { areasVisiveis } from '../habits.js';
import { atraso, opcoesDeProjeto } from '../projects.js';
import ConfirmDialog from './ConfirmDialog.js';
import SelectBox from './SelectBox.js';
import StatusIcon from './StatusIcon.js';
import StatusTabs from './StatusTabs.js';

const FILTROS = ['aberta', 'concluida', 'descartada'];
const TITULO_MAX = 200;
const NOVA = 'nova'; // no lugar do id, enquanto a criação é enviada
const SEM_DATA = '9999-99-99'; // depois de qualquer data

export default {
  components: { ConfirmDialog, SelectBox, StatusIcon, StatusTabs },
  props: {
    projetoId: { type: String, default: null },
    hoje: { type: String, required: true },
  },
  emits: ['mudou'],
  setup(props, { emit }) {
    const raiz = ref(null);
    const aviso = ref('');

    const focar = async (seletor) => {
      await nextTick();
      raiz.value?.querySelector(seletor)?.focus();
    };

    /* ----------------------------------- leitura ----------------------------------- */

    const caminho = props.projetoId === null
      ? '/api/tasks?unassigned=1' : `/api/tasks?project_id=${props.projetoId}`;
    const tarefas = shallowRef(null);
    const erro = ref(null);
    let consulta = 0;

    async function ler() {
      consulta += 1;
      const minha = consulta;
      try {
        const resposta = await api('GET', caminho);
        if (minha !== consulta) return; // resposta atrasada
        tarefas.value = resposta.tarefas;
        erro.value = null;
      } catch (falha) {
        if (minha === consulta) erro.value = mensagemDe(falha);
      }
    }

    /* ------------------------------------ filtro ----------------------------------- */

    const filtro = ref('aberta');
    const abas = FILTROS.map((id) => ({ id, texto: t(`tarefa.filtro_${id}`) }));
    // Concluídas e reabertas aqui: ficam à vista, com a ação inversa, até o filtro mudar.
    const visitadas = reactive(new Set());

    const visiveis = computed(() => {
      const lista = tarefas.value
        .filter(({ id, status }) => status === filtro.value || visitadas.has(id));
      if (filtro.value !== 'aberta') return lista;
      const ordem = ({ data_prevista: data }) => data ?? SEM_DATA;
      return lista.sort((a, b) => { // estável: o empate fica na ordem de criação
        if (ordem(a) === ordem(b)) return 0;
        return ordem(a) < ordem(b) ? -1 : 1;
      });
    });

    function filtrar(novo) {
      filtro.value = novo;
      visitadas.clear();
      aberto.value = null;
      erroLinha.value = null;
      aviso.value = '';
    }

    const diasDeAtraso = ({ data_prevista: data, status }) =>
      (data && status === 'aberta' ? diasEntre(data, props.hoje) : 0);

    /* ----------------------------------- gravação ---------------------------------- */

    const enviando = reactive(new Set()); // ids, ou NOVA
    const erroLinha = ref(null); // {id, texto}: concluir ou reabrir falhou

    // Relê a lista e o gráfico. O aviso vem depois, para que um texto repetido seja anunciado.
    async function reler(texto) {
      emit('mudou');
      await ler();
      aviso.value = texto;
    }

    // A tarefa mudou em outra aba ou aparelho: explicar e mostrar o estado atual.
    async function desistir(id, texto) {
      const estavaAberta = aberto.value?.id === id;
      if (estavaAberta) aberto.value = null;
      await reler(texto);
      if (estavaAberta || document.activeElement === document.body) await focar('h2');
    }

    // aoGravar(tarefa) atualiza a tela e devolve o texto do aviso; aoFalhar(falha) mostra a recusa.
    async function alterar(id, mudancas, { aoGravar, aoFalhar }) {
      if (enviando.has(id)) return;
      enviando.add(id);
      erroLinha.value = null;
      aviso.value = '';
      try {
        const atual = (await api('GET', caminho)).tarefas.find((tarefa) => tarefa.id === id);
        if (!atual || (mudancas.status === 'concluida' && atual.status === 'descartada')) {
          await desistir(id, t('tarefa.mudou_fora'));
          return;
        }
        const { titulo, projeto_id, data_prevista, status } = atual;
        const { tarefa } = await api('PUT', `/api/tasks/${id}`, {
          titulo, projeto_id, data_prevista, status, ...mudancas, data_evento: dataLocal(),
        });
        // Vale já, mesmo que a releitura falhe.
        tarefas.value = tarefa.projeto_id === props.projetoId
          ? tarefas.value.map((cada) => (cada.id === id ? tarefa : cada))
          : tarefas.value.filter((cada) => cada.id !== id);
        await Promise.all([reler(aoGravar(tarefa)), pausa()]);
      } catch (falha) {
        if (desatualizado(falha)) await desistir(id, mensagemDe(falha));
        else aoFalhar(falha);
      } finally {
        enviando.delete(id);
      }
    }

    // "Data inválida" não explicaria a recusa por haver uma mudança feita em um fuso à frente.
    const textoDaFalha = (falha) => (falha.codigo === 'invalid_date' && falha.campo === 'data_evento'
      ? t('erro.data_evento') : mensagemDe(falha));

    function alternar({ id, status, titulo }) {
      const concluir = status === 'aberta';
      return alterar(id, { status: concluir ? 'concluida' : 'aberta' }, {
        aoGravar() {
          visitadas.add(id);
          return t(concluir ? 'tarefa.foi_concluida' : 'tarefa.foi_reaberta', { tarefa: titulo });
        },
        aoFalhar(falha) { erroLinha.value = { id, texto: textoDaFalha(falha) }; },
      });
    }

    /* ----------------------------------- criação ----------------------------------- */

    const novo = reactive({ titulo: '', data_prevista: '' });
    const erroNovo = ref(null); // {campo, texto}

    // {titulo, data_prevista} prontos para envio ou {erro}. Só o elemento sabe se há uma data pela
    // metade: o valor dele é vazio nesse caso.
    function lerCampos(rascunho, campoData) {
      const titulo = rascunho.titulo.trim();
      if (!titulo || [...titulo].length > TITULO_MAX) {
        return { erro: { campo: 'titulo', texto: t('erro.titulo') } };
      }
      const data = rascunho.data_prevista;
      if (campoData.validity.badInput || (data && !dataValida(data))) {
        return { erro: { campo: 'data_prevista', texto: t('erro.data') } };
      }
      return { titulo, data_prevista: data || null };
    }

    function mostrarErroNovo(problema) {
      erroNovo.value = problema;
      return focar('.nova [aria-invalid="true"]');
    }

    async function criar() {
      if (enviando.has(NOVA)) return;
      const { erro: invalido, ...campos } = lerCampos(novo, raiz.value.querySelector('#nova-data'));
      if (invalido) {
        await mostrarErroNovo(invalido);
        return;
      }
      enviando.add(NOVA);
      erroNovo.value = null;
      aviso.value = '';
      try {
        const { tarefa } = await api('POST', '/api/tasks', {
          ...campos, projeto_id: props.projetoId, data_evento: dataLocal(),
        });
        tarefas.value = [...tarefas.value, tarefa];
        novo.titulo = '';
        novo.data_prevista = '';
        await focar('#nova-titulo');
        await Promise.all([reler(t('tarefa.criada', { tarefa: tarefa.titulo })), pausa()]);
      } catch (falha) {
        await mostrarErroNovo({ campo: falha.campo, texto: textoDaFalha(falha) });
      } finally {
        enviando.delete(NOVA);
      }
    }

    /* ------------------------------ edição e descarte ------------------------------ */

    // {id, modo: 'editar' ou 'descartar', erro: {campo, texto}}; na edição, também inicial, titulo,
    // data_prevista, projeto_id, projetos e falhaProjetos. Um por vez.
    const aberto = ref(null);

    // Com uma área oculta, o que é dela não é oferecido, salvo o lugar atual da tarefa.
    const lugares = computed(() => {
      const areas = areasVisiveis();
      return [
        { id: null, area: 'tarefas', texto: t('tarefa.avulsas') },
        ...opcoesDeProjeto(aberto.value.projetos).map((opcao) => ({ ...opcao, area: 'projetos' })),
      ].filter(({ area, id }) => id === props.projetoId || areas.includes(area));
    });

    async function lerProjetos(painel) {
      if (!areasVisiveis().includes('projetos')) return;
      painel.falhaProjetos = false;
      try {
        painel.projetos = (await api('GET', '/api/projects')).projetos;
      } catch {
        painel.falhaProjetos = true;
      }
    }

    function abrir(tarefa, modo) {
      if (aberto.value && enviando.has(aberto.value.id)) return;
      const { id, titulo, projeto_id } = tarefa;
      const inicial = { titulo, data_prevista: tarefa.data_prevista ?? '', projeto_id };
      erroLinha.value = null;
      aviso.value = '';
      aberto.value = {
        id, modo, inicial, ...inicial, projetos: [], falhaProjetos: false, erro: null,
      };
      if (modo === 'editar') lerProjetos(aberto.value);
      focar(modo === 'editar' ? '#tarefa-titulo' : '.confirmacao .cancelar');
    }

    // Com o filtro trocado durante o envio, o painel desta tarefa já não existe: o foco fica.
    async function fechar(id, seletor) {
      if (aberto.value?.id !== id) return;
      aberto.value = null;
      await focar(seletor);
    }

    function cancelar() {
      const { id, modo } = aberto.value;
      if (!enviando.has(id)) fechar(id, `#${modo}-${id}`);
    }

    async function mostrarErroAberto(id, problema) {
      if (aberto.value?.id !== id) {
        aviso.value = problema.texto;
        return;
      }
      aberto.value.erro = problema;
      await focar('.edicao [aria-invalid="true"]');
    }

    async function salvar() {
      const { id, inicial, projeto_id } = aberto.value;
      if (enviando.has(id)) return;
      const { erro: invalido, ...lidos } = lerCampos(
        aberto.value, raiz.value.querySelector('#tarefa-data'));
      if (invalido) {
        await mostrarErroAberto(id, invalido);
        return;
      }
      const campos = { ...lidos, projeto_id };
      const mudancas = Object.fromEntries(Object.entries(campos)
        .filter(([campo, valor]) => (valor ?? '') !== (inicial[campo] ?? '')));
      if (Object.keys(mudancas).length === 0) {
        await fechar(id, `#editar-${id}`);
        return;
      }
      const lugar = lugares.value.find((opcao) => opcao.id === projeto_id)?.texto;
      aberto.value.erro = null;
      await alterar(id, mudancas, {
        aoGravar(tarefa) {
          const saiu = tarefa.projeto_id !== props.projetoId;
          fechar(id, saiu ? 'h2' : `#editar-${id}`);
          return saiu ? t('tarefa.movida', { lugar }) : t('tarefa.salva', { tarefa: tarefa.titulo });
        },
        aoFalhar(falha) {
          mostrarErroAberto(id, { campo: falha.campo, texto: textoDaFalha(falha) });
        },
      });
    }

    function descartar({ id, titulo }) {
      aberto.value.erro = null;
      return alterar(id, { status: 'descartada' }, {
        aoGravar() {
          visitadas.delete(id);
          fechar(id, 'h2');
          return t('tarefa.foi_descartada', { tarefa: titulo });
        },
        aoFalhar(falha) { mostrarErroAberto(id, { campo: null, texto: textoDaFalha(falha) }); },
      });
    }

    ler();

    return {
      aberto, abas, abrir, alternar, atraso, aviso, cancelar, criar, descartar, diasDeAtraso, enviando,
      erro, erroLinha, erroNovo, filtrar, filtro, ler, lugares, NOVA, novo, raiz, salvar,
      t, tarefas, TITULO_MAX, visiveis,
    };
  },
  template: `
    <section ref="raiz">
      <h2 tabindex="-1">{{ t(projetoId === null ? 'tarefa.avulsas' : 'area.tarefas') }}</h2>
      <template v-if="erro">
        <p class="mensagem" role="alert">
          <template v-if="tarefas">{{ t('hoje.desatualizada') }} </template>{{ erro }}
        </p>
        <div class="acoes">
          <button type="button" @click="ler">{{ t('ui.tentar_novamente') }}</button>
        </div>
      </template>
      <p v-if="!tarefas && !erro" role="status">{{ t('ui.carregando') }}</p>
      <template v-if="tarefas">
        <StatusTabs :rotulo="t('tarefa.situacao')" :opcoes="abas" :atual="filtro"
          @escolher="filtrar"></StatusTabs>
        <form class="em-linha grupo nova" novalidate :aria-label="t('tarefa.nova')"
          @submit.prevent="criar" @input="erroNovo = null">
          <div class="campo largo">
            <label for="nova-titulo">{{ t('tarefa.nova') }}</label>
            <input id="nova-titulo" v-model="novo.titulo" type="text" autocomplete="off"
              :maxlength="TITULO_MAX" :aria-invalid="erroNovo?.campo === 'titulo'"
              :aria-describedby="erroNovo ? 'erro-nova' : null">
          </div>
          <div class="campo">
            <label for="nova-data">{{ t('tarefa.data_opcional') }}</label>
            <input id="nova-data" v-model="novo.data_prevista" type="date" class="numero"
              :aria-invalid="erroNovo?.campo === 'data_prevista'"
              :aria-describedby="erroNovo ? 'erro-nova' : null">
          </div>
          <button type="submit" class="principal" :aria-disabled="enviando.has(NOVA)">
            {{ t('tarefa.acrescentar') }}
          </button>
          <p v-if="erroNovo" id="erro-nova" class="mensagem" role="alert">{{ erroNovo.texto }}</p>
        </form>
        <p class="apoio aviso" role="status">{{ aviso }}</p>
        <p v-if="visiveis.length === 0" class="vazio">{{ t('tarefa.nenhuma_' + filtro) }}</p>
        <ul v-else class="linhas tarefas">
          <li v-for="cada in visiveis" :key="cada.id" class="linha">
            <form v-if="aberto?.id === cada.id && aberto.modo === 'editar'" class="edicao" novalidate
              :aria-label="t('tarefa.editar') + ': ' + cada.titulo" @submit.prevent="salvar"
              @input="aberto.erro = null" @keydown.esc.prevent="cancelar">
              <div class="campo">
                <label for="tarefa-titulo">{{ t('tarefa.titulo') }}</label>
                <input id="tarefa-titulo" v-model="aberto.titulo" type="text" autocomplete="off"
                  :maxlength="TITULO_MAX" :aria-invalid="aberto.erro?.campo === 'titulo'"
                  :aria-describedby="aberto.erro ? 'erro-tarefa' : null">
              </div>
              <div class="em-linha grupo">
                <div class="campo">
                  <label for="tarefa-data">{{ t('tarefa.data_opcional') }}</label>
                  <input id="tarefa-data" v-model="aberto.data_prevista" type="date" class="numero"
                    :aria-invalid="aberto.erro?.campo === 'data_prevista'"
                    :aria-describedby="aberto.erro ? 'erro-tarefa' : null">
                </div>
                <div v-if="lugares.length > 1" class="campo largo">
                  <label for="tarefa-lugar">{{ t('tarefa.lugar') }}</label>
                  <SelectBox>
                    <select id="tarefa-lugar" v-model="aberto.projeto_id"
                      :aria-invalid="aberto.erro?.campo === 'projeto_id'"
                      :aria-describedby="aberto.erro ? 'erro-tarefa' : null">
                      <option v-for="opcao in lugares" :key="opcao.id ?? ''" :value="opcao.id">
                        {{ opcao.texto }}
                      </option>
                    </select>
                  </SelectBox>
                </div>
              </div>
              <p v-if="aberto.falhaProjetos" class="apoio" role="status">
                {{ t('projeto.lista_ilegivel') }}
              </p>
              <p v-if="aberto.erro" id="erro-tarefa" class="mensagem" role="alert">
                {{ aberto.erro.texto }}
              </p>
              <div class="acoes">
                <button type="submit" class="principal" :aria-disabled="enviando.has(cada.id)">
                  {{ t('ui.salvar') }}
                </button>
                <button type="button" class="discreto" :aria-disabled="enviando.has(cada.id)"
                  @click="cancelar">{{ t('ui.cancelar') }}</button>
              </div>
            </form>
            <template v-else>
              <div class="linha-topo">
                <StatusIcon :situacao="cada.status"></StatusIcon>
                <div class="linha-texto">
                  <span class="nome">{{ cada.titulo }}</span>
                  <span v-if="cada.data_prevista" class="apoio numero">
                    {{ t('tarefa.prevista_para', { data: cada.data_prevista }) }}
                  </span>
                  <span v-if="diasDeAtraso(cada) > 0" class="apoio numero">
                    {{ atraso(diasDeAtraso(cada)) }}
                  </span>
                  <span v-if="cada.status !== 'aberta'">{{ t('tarefa.status_' + cada.status) }}</span>
                </div>
                <div class="linha-controles">
                  <button type="button" :class="{ discreto: cada.status !== 'aberta' }"
                    :aria-disabled="enviando.has(cada.id)"
                    :aria-label="t(cada.status === 'aberta' ? 'tarefa.concluir' : 'tarefa.reabrir') + ': ' + cada.titulo"
                    @click="alternar(cada)">
                    {{ t(cada.status === 'aberta' ? 'tarefa.concluir' : 'tarefa.reabrir') }}
                  </button>
                  <template v-if="cada.status !== 'descartada'">
                    <button :id="'editar-' + cada.id" type="button" class="discreto"
                      :aria-disabled="enviando.has(cada.id)"
                      :aria-label="t('tarefa.editar') + ': ' + cada.titulo"
                      @click="abrir(cada, 'editar')">{{ t('tarefa.editar') }}</button>
                    <button :id="'descartar-' + cada.id" type="button" class="discreto"
                      :aria-disabled="enviando.has(cada.id)"
                      :aria-label="t('tarefa.descartar') + ': ' + cada.titulo"
                      @click="abrir(cada, 'descartar')">{{ t('tarefa.descartar') }}</button>
                  </template>
                </div>
              </div>
              <p v-if="erroLinha?.id === cada.id" class="mensagem" role="alert">
                {{ erroLinha.texto }}
              </p>
              <ConfirmDialog v-if="aberto?.id === cada.id" rotulo="confirmar-descarte"
                @cancelar="cancelar">
                <p id="confirmar-descarte">
                  {{ t(projetoId === null ? 'tarefa.confirmar_descarte_avulsa' : 'tarefa.confirmar_descarte', { tarefa: cada.titulo }) }}
                </p>
                <p v-if="aberto.erro" class="mensagem" role="alert">{{ aberto.erro.texto }}</p>
                <div class="acoes">
                  <button type="button" class="destrutivo" :aria-disabled="enviando.has(cada.id)"
                    @click="descartar(cada)">{{ t('tarefa.descartar') }}</button>
                  <button type="button" class="cancelar" :aria-disabled="enviando.has(cada.id)"
                    @click="cancelar">{{ t('ui.cancelar') }}</button>
                </div>
              </ConfirmDialog>
            </template>
          </li>
        </ul>
      </template>
    </section>
  `,
};
