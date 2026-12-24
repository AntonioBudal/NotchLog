// QuizView.js — quiz inicial e sua repetição: perguntas, prévia das substituições, aplicação.
// Passos: carregando → perguntas → previa → Hoje (specs/006-ui-shell-auth-quiz/data-model.md).
import {
  computed, nextTick, onUnmounted, reactive, ref,
} from '/vendor/vue.esm-browser.prod.js';
import { api, atualizarConfig, conteudo, mensagemDe, sessao, t } from '../api.js';
import { irPara } from '../router.js';

const SEM_VALOR = '-';

// Respostas anteriores que ainda existem no conteúdo atual; '' ou [] quando não há.
function respostaInicial(pergunta, anteriores) {
  const existe = (id) => pergunta.opcoes.some((opcao) => opcao.id === id);
  const anterior = anteriores?.[pergunta.id];
  if (pergunta.tipo === 'multipla') return Array.isArray(anterior) ? anterior.filter(existe) : [];
  return existe(anterior) ? anterior : '';
}

function valida(pergunta, resposta) {
  if (pergunta.tipo === 'unica') return !pergunta.obrigatoria || resposta !== '';
  if (!pergunta.obrigatoria && resposta.length === 0) return true;
  return resposta.length >= pergunta.min && resposta.length <= pergunta.max;
}

// Só o que foi respondido; escolhas múltiplas na ordem das opções.
function montarRespostas(perguntas, respostas) {
  const corpo = {};
  for (const { id, tipo, opcoes } of perguntas) {
    const resposta = respostas[id];
    if (resposta.length === 0) continue;
    corpo[id] = tipo === 'unica'
      ? resposta
      : opcoes.map((opcao) => opcao.id).filter((opcao) => resposta.includes(opcao));
  }
  return corpo;
}

const textoDoTema = (lista, id) => lista.find((item) => item.id === id)?.texto ?? SEM_VALOR;

// {campo, de, para} da API → textos legíveis, sem identificadores internos.
function descrever({ campo, de, para }) {
  const [grupo, item] = campo.split('.');
  const montar = (rotulo, legivel) => ({ campo, rotulo, de: legivel(de), para: legivel(para) });
  switch (grupo) {
    case 'ordem_areas':
      return montar(t('ui.ordem'), (ids) => ids.map((id) => t(`area.${id}`)).join(', '));
    case 'area_visivel':
      return montar(t(`area.${item}`), (visivel) => t(visivel ? 'ui.visivel' : 'ui.oculta'));
    case 'visualizacao':
      return montar(`${t(`area.${item}`)}: ${t('ui.visualizacao')}`,
        (id) => t(`visualizacao.${id}`));
    default: {
      const listas = {
        paleta: conteudo.temas, fonte: conteudo.fontes, densidade: conteudo.densidades,
      };
      return montar(t(`ui.${item}`), (id) => textoDoTema(listas[item], id));
    }
  }
}

