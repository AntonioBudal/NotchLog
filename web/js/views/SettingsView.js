// SettingsView.js — áreas (ordem, visibilidade, visualização) e tema.
// As escolhas ficam num rascunho; o tema dele aparece na hora por previa.tema e só é gravado
// ao salvar. Sair da tela descarta o rascunho.
import {
  computed, nextTick, onBeforeUnmount, reactive, ref, watch, watchEffect,
} from '/vendor/vue.esm-browser.prod.js';
import { api, atualizarConfig, conteudo, mensagemDe, sessao, t } from '../api.js';
import AreaEmblem from '../components/AreaEmblem.js';
import Divider from '../components/Divider.js';
import { irPara } from '../router.js';
import { aplicarTokens, previa } from '../theme.js';

const copiar = ({ areas, tema }) => ({
  areas: areas.map(({ id, visivel, visualizacao }) => ({ id, visivel, visualizacao })),
  tema: { paleta: tema.paleta, fonte: tema.fonte, densidade: tema.densidade },
});

// Traços de cada visualização, em 16 × 16.
const ICONES = {
  lista: 'M2 4H3.5M6 4H14M2 8H3.5M6 8H14M2 12H3.5M6 12H14',
  calendario: 'M2 3H14V13.5H2ZM2 6.5H14M2 10H14M6 6.5V13.5M10 6.5V13.5',
  linha_tempo: 'M2 2V14H14M4.5 11 7.5 7.5 10 9.5 14 4',
};

