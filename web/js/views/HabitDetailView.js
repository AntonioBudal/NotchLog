// HabitDetailView.js — página de um hábito: dados, registro com data, edição e histórico.
// O histórico é uma das visualizações de visualizations/index.js; a página só conhece a tabela.
// Qualquer gravação muda `versao`, e a visualização aberta relê os dados sem perder o período.
import {
  computed, nextTick, onBeforeUnmount, ref,
} from '/vendor/vue.esm-browser.prod.js';
import {
  api, atualizarConfig, conteudo, desatualizado, mensagemDe, pausa, sessao, t,
} from '../api.js';
import ErrorBoundary from '../components/ErrorBoundary.js';
import HabitForm from '../components/HabitForm.js';
import { dataLocal, dataValida, observarDia } from '../dates.js';
import { areaDe, textoFrequencia, textoMeta } from '../habits.js';
import { medidaDe } from '../measures/index.js';
import { compativeis, inicial } from '../visualizations/index.js';

export default {
  components: { ErrorBoundary, HabitForm },
  props: { id: { type: String, required: true } },
  setup(props) {
    const raiz = ref(null);
    const dados = ref(null); // o hábito
    const falha = ref(null); // {texto, inexistente}
    const painel = ref(null); // null, 'registrar' ou 'editar'
    const aviso = ref('');
    const versao = ref(0);
    const hoje = ref(dataLocal());
    onBeforeUnmount(observarDia(() => { hoje.value = dataLocal(); }));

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

    const focar = async (seletor) => {
      await nextTick();
      raiz.value?.querySelector(seletor)?.focus();
    };

    /* -------------------------------- visualização --------------------------------- */

    const atual = ref(null); // id
    const opcoes = computed(() => (medida.value ? compativeis(medida.value.nome) : []));
    const aberta = computed(() => opcoes.value.find(({ id }) => id === atual.value) ?? null);

    // A escolha vale enquanto atender o tipo de medida, que a edição pode mudar.
    function mostrar(habito) {
      dados.value = habito;
      if (!aberta.value) atual.value = inicial(habito, sessao.config);
    }

    async function ler() {
      falha.value = null;
      try {
        mostrar((await api('GET', `/api/habits/${props.id}`)).habito);
      } catch (motivo) {
        falha.value = { texto: mensagemDe(motivo), inexistente: motivo.status === 404 };
      }
    }

    // Reler e avisar. O aviso é esvaziado antes, para que um texto repetido seja anunciado.
    async function gravado(texto) {
      aviso.value = '';
      versao.value += 1;
      await nextTick();
      aviso.value = texto ?? '';
    }

    /* ---------------------------------- preferida ---------------------------------- */

    const salvando = ref(false);
    const erroPreferida = ref(null);
    const podePreferir = computed(() => sessao.config !== null && aberta.value !== null
      && atual.value !== inicial(dados.value, sessao.config)
      && (conteudo.visualizacoes[areaDe(dados.value.direcao)] ?? []).includes(atual.value));

    function escolher(id) {
      atual.value = id;
      erroPreferida.value = null;
    }

    // Parte da configuração do servidor: outra aba pode ter mudado tema ou áreas.
    async function preferir() {
      if (salvando.value) return;
      salvando.value = true;
      erroPreferida.value = null;
      aviso.value = '';
      const { id, label } = aberta.value;
      try {
        const { areas, tema, visualizacoes_habitos: habitos } = await api('GET', '/api/config');
        atualizarConfig(await api('PUT', '/api/config', {
          areas, tema, visualizacoes_habitos: { ...habitos, [props.id]: id },
        }));
        aviso.value = t('historico.preferida_salva', { visualizacao: t(label) });
        await focar('.alternador [aria-pressed="true"]');
      } catch (motivo) {
        erroPreferida.value = mensagemDe(motivo);
      } finally {
        salvando.value = false;
      }
    }

    /* ----------------------------------- edição ------------------------------------ */

    function editar() {
      aviso.value = '';
      painel.value = 'editar';
    }

    async function fechar() {
      painel.value = null;
      await focar('#habito-editar');
    }

    async function salvo(habito) {
      mostrar(habito);
      gravado(t('habito.salvo', { habito: habito.nome }));
      await fechar();
    }

    /* ---------------------------------- registro ----------------------------------- */

    const entrada = ref(null);
    const data = ref('');
    const erroData = ref(null);
    const erroRegistro = ref(null);
    const enviando = ref(false);

    function alternarRegistro() {
      if (painel.value === 'registrar') {
        painel.value = null;
        return;
      }
      aviso.value = '';
      data.value = hoje.value;
      erroData.value = null;
      erroRegistro.value = null;
      painel.value = 'registrar';
      focar('#registro-data');
    }

    async function registrar(valor) {
      if (enviando.value) return;
      erroData.value = null;
      erroRegistro.value = null;
      aviso.value = '';
      const dia = data.value;
      if (!dataValida(dia) || dia > dataLocal()) {
        erroData.value = t('hoje.outra_data_invalida');
        focar('#registro-data');
        return;
      }
      enviando.value = true;
      try {
        await api('POST', `/api/habits/${props.id}/entries`, { data: dia, valor });
        entrada.value?.limpar();
        await Promise.all([
          gravado(t('hoje.outra_data_registrado', { habito: dados.value.nome, data: dia })),
          pausa(),
        ]);
        // A sessão de `estruturado` se fecha ao limpar e leva o foco consigo.
        if (document.activeElement === document.body) await focar('.registro button');
      } catch (motivo) {
        erroRegistro.value = mensagemDe(motivo);
        if (desatualizado(motivo)) {
          await ler();
          if (dados.value.arquivado) {
            painel.value = null;
            aviso.value = mensagemDe(motivo);
          }
        }
      } finally {
        enviando.value = false;
      }
    }

    ler();

    return {
      aberta, alternarRegistro, atual, aviso, dados, data, editar, entrada, enviando, erroData,
      erroPreferida, erroRegistro, escolher, falha, fechar, gravado, hoje, itens, ler, medida,
      opcoes, painel, podePreferir, preferir, raiz, registrar, salvando, salvo, t, versao,
    };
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
        <div v-if="opcoes.length > 1" class="subtopo">
          <div class="alternador" role="group" :aria-label="t('ui.visualizacao')">
            <button v-for="opcao in opcoes" :key="opcao.id" type="button"
              :aria-pressed="opcao.id === atual" @click="escolher(opcao.id)">
              {{ t(opcao.label) }}
            </button>
          </div>
          <button v-if="podePreferir" type="button" class="discreto" :aria-disabled="salvando"
            @click="preferir">{{ t('historico.salvar_preferida') }}</button>
        </div>
        <p v-if="erroPreferida" class="mensagem" role="alert">{{ erroPreferida }}</p>
        <dl class="dados">
          <div v-for="[rotulo, texto] in itens" :key="rotulo">
            <dt>{{ t(rotulo) }}</dt><dd class="numero">{{ texto }}</dd>
          </div>
        </dl>
        <div v-if="medida && !dados.arquivado && painel !== 'editar'" class="caixa"
          :class="{ aberta: painel === 'registrar' }">
          <button type="button" class="caixa-topo" :aria-expanded="painel === 'registrar'"
            @click="alternarRegistro">{{ t('medida.registrar') }}</button>
          <section v-if="painel === 'registrar'" class="caixa-corpo"
            :aria-label="t('medida.registrar')">
            <div class="em-linha grupo">
              <div class="campo curto">
                <label for="registro-data">{{ t('historico.data') }}</label>
                <input id="registro-data" v-model="data" type="date" class="numero" :max="hoje"
                  :aria-invalid="erroData !== null"
                  :aria-describedby="erroData ? 'erro-registro-data' : null">
              </div>
            </div>
            <p v-if="erroData" id="erro-registro-data" class="mensagem" role="alert">
              {{ erroData }}
            </p>
            <div class="registro">
              <component :is="medida.Entrada" ref="entrada" :habito="dados" :enviando="enviando"
                :rotulo="dados.nome" @confirmar="registrar"></component>
            </div>
            <p v-if="erroRegistro" class="mensagem" role="alert">{{ erroRegistro }}</p>
          </section>
        </div>
        <div v-if="medida" class="caixa" :class="{ aberta: painel === 'editar' }">
          <button id="habito-editar" type="button" class="caixa-topo"
            :aria-expanded="painel === 'editar'"
            @click="painel === 'editar' ? $refs.formulario.cancelar() : editar()">
            {{ t('habito.editar') }}
          </button>
          <div v-if="painel === 'editar'" class="caixa-corpo">
            <HabitForm ref="formulario" :habito="dados" @salvo="salvo" @cancelar="fechar"></HabitForm>
          </div>
        </div>
        <p class="apoio aviso" role="status">{{ aviso }}</p>
        <section class="historico">
          <h2>{{ t('habito.historico') }}</h2>
          <p v-if="!aberta">{{ t('medida.desconhecida') }}</p>
          <template v-else>
            <ErrorBoundary :key="atual + ' ' + dados.tipo_medida">
              <component :is="aberta.component" :habito="dados" :hoje="hoje" :versao="versao"
                @gravado="gravado" @desatualizado="gravado"></component>
            </ErrorBoundary>
          </template>
        </section>
      </template>
    </div>
  `,
};
