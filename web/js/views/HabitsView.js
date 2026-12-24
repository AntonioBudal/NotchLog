// HabitsView.js — lista de hábitos por direção e, à parte, os arquivados: criar, editar, arquivar e
// reativar.
import {
  computed, nextTick, ref,
} from '/vendor/vue.esm-browser.prod.js';
import {
  api, desatualizado, mensagemDe, pausa, t,
} from '../api.js';
import HabitEmblem from '../components/HabitEmblem.js';
import HabitForm from '../components/HabitForm.js';
import { direcoesVisiveis, textoFrequencia, textoMeta } from '../habits.js';
import { medidaDe } from '../measures/index.js';
import { nomesDeProjeto } from '../projects.js';

const NOVO = 'novo';
const SINAIS = { criar: '△', perder: '▽' };

export default {
  components: { HabitEmblem, HabitForm },
  setup() {
    const raiz = ref(null);
    const habitos = ref(null);
    const falha = ref(null); // a lista não pôde ser lida
    const erro = ref(null); // {id, texto}: a ação de uma linha falhou
    const aviso = ref('');
    const arquivados = ref(false); // mostrar também o grupo dos arquivados
    const aberto = ref(null); // formulário aberto: NOVO, o id do hábito em edição ou null
    const enviando = ref(false);

    const { lerNomes, nomeDoProjeto } = nomesDeProjeto();

    function abrirLinha(habito) {
      const medida = medidaDe(habito.tipo_medida);
      const detalhes = [
        medida && t(`medida.${medida.nome}`), textoFrequencia(habito), textoMeta(habito, medida),
      ];
      return { cada: habito, conhecido: medida !== null, detalhes: detalhes.filter(Boolean) };
    }

    const ativos = (direcao) => habitos.value.filter((habito) =>
      habito.direcao === direcao && !habito.arquivado);

    const grupos = computed(() => {
      const direcoes = direcoesVisiveis();
      const lista = direcoes.map((direcao) => ({
        id: direcao, titulo: t(`area.habitos_${direcao}`), linhas: ativos(direcao).map(abrirLinha),
      }));
      if (arquivados.value) {
        lista.push({
          id: 'arquivados',
          titulo: t('habito.arquivados'),
          linhas: habitos.value.filter(({ arquivado, direcao }) =>
            arquivado && direcoes.includes(direcao)).map(abrirLinha),
        });
      }
      return lista.filter(({ linhas }) => linhas.length > 0);
    });
    const vazios = computed(() => {
      const tem = (arquivado) => grupos.value.some(({ id }) => (id === 'arquivados') === arquivado);
      return [
        !tem(false) && 'habito.nenhum', arquivados.value && !tem(true) && 'habito.nenhum_arquivado',
      ].filter(Boolean);
    });
    const resumo = computed(() => direcoesVisiveis().map((direcao) =>
      `${ativos(direcao).length} ${t(`habito.direcao_${direcao}`).toLowerCase()}`).join(' · '));

    async function ler() {
      falha.value = null;
      try {
        ({ habitos: habitos.value } = await api('GET', '/api/habits'));
        lerNomes(habitos.value);
      } catch (motivo) {
        habitos.value = null;
        falha.value = mensagemDe(motivo);
      }
    }

    async function focar(seletor) {
      await nextTick();
      raiz.value?.querySelector(seletor)?.focus();
    }

    function abrir(qual) {
      erro.value = null;
      aviso.value = '';
      aberto.value = qual;
    }

    function fechar() {
      const era = aberto.value;
      aberto.value = null;
      return focar(era === NOVO ? '#habito-novo' : `#editar-${era}`);
    }

    function trocar(habito) {
      const indice = habitos.value.findIndex(({ id }) => id === habito.id);
      if (indice < 0) habitos.value.push(habito);
      else habitos.value[indice] = habito;
      lerNomes([habito]);
    }

    async function salvo(habito) {
      trocar(habito);
      aviso.value = t('habito.salvo', { habito: habito.nome });
      await fechar();
    }

    async function arquivar(habito, arquivado) {
      if (enviando.value) return;
      enviando.value = true;
      erro.value = null;
      aviso.value = '';
      const caminho = `/api/habits/${habito.id}`;
      try {
        let resposta;
        if (arquivado) {
          resposta = await api('POST', `${caminho}/archive`);
        } else {
          // O PUT troca a definição inteira: partir da que está no servidor agora.
          const atual = await api('GET', caminho);
          resposta = await api('PUT', caminho, { ...atual.habito, arquivado: false });
        }
        trocar(resposta.habito);
        aviso.value = t(arquivado ? 'habito.foi_arquivado' : 'habito.foi_desarquivado',
          { habito: habito.nome });
        await focar('h1'); // a linha saiu da lista exibida
        await pausa();
      } catch (motivo) {
        if (desatualizado(motivo)) {
          await ler();
          aviso.value = mensagemDe(motivo);
        } else {
          erro.value = { id: habito.id, texto: mensagemDe(motivo) };
        }
      } finally {
        enviando.value = false;
      }
    }

    ler();

    return {
      aberto, abrir, arquivados, arquivar, aviso, enviando, erro, falha, fechar, grupos, habitos,
      ler, nomeDoProjeto, NOVO, raiz, resumo, salvo, SINAIS, t, vazios,
    };
  },
  template: `
    <div ref="raiz" class="classico">
      <div class="titulo">
        <h1 tabindex="-1">{{ t('ui.habitos') }}</h1>
        <HabitEmblem direcao="criar" tipo="feito" frequencia="diaria" marcado></HabitEmblem>
        <p v-if="habitos" class="resumo">{{ resumo }}</p>
      </div>
      <template v-if="falha">
        <p class="mensagem" role="alert">{{ falha }}</p>
        <div class="acoes">
          <button type="button" @click="ler">{{ t('ui.tentar_novamente') }}</button>
        </div>
      </template>
      <p v-else-if="!habitos" role="status">{{ t('ui.carregando') }}</p>
      <template v-else>
        <div v-if="aberto !== NOVO" class="subtopo">
          <label class="opcao">
            <input v-model="arquivados" type="checkbox" @change="abrir(null)">
            <span>{{ t('habito.ver_arquivados') }}</span>
          </label>
        </div>
        <div class="caixa" :class="{ aberta: aberto === NOVO }">
          <button id="habito-novo" type="button" class="caixa-topo" :aria-expanded="aberto === NOVO"
            @click="aberto === NOVO ? $refs.formulario.cancelar() : abrir(NOVO)">
            {{ t('habito.novo') }}
          </button>
          <div v-if="aberto === NOVO" class="caixa-corpo">
            <HabitForm ref="formulario" @salvo="salvo" @cancelar="fechar"></HabitForm>
          </div>
        </div>
        <p class="apoio aviso" role="status">{{ aviso }}</p>

        <p v-for="vazio in vazios" :key="vazio" class="vazio">{{ t(vazio) }}</p>
        <details v-for="grupo in grupos" :key="grupo.id" open>
          <summary class="trilho">
            <span v-if="SINAIS[grupo.id]" class="sinal" aria-hidden="true">{{ SINAIS[grupo.id] }}</span>
            <h2>{{ grupo.titulo }}</h2>
            <span class="contagem">{{ grupo.linhas.length }}</span>
          </summary>
          <ul class="slots">
            <li v-for="{ cada, conhecido, detalhes } in grupo.linhas" :key="cada.id"
              class="slot habito">
              <HabitEmblem :direcao="cada.direcao" :tipo="cada.tipo_medida"
                :frequencia="cada.frequencia?.tipo"></HabitEmblem>
              <div class="slot-centro">
                <a class="nome" :href="'#/habitos/' + cada.id">{{ cada.nome }}</a>
                <p class="apoio">{{ conhecido ? detalhes.join(' ◇ ') : t('medida.desconhecida') }}</p>
                <p v-if="nomeDoProjeto(cada)" class="ligacao">
                  <svg viewBox="0 0 24 10" aria-hidden="true"><path d="M1 0V5H14M18.5 1 22.5 5 18.5 9 14.5 5Z"></path></svg>
                  <span>{{ nomeDoProjeto(cada) }}</span>
                </p>
              </div>
              <div class="slot-controles">
                <button v-if="conhecido && aberto !== cada.id" :id="'editar-' + cada.id"
                  type="button" :aria-label="t('habito.editar') + ': ' + cada.nome"
                  @click="abrir(cada.id)">{{ t('habito.editar') }}</button>
                <button type="button" :aria-disabled="enviando"
                  :aria-label="t(cada.arquivado ? 'habito.reativar' : 'habito.arquivar') + ': ' + cada.nome"
                  @click="arquivar(cada, !cada.arquivado)">
                  {{ t(cada.arquivado ? 'habito.reativar' : 'habito.arquivar') }}
                </button>
              </div>
              <p v-if="erro?.id === cada.id" class="mensagem" role="alert">{{ erro.texto }}</p>
              <HabitForm v-if="aberto === cada.id" :habito="cada" @salvo="salvo"
                @cancelar="fechar"></HabitForm>
            </li>
          </ul>
        </details>
      </template>
    </div>
  `,
};