export default {
  components: { AreaEmblem, Divider },
  setup() {
    // Configuração ilegível: a tela mostra só a explicação.
    if (!sessao.config) return { rascunho: null, t };

    const rascunho = reactive(copiar(sessao.config));
    const enviando = ref(false);
    const salvo = ref(false);
    const erro = ref(null);
    const lista = ref(null);

    const alterado = computed(() => sessao.config !== null
      && JSON.stringify(copiar(rascunho)) !== JSON.stringify(copiar(sessao.config)));
    const visiveis = computed(() => rascunho.areas.filter((area) => area.visivel).length);
    const situacao = computed(() => {
      if (alterado.value) return t('ui.nao_salvo');
      return salvo.value ? t('ui.salvo') : '';
    });
    const grupos = [
      { campo: 'paleta', opcoes: conteudo.temas },
      { campo: 'fonte', opcoes: conteudo.fontes },
      { campo: 'densidade', opcoes: conteudo.densidades },
    ];

    watchEffect(() => { previa.tema = rascunho.tema; });
    onBeforeUnmount(() => { previa.tema = null; });
    watch(alterado, (mudou) => { if (mudou) salvo.value = false; });

    async function mover(indice, passo) {
      const [area] = rascunho.areas.splice(indice, 1);
      rascunho.areas.splice(indice + passo, 0, area);
      await nextTick();
      // Mover o elemento tira o foco dele; na ponta da lista, o botão usado fica desabilitado.
      const botoes = [...lista.value.children[indice + passo].querySelectorAll('button')];
      const usado = botoes[passo < 0 ? 0 : 1];
      (usado.disabled ? botoes.find((botao) => !botao.disabled) : usado)?.focus();
    }

    async function salvar() {
      if (enviando.value) return;
      enviando.value = true;
      erro.value = null;
      salvo.value = false;
      try {
        atualizarConfig(await api('PUT', '/api/config', {
          ...copiar(rascunho),
          visualizacoes_habitos: sessao.config.visualizacoes_habitos,
        }));
        salvo.value = true;
      } catch (falha) {
        erro.value = mensagemDe(falha);
      } finally {
        enviando.value = false;
      }
    }

    function cancelar() {
      if (enviando.value) return;
      erro.value = null;
      salvo.value = false;
      Object.assign(rascunho, copiar(sessao.config));
    }

    return {
      cancelar, conteudo, enviando, erro, grupos, ICONES, irPara, lista, mover, rascunho, salvar,
      situacao, t, visiveis,
      // A amostra de uma opção usa os tokens dela, e não os da página.
      amostrar(elemento, { tokens }) { if (elemento) aplicarTokens(elemento, tokens); },
    };
  },
  template: `
    <div class="classico">
      <h1 tabindex="-1">{{ t('ui.personalizacao') }}</h1>
      <p v-if="!rascunho" class="mensagem">{{ t('erro.config_ilegivel') }}</p>
      <form v-else novalidate @submit.prevent="salvar">
        <section>
          <h2>{{ t('ui.areas') }}</h2>
          <p v-if="visiveis === 1" id="uma-area" class="apoio">{{ t('ui.uma_area_visivel') }}</p>
          <ol ref="lista" class="slots">
            <li v-for="(area, indice) in rascunho.areas" :key="area.id" class="slot area"
              :class="{ oculta: !area.visivel }">
              <span class="slot-numero" aria-hidden="true">{{ indice + 1 }}</span>
              <AreaEmblem :area="area.id"></AreaEmblem>
              <strong :id="'area-' + area.id" class="nome">{{ t('area.' + area.id) }}</strong>
              <div class="slot-controles">
                <button type="button" :disabled="indice === 0"
                  :aria-label="t('ui.subir') + ': ' + t('area.' + area.id)"
                  @click="mover(indice, -1)">
                  <span aria-hidden="true">↑</span> {{ t('ui.subir') }}
                </button>
                <button type="button" :disabled="indice === rascunho.areas.length - 1"
                  :aria-label="t('ui.descer') + ': ' + t('area.' + area.id)"
                  @click="mover(indice, 1)">
                  <span aria-hidden="true">↓</span> {{ t('ui.descer') }}
                </button>
                <label class="opcao">
                  <input v-model="area.visivel" type="checkbox"
                    :disabled="area.visivel && visiveis === 1"
                    :aria-describedby="visiveis === 1 ? 'area-' + area.id + ' uma-area' : 'area-' + area.id">
                  <span>{{ t('ui.visivel') }}</span>
                </label>
              </div>
              <p v-if="conteudo.visualizacoes[area.id].length === 1" class="area-visao apoio">
                {{ t('ui.visualizacao') }}:
                <svg class="icone" viewBox="0 0 16 16" fill="none" stroke="currentColor"
                  aria-hidden="true"><path :d="ICONES[area.visualizacao]"></path></svg>
                {{ t('visualizacao.' + area.visualizacao) }}
              </p>
              <fieldset v-else class="area-visao" :aria-describedby="'area-' + area.id">
                <legend>{{ t('ui.visualizacao') }}</legend>
                <div class="segmentado">
                  <label v-for="id in conteudo.visualizacoes[area.id]" :key="id">
                    <input v-model="area.visualizacao" type="radio"
                      :name="'visualizacao-' + area.id" :value="id">
                    <svg class="icone" viewBox="0 0 16 16" fill="none" stroke="currentColor"
                      aria-hidden="true"><path :d="ICONES[id]"></path></svg>
                    <span>{{ t('visualizacao.' + id) }}</span>
                  </label>
                </div>
              </fieldset>
            </li>
          </ol>
        </section>

        <Divider></Divider>
        <section>
          <h2>{{ t('ui.tema') }}</h2>
          <div class="cartoes">
            <div v-for="grupo in grupos" :key="grupo.campo" class="chanfro">
              <fieldset class="chanfro-corpo">
                <legend>{{ t('ui.' + grupo.campo) }}</legend>
                <label v-for="opcao in grupo.opcoes" :key="opcao.id" class="opcao">
                  <input v-model="rascunho.tema[grupo.campo]" type="radio"
                    :name="'tema-' + grupo.campo" :value="opcao.id">
                  <span>{{ opcao.texto }}</span>
                  <span v-if="grupo.campo === 'paleta'" class="amostra tons" aria-hidden="true"
                    :ref="(elemento) => amostrar(elemento, opcao)">
                    <span v-for="n in 5" :key="n"></span>
                  </span>
                  <span v-else-if="grupo.campo === 'fonte'" class="amostra letra" aria-hidden="true">
                    <span :ref="(elemento) => amostrar(elemento, opcao)">Aa</span>
                  </span>
                  <span v-else class="amostra barras" :class="opcao.id" aria-hidden="true">
                    <span v-for="n in 3" :key="n"></span>
                  </span>
                </label>
              </fieldset>
            </div>
          </div>
        </section>

        <Divider></Divider>
        <p v-if="erro" class="mensagem" role="alert">{{ erro }}</p>
        <p class="apoio aviso" role="status">{{ situacao }}</p>
        <div class="acoes">
          <button type="submit" class="principal" :aria-disabled="enviando">
            {{ t('ui.salvar') }}
          </button>
          <button type="button" :aria-disabled="enviando" @click="cancelar">
            {{ t('ui.cancelar') }}
          </button>
          <button type="button" class="a-parte" @click="irPara('quiz')">
            {{ t('quiz.refazer') }}
          </button>
        </div>
      </form>
    </div>
  `,
};
