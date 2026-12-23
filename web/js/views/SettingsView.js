// SettingsView.js — áreas (ordem, visibilidade, visualização) e tema.
// As escolhas ficam num rascunho; o tema dele aparece na hora por previa.tema e só é gravado
// ao salvar. Sair da tela descarta o rascunho.
import {
  computed, nextTick, onBeforeUnmount, reactive, ref, watch, watchEffect,
} from '/vendor/vue.esm-browser.prod.js';
import { api, atualizarConfig, conteudo, mensagemDe, sessao, t } from '../api.js';
import { irPara } from '../router.js';
import { previa } from '../theme.js';

const copiar = ({ areas, tema }) => ({
  areas: areas.map(({ id, visivel, visualizacao }) => ({ id, visivel, visualizacao })),
  tema: { paleta: tema.paleta, fonte: tema.fonte, densidade: tema.densidade },
});

export default {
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
      cancelar, conteudo, enviando, erro, grupos, irPara, lista, mover, rascunho, salvar,
      situacao, t, visiveis,
    };
  },
  template: `
    <h1 tabindex="-1">{{ t('ui.personalizacao') }}</h1>
    <p v-if="!rascunho" class="mensagem">{{ t('erro.config_ilegivel') }}</p>
    <form v-else novalidate @submit.prevent="salvar">
      <section>
        <h2>{{ t('ui.areas') }}</h2>
        <p v-if="visiveis === 1" id="uma-area" class="apoio">{{ t('ui.uma_area_visivel') }}</p>
        <ol ref="lista" class="lista">
          <li v-for="(area, indice) in rascunho.areas" :key="area.id">
            <strong :id="'area-' + area.id">{{ t('area.' + area.id) }}</strong>
            <div class="acoes">
              <button type="button" :disabled="indice === 0"
                :aria-label="t('ui.subir') + ': ' + t('area.' + area.id)"
                @click="mover(indice, -1)">{{ t('ui.subir') }}</button>
              <button type="button" :disabled="indice === rascunho.areas.length - 1"
                :aria-label="t('ui.descer') + ': ' + t('area.' + area.id)"
                @click="mover(indice, 1)">{{ t('ui.descer') }}</button>
              <label class="opcao">
                <input v-model="area.visivel" type="checkbox"
                  :disabled="area.visivel && visiveis === 1"
                  :aria-describedby="visiveis === 1 ? 'area-' + area.id + ' uma-area' : 'area-' + area.id">
                <span>{{ t('ui.visivel') }}</span>
              </label>
            </div>
            <p v-if="conteudo.visualizacoes[area.id].length === 1" class="apoio">
              {{ t('ui.visualizacao') }}: {{ t('visualizacao.' + area.visualizacao) }}
            </p>
            <fieldset v-else class="em-linha" :aria-describedby="'area-' + area.id">
              <legend>{{ t('ui.visualizacao') }}</legend>
              <label v-for="id in conteudo.visualizacoes[area.id]" :key="id" class="opcao">
                <input v-model="area.visualizacao" type="radio"
                  :name="'visualizacao-' + area.id" :value="id">
                <span>{{ t('visualizacao.' + id) }}</span>
              </label>
            </fieldset>
          </li>
        </ol>
      </section>

      <section>
        <h2>{{ t('ui.tema') }}</h2>
        <fieldset v-for="grupo in grupos" :key="grupo.campo" class="em-linha">
          <legend>{{ t('ui.' + grupo.campo) }}</legend>
          <label v-for="opcao in grupo.opcoes" :key="opcao.id" class="opcao">
            <input v-model="rascunho.tema[grupo.campo]" type="radio"
              :name="'tema-' + grupo.campo" :value="opcao.id">
            <span>{{ opcao.texto }}</span>
          </label>
        </fieldset>
      </section>

      <p v-if="erro" class="mensagem" role="alert">{{ erro }}</p>
      <p class="apoio" role="status">{{ situacao }}</p>
      <div class="acoes">
        <button type="submit" class="principal" :aria-disabled="enviando">
          {{ t('ui.salvar') }}
        </button>
        <button type="button" :aria-disabled="enviando" @click="cancelar">
          {{ t('ui.cancelar') }}
        </button>
        <button type="button" @click="irPara('quiz')">{{ t('quiz.refazer') }}</button>
      </div>
    </form>
  `,
};