export default {
  setup() {
    const refazendo = sessao.config.quiz_concluido;
    const passo = ref('carregando'); // carregando | falha | perguntas | previa
    const perguntas = ref([]);
    const respostas = reactive({});
    const invalidas = ref([]);
    const sobrescritas = ref([]);
    const erro = ref(null);
    const enviando = ref(false);
    const raiz = ref(null);
    const trocas = computed(() => sobrescritas.value.map(descrever));

    let naTela = true;
    onUnmounted(() => { naTela = false; });

    async function carregar() {
      passo.value = 'carregando';
      erro.value = null;
      try {
        const quiz = await api('GET', '/api/quiz');
        for (const pergunta of quiz.perguntas) {
          respostas[pergunta.id] = respostaInicial(pergunta, sessao.config.quiz_respostas);
        }
        perguntas.value = quiz.perguntas;
        passo.value = 'perguntas';
      } catch (falha) {
        erro.value = mensagemDe(falha);
        passo.value = 'falha';
      }
    }

    async function focar(seletor) {
      await nextTick();
      raiz.value?.querySelector(seletor)?.focus();
    }

    function limites(pergunta) {
      return t('quiz.limites', { min: pergunta.min, max: pergunta.max });
    }

    function motivo(pergunta) {
      if (valida(pergunta, respostas[pergunta.id])) return t('erro.respostas'); // recusa do servidor
      return pergunta.tipo === 'unica' ? t('quiz.obrigatoria') : limites(pergunta);
    }

    function indicar(ids) {
      invalidas.value = ids;
      return focar('fieldset[data-invalida] input');
    }

    // Mudar a resposta retira a indicação; ela é conferida de novo ao continuar.
    function corrigir(id) {
      invalidas.value = invalidas.value.filter((invalida) => invalida !== id);
    }

    // Envia as respostas; devolve null se falhou, com a falha já exibida.
    async function enviar(caminho) {
      try {
        return await api('POST', caminho, {
          respostas: montarRespostas(perguntas.value, respostas),
        });
      } catch (falha) {
        erro.value = mensagemDe(falha);
        if (falha.codigo === 'invalid_answers') {
          passo.value = 'perguntas';
          await indicar([falha.pergunta]);
        }
        return null;
      }
    }

    async function gravar() {
      const resultado = await enviar('/api/quiz/submit');
      if (!resultado) return;
      atualizarConfig(resultado.config);
      if (naTela) irPara('hoje', { substituir: true });
    }

    async function umaVez(acao) {
      if (enviando.value) return;
      enviando.value = true;
      erro.value = null;
      try {
        await acao();
      } finally {
        enviando.value = false;
      }
    }

    const continuar = () => umaVez(async () => {
      const ids = perguntas.value
        .filter((pergunta) => !valida(pergunta, respostas[pergunta.id]))
        .map((pergunta) => pergunta.id);
      await indicar(ids);
      if (ids.length > 0) return;

      const resultado = await enviar('/api/quiz/preview');
      if (!resultado || !naTela) return;
      sobrescritas.value = resultado.sobrescritas;
      if (!refazendo && resultado.sobrescritas.length === 0) {
        await gravar();
        return;
      }
      passo.value = 'previa';
      await focar('h2');
    });

    const aplicar = () => umaVez(gravar);

    function voltar() {
      if (enviando.value) return;
      erro.value = null;
      passo.value = 'perguntas';
      focar('h1');
    }

    function cancelar() {
      if (!enviando.value) irPara('personalizacao');
    }

    carregar();

    return {
      aplicar, cancelar, carregar, continuar, corrigir, enviando, erro, invalidas, limites, motivo, passo,
      perguntas, raiz, refazendo, respostas, t, trocas, voltar,
    };
  },
  template: `
    <div ref="raiz">
      <h1 tabindex="-1">{{ t('quiz.titulo') }}</h1>
      <p v-if="passo === 'carregando'" role="status">{{ t('ui.carregando') }}</p>
      <template v-else-if="passo === 'falha'">
        <p v-if="erro" class="mensagem" role="alert">{{ erro }}</p>
        <button type="button" @click="carregar">{{ t('ui.tentar_novamente') }}</button>
      </template>

      <form v-else-if="passo === 'perguntas'" class="perguntas" novalidate @submit.prevent="continuar">
        <fieldset v-for="pergunta in perguntas" :key="pergunta.id" @change="corrigir(pergunta.id)"
          :data-invalida="invalidas.includes(pergunta.id) ? '' : null"
          :aria-describedby="invalidas.includes(pergunta.id) ? 'motivo-' + pergunta.id : null">
          <legend>{{ pergunta.texto }}</legend>
          <p v-if="invalidas.includes(pergunta.id)" :id="'motivo-' + pergunta.id"
            class="mensagem" role="alert">{{ motivo(pergunta) }}</p>
          <p v-else-if="pergunta.tipo === 'multipla'" class="apoio">{{ limites(pergunta) }}</p>
          <template v-if="pergunta.tipo === 'multipla'">
            <label v-for="opcao in pergunta.opcoes" :key="opcao.id" class="opcao">
              <input v-model="respostas[pergunta.id]" type="checkbox" :value="opcao.id">
              <span>{{ opcao.texto }}</span>
            </label>
          </template>
          <template v-else>
            <label v-for="opcao in pergunta.opcoes" :key="opcao.id" class="opcao">
              <input v-model="respostas[pergunta.id]" type="radio"
                :name="'quiz-' + pergunta.id" :value="opcao.id">
              <span>{{ opcao.texto }}</span>
            </label>
            <label v-if="!pergunta.obrigatoria" class="opcao">
              <input v-model="respostas[pergunta.id]" type="radio"
                :name="'quiz-' + pergunta.id" value="">
              <span>{{ t('quiz.sem_preferencia') }}</span>
            </label>
          </template>
        </fieldset>
        <p v-if="erro" class="mensagem" role="alert">{{ erro }}</p>
        <div class="acoes">
          <button type="submit" class="principal" :aria-disabled="enviando">
            {{ t('ui.continuar') }}
          </button>
          <button v-if="refazendo" type="button" :aria-disabled="enviando" @click="cancelar">
            {{ t('ui.cancelar') }}
          </button>
        </div>
      </form>

      <section v-else>
        <h2 tabindex="-1">{{ t('quiz.previa') }}</h2>
        <template v-if="trocas.length > 0">
          <p>{{ t('quiz.sobrescritas') }}</p>
          <ul class="lista">
            <li v-for="troca in trocas" :key="troca.campo">
              <strong>{{ troca.rotulo }}</strong>
              <dl>
                <div><dt>{{ t('quiz.valor_atual') }}</dt><dd>{{ troca.de }}</dd></div>
                <div><dt>{{ t('quiz.valor_novo') }}</dt><dd>{{ troca.para }}</dd></div>
              </dl>
            </li>
          </ul>
        </template>
        <p v-else>{{ t('quiz.sem_sobrescritas') }}</p>
        <p v-if="erro" class="mensagem" role="alert">{{ erro }}</p>
        <div class="acoes">
          <button type="button" class="principal" :aria-disabled="enviando" @click="aplicar">
            {{ t('quiz.aplicar') }}
          </button>
          <button type="button" :aria-disabled="enviando" @click="voltar">
            {{ t('ui.voltar') }}
          </button>
          <button v-if="refazendo" type="button" :aria-disabled="enviando" @click="cancelar">
            {{ t('ui.cancelar') }}
          </button>
        </div>
      </section>
    </div>
  `,
};
