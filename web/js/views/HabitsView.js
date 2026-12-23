// HabitsView.js — lista de hábitos por direção: criar, editar, arquivar e desarquivar.
import {
  computed, nextTick, ref,
} from '/vendor/vue.esm-browser.prod.js';
import {
  api, desatualizado, mensagemDe, pausa, t,
} from '../api.js';
import HabitForm from '../components/HabitForm.js';
import { direcoesVisiveis, textoFrequencia, textoMeta } from '../habits.js';
import { medidaDe } from '../measures/index.js';

const NOVO = 'novo';

export default {
  components: { HabitForm },
  setup() {
    const raiz = ref(null);
    const habitos = ref(null);
    const falha = ref(null); // a lista não pôde ser lida
    const erro = ref(null); // {id, texto}: a ação de uma linha falhou
    const aviso = ref('');
    const arquivados = ref(false);
    const aberto = ref(null); // formulário aberto: NOVO, o id do hábito em edição ou null
    const enviando = ref(false);

    const grupos = computed(() => direcoesVisiveis()
      .map((direcao) => ({
        direcao,
        linhas: habitos.value
          .filter((habito) => habito.direcao === direcao && habito.arquivado === arquivados.value)
          .map((habito) => {
            const medida = medidaDe(habito.tipo_medida);
            const detalhes = [
              medida && t(`medida.${medida.nome}`), textoFrequencia(habito),
              textoMeta(habito, medida),
            ];
            return { cada: habito, conhecido: medida !== null, detalhes: detalhes.filter(Boolean) };
          }),
      }))
      .filter(({ linhas }) => linhas.length > 0));

    async function ler() {
      falha.value = null;
      try {
        ({ habitos: habitos.value } = await api('GET', '/api/habits'));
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
      ler, NOVO, raiz, salvo, t,
    };
  },
  template: `
    <div ref="raiz">
      <h1 tabindex="-1">{{ t('ui.habitos') }}</h1>
      <template v-if="falha">
        <p class="mensagem" role="alert">{{ falha }}</p>
        <div class="acoes">
          <button type="button" @click="ler">{{ t('ui.tentar_novamente') }}</button>
        </div>
      </template>
      <p v-else-if="!habitos" role="status">{{ t('ui.carregando') }}</p>
      <template v-else>
        <HabitForm v-if="aberto === NOVO" @salvo="salvo" @cancelar="fechar"></HabitForm>
        <div v-else class="acoes">
          <button id="habito-novo" type="button" class="principal" @click="abrir(NOVO)">
            {{ t('habito.novo') }}
          </button>
          <label class="opcao">
            <input v-model="arquivados" type="checkbox" @change="abrir(null)">
            <span>{{ t('habito.ver_arquivados') }}</span>
          </label>
        </div>
        <p class="apoio aviso" role="status">{{ aviso }}</p>

        <p v-if="grupos.length === 0">
          {{ t(arquivados ? 'habito.nenhum_arquivado' : 'habito.nenhum') }}
        </p>
        <section v-for="grupo in grupos" :key="grupo.direcao">
          <h2>{{ t('area.habitos_' + grupo.direcao) }}</h2>
          <ul class="linhas">
            <li v-for="{ cada, conhecido, detalhes } in grupo.linhas" :key="cada.id" class="linha">
              <div class="linha-topo">
                <div class="linha-texto">
                  <a class="nome" :href="'#/habitos/' + cada.id">{{ cada.nome }}</a>
                  <span v-if="conhecido" class="apoio numero">{{ detalhes.join(' · ') }}</span>
                  <span v-else class="apoio">{{ t('medida.desconhecida') }}</span>
                </div>
                <div class="linha-controles">
                  <button v-if="conhecido && aberto !== cada.id" :id="'editar-' + cada.id"
                    type="button" class="discreto" :aria-label="t('habito.editar') + ': ' + cada.nome"
                    @click="abrir(cada.id)">{{ t('habito.editar') }}</button>
                  <button type="button" class="discreto" :aria-disabled="enviando"
                    :aria-label="t(arquivados ? 'habito.desarquivar' : 'habito.arquivar') + ': ' + cada.nome"
                    @click="arquivar(cada, !arquivados)">
                    {{ t(arquivados ? 'habito.desarquivar' : 'habito.arquivar') }}
                  </button>
                </div>
              </div>
              <p v-if="erro?.id === cada.id" class="mensagem" role="alert">{{ erro.texto }}</p>
              <HabitForm v-if="aberto === cada.id" :habito="cada" @salvo="salvo"
                @cancelar="fechar"></HabitForm>
            </li>
          </ul>
        </section>
      </template>
    </div>
  `,
};
