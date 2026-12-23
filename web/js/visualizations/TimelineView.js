// TimelineView.js — linha no tempo: um valor por semana ou mês, com a meta como referência.
// Período sem dado (null) interrompe a linha; nada é interpolado. O SVG é desenhado em pixels reais,
// na largura disponível, para que os textos não encolham no celular.
import {
  computed, onBeforeUnmount, onMounted, ref, shallowRef, watch,
} from '/vendor/vue.esm-browser.prod.js';
import { t } from '../api.js';
import { inicioDoPeriodo, somarDias, somarPeriodos } from '../dates.js';
import { comUnidade } from '../habits.js';
import { medidaDe } from '../measures/index.js';
import { formatarNumero } from '../numbers.js';
import { usarConsulta } from './consulta.js';

// `espaco`: distância mínima, em pixels, entre as datas do eixo horizontal.
const AGRUPAMENTOS = [
  {
    bucket: 'week', periodo: 'semana', texto: 'historico.semana', janelas: [12, 26, 52],
    inicial: 26, total: 'historico.ultimas_semanas', espaco: 120,
  },
  {
    bucket: 'month', periodo: 'mes', texto: 'historico.mes', janelas: [12, 24, 60, 120],
    inicial: 12, total: 'historico.ultimos_meses', espaco: 84,
  },
];
const OPERACOES = [
  { id: 'max', texto: 'historico.op_max' }, { id: 'sum', texto: 'historico.op_sum' },
];

const ALTURA = 240;
const TOPO = 26; // acima da área: a unidade do eixo
const BASE = 26; // abaixo: as datas
const MARGEM = 8;
const ENTRE_PONTOS = 8; // abaixo disso os pontos se tocariam

// De 3 a 5 marcas em passos de 1, 2 ou 5 × 10ⁿ; com passo inteiro mínimo, às vezes só 2.
function marcasDoEixo({ min, max }, inteiro) {
  const amplitude = max - min;
  const cabem = (passo) => Math.floor(amplitude / passo + 1e-9);
  let base = 10 ** (Math.floor(Math.log10(amplitude)) - 1);
  if (inteiro) base = Math.max(1, base);
  let passo = base;
  for (const fator of [1, 2, 5, 10, 20, 50]) {
    passo = base * fator;
    if (cabem(passo) <= 4) break;
  }
  return Array.from({ length: cabem(passo) + 1 }, (_, i) =>
    Number((min + i * passo).toPrecision(12)));
}

export default {
  props: {
    habito: { type: Object, required: true },
    hoje: { type: String, required: true },
    versao: { type: Number, required: true },
  },
  emits: ['gravado', 'desatualizado'],
  setup(props) {
    const medida = computed(() => medidaDe(props.habito.tipo_medida));

    /* ------------------------------- recorte da série ------------------------------ */

    const agrupamento = shallowRef(AGRUPAMENTOS[0]); // comparado por identidade
    const janela = ref(AGRUPAMENTOS[0].inicial);
    function agrupar(novo) {
      if (novo === agrupamento.value) return;
      agrupamento.value = novo;
      janela.value = novo.inicial;
    }

    // Só em medidas com campos. `campo` e `item` são nomes; null é "sessões" e "todos".
    const campos = computed(() => medida.value.camposSerie(props.habito.parametros));
    const campo = ref(campos.value?.[0]?.nome ?? null);
    const op = ref('max');
    const item = ref(null);
    const definicao = computed(() =>
      campos.value?.find(({ nome }) => nome === campo.value) ?? null);
    watch(campos, () => { // o campo escolhido pode ter sido ocultado na edição
      if (!definicao.value) campo.value = campos.value?.[0]?.nome ?? null;
    });
    watch(campo, (nome) => {
      if (nome !== null) return;
      op.value = 'max';
      item.value = null;
    });

    const { dados: registros, erro: erroItens, ler: lerItens } = usarConsulta(
      () => (campo.value === null ? null : `/api/habits/${props.habito.id}/entries`),
      () => props.versao,
    );
    const itens = computed(() => {
      const nomes = new Set(item.value === null ? [] : [item.value]);
      for (const { valor } of registros.value?.registros ?? []) {
        for (const { nome } of valor.itens) nomes.add(nome);
      }
      return [...nomes].sort((a, b) => a.localeCompare(b, 'pt-BR'));
    });

    const { dados, erro, ler } = usarConsulta(() => {
      const { bucket } = agrupamento.value;
      const atual = inicioDoPeriodo(bucket, props.hoje);
      const busca = new URLSearchParams({
        bucket,
        from: somarPeriodos(bucket, atual, 1 - janela.value),
        to: somarDias(somarPeriodos(bucket, atual, 1), -1),
      });
      if (campo.value !== null) {
        busca.set('field', campo.value);
        busca.set('op', op.value);
        if (item.value !== null) busca.set('item', item.value);
      }
      return `/api/habits/${props.habito.id}/series?${busca}`;
    }, () => props.versao);

    /* ------------------------------------ textos ----------------------------------- */

    const casas = computed(() => (definicao.value ? 6 : medida.value.casas));
    const numero = (n) => formatarNumero(n, casas.value);
    const valorDe = (n) => (definicao.value
      ? [numero(n), definicao.value.unidade].filter(Boolean).join(' ')
      : comUnidade(n, props.habito, medida.value));
    const unidade = computed(() => (definicao.value
      ? definicao.value.unidade ?? ''
      : medida.value.unidadeMeta({ ...props.habito, meta: { valor: 2 } })));
    const contagem = (total) => (total === 1
      ? t('historico.registro') : t('historico.registros', { total }));
    const fimDe = (ponto) =>
      somarDias(somarPeriodos(agrupamento.value.bucket, ponto.inicio, 1), -1);

    const pontos = computed(() => dados.value?.pontos ?? []);
    const total = computed(() => pontos.value.reduce((soma, ponto) => soma + ponto.registros, 0));
    const valores = computed(() =>
      pontos.value.map(({ valor }) => valor).filter((valor) => valor !== null));

    const resumo = computed(() => t('historico.resumo_serie', {
      inicio: pontos.value[0].inicio,
      fim: fimDe(pontos.value.at(-1)),
      registros: contagem(total.value),
      menor: numero(Math.min(...valores.value)),
      maior: valorDe(Math.max(...valores.value)),
    }));

    const meta = computed(() => (medida.value.metaNaSerie(
      props.habito, agrupamento.value.periodo, campo.value) ? props.habito.meta.valor : null));
    const textoMeta = computed(() => t(
      props.habito.direcao === 'perder' ? 'historico.maximo' : 'historico.meta',
      { valor: valorDe(meta.value) }));

    /* ----------------------------------- desenho ----------------------------------- */

    const moldura = ref(null);
    const largura = ref(0);
    const medir = new ResizeObserver(([{ contentRect }]) => { largura.value = contentRect.width; });
    onMounted(() => medir.observe(moldura.value));
    onBeforeUnmount(() => medir.disconnect());

    const eixo = computed(() => {
      const faixa = campo.value === null ? medida.value.faixa(props.habito.parametros) : null;
      return faixa ?? { min: 0, max: Math.max(...valores.value, meta.value ?? 0) || 1 };
    });
    const marcas = computed(() =>
      marcasDoEixo(eixo.value, medida.value.inteiro && campo.value === null));

    const desenho = computed(() => {
      const textos = marcas.value.map((marca) => formatarNumero(marca));
      const esquerda = Math.max(...textos.map((texto) => texto.length)) * 8 + MARGEM;
      const inicioX = esquerda + MARGEM;
      const fimX = largura.value - MARGEM;
      const passo = (fimX - inicioX) / Math.max(1, pontos.value.length - 1);
      const { min, max } = eixo.value;
      const y = (valor) => TOPO + (1 - (valor - min) / (max - min)) * (ALTURA - TOPO - BASE);

      const lugares = pontos.value.map((ponto, i) => ({
        x: inicioX + i * passo,
        y: ponto.valor === null ? null : y(ponto.valor),
        inicio: ponto.inicio,
        isolado: (pontos.value[i - 1]?.valor ?? null) === null
          && (pontos.value[i + 1]?.valor ?? null) === null,
      }));
      let caminho = '';
      let solto = true; // o próximo ponto começa um trecho
      for (const lugar of lugares) {
        if (lugar.y !== null) {
          caminho += `${solto ? 'M' : 'L'}${lugar.x.toFixed(2)} ${lugar.y.toFixed(2)}`;
        }
        solto = lugar.y === null;
      }

      // Datas contadas a partir da última, que fica alinhada à borda.
      const { bucket, espaco } = agrupamento.value;
      const cada = Math.max(1, Math.ceil(espaco / passo));
      const datas = lugares
        .filter((_, i) => (lugares.length - 1 - i) % cada === 0)
        .map(({ x, inicio }, i, lista) => ({
          x: i === lista.length - 1 ? fimX + MARGEM : Math.max(x, 36),
          texto: bucket === 'month' ? inicio.slice(0, 7) : inicio,
          classe: i === lista.length - 1 ? 'fim' : 'meio',
        }));

      return {
        caminho,
        datas,
        direita: fimX + MARGEM,
        esquerda,
        lugares,
        marcas: marcas.value.map((marca, i) => ({ texto: textos[i], y: y(marca) })),
        meta: meta.value === null ? null : y(meta.value),
        visiveis: lugares.filter((lugar) =>
          lugar.y !== null && (passo >= ENTRE_PONTOS || lugar.isolado)),
      };
    });

    /* ----------------------------------- inspeção ---------------------------------- */

    const escolha = ref(null); // índice; null é o período atual, o último
    watch([agrupamento, janela], () => { escolha.value = null; });
    const indice = computed(() =>
      Math.min(escolha.value ?? Infinity, pontos.value.length - 1));
    const inspecao = computed(() => {
      const ponto = pontos.value[indice.value];
      const fim = fimDe(ponto);
      const periodo = agrupamento.value.bucket === 'month'
        ? ponto.inicio.slice(0, 7) : t('historico.faixa', { menor: ponto.inicio, maior: fim });
      const partes = ponto.valor === null
        ? [t('historico.sem_registro')] : [valorDe(ponto.valor), contagem(ponto.registros)];
      if (ponto.inicio <= props.hoje && props.hoje <= fim) partes.push(t('historico.em_curso'));
      return `${periodo}: ${partes.join(', ')}`;
    });

    function apontar(evento) {
      if (evento.type === 'pointermove' && evento.pointerType !== 'mouse') return; // toque rola
      const x = evento.clientX - moldura.value.getBoundingClientRect().left;
      const { lugares } = desenho.value;
      let perto = 0;
      for (let i = 1; i < lugares.length; i += 1) {
        if (Math.abs(lugares[i].x - x) < Math.abs(lugares[perto].x - x)) perto = i;
      }
      escolha.value = perto;
    }

    function teclar(evento) {
      if (evento.altKey || evento.ctrlKey || evento.metaKey) return;
      const ultimo = pontos.value.length - 1;
      const novo = {
        ArrowLeft: indice.value - 1, ArrowRight: indice.value + 1, Home: 0, End: ultimo,
      }[evento.key];
      if (novo === undefined) return;
      evento.preventDefault();
      escolha.value = Math.min(ultimo, Math.max(0, novo));
    }

    const nome = computed(() => t('historico.grafico', {
      habito: props.habito.nome,
      visualizacao: t('visualizacao.linha_tempo'),
      periodo: [
        t(agrupamento.value.total, { total: janela.value }), campo.value,
        campo.value === null ? null : t(OPERACOES.find(({ id }) => id === op.value).texto),
        item.value,
      ].filter((parte) => parte !== null).join(', '),
    }));

    return {
      AGRUPAMENTOS, agrupamento, agrupar, ALTURA, apontar, campo, campos, dados, desenho, erro,
      erroItens, indice, inspecao, item, itens, janela, largura, ler, lerItens, meta, moldura, nome,
      op, OPERACOES, pontos, resumo, t, teclar, textoMeta, total, unidade,
    };
  },
  template: `
    <div class="visualizacao">
      <div class="em-linha grupo controles">
        <div class="alternador" role="group" :aria-label="t('historico.agrupar')">
          <button v-for="opcao in AGRUPAMENTOS" :key="opcao.bucket" type="button"
            :aria-pressed="opcao === agrupamento" @click="agrupar(opcao)">{{ t(opcao.texto) }}</button>
        </div>
        <div class="campo curto">
          <label for="serie-janela">{{ t('historico.janela') }}</label>
          <select id="serie-janela" v-model="janela" class="numero">
            <option v-for="n in agrupamento.janelas" :key="n" :value="n">
              {{ t(agrupamento.total, { total: n }) }}
            </option>
          </select>
        </div>
      </div>
      <div v-if="campos && campos.length > 0" class="em-linha grupo controles">
        <div class="campo curto">
          <label for="serie-campo">{{ t('historico.medir') }}</label>
          <select id="serie-campo" v-model="campo">
            <option v-for="opcao in campos" :key="opcao.nome" :value="opcao.nome">
              {{ opcao.nome }}
            </option>
            <option :value="null">{{ t('historico.sessoes') }}</option>
          </select>
        </div>
        <template v-if="campo !== null">
          <div class="campo largo">
            <label for="serie-op">{{ t('historico.operacao') }}</label>
            <select id="serie-op" v-model="op">
              <option v-for="opcao in OPERACOES" :key="opcao.id" :value="opcao.id">
                {{ t(opcao.texto) }}
              </option>
            </select>
          </div>
          <div class="campo">
            <label for="serie-item">{{ t('historico.item') }}</label>
            <select id="serie-item" v-model="item">
              <option :value="null">{{ t('historico.todos_itens') }}</option>
              <option v-for="nomeItem in itens" :key="nomeItem" :value="nomeItem">{{ nomeItem }}</option>
            </select>
          </div>
        </template>
      </div>
      <template v-if="erro || erroItens">
        <p class="mensagem" role="alert">
          <template v-if="dados">{{ t('hoje.desatualizada') }} </template>{{ erro || erroItens }}
        </p>
        <div class="acoes">
          <button type="button" @click="erro ? ler() : null; erroItens ? lerItens() : null">
            {{ t('ui.tentar_novamente') }}
          </button>
        </div>
      </template>
      <p v-if="!dados && !erro" role="status">{{ t('ui.carregando') }}</p>
      <p v-if="dados && total === 0" role="status">{{ t('historico.sem_dados') }}</p>
      <div ref="moldura" class="moldura">
        <div v-if="total > 0 && largura > 0" class="grafico" tabindex="0" role="slider"
          :aria-label="nome" aria-describedby="grafico-resumo" aria-valuemin="1"
          :aria-valuemax="pontos.length" :aria-valuenow="indice + 1" :aria-valuetext="inspecao"
          @keydown="teclar" @pointermove="apontar" @click="apontar">
          <svg aria-hidden="true" :width="largura" :height="ALTURA">
            <text class="rotulo-eixo" x="0" y="11">{{ unidade }}</text>
            <g v-for="marca in desenho.marcas" :key="marca.y">
              <line class="grade" :x1="desenho.esquerda" :x2="desenho.direita" :y1="marca.y"
                :y2="marca.y"></line>
              <text class="rotulo-eixo fim" :x="desenho.esquerda - 6" :y="marca.y + 4">
                {{ marca.texto }}
              </text>
            </g>
            <text v-for="data in desenho.datas" :key="data.texto" class="rotulo-eixo"
              :class="data.classe" :x="data.x" :y="ALTURA - 6">{{ data.texto }}</text>
            <line v-if="desenho.meta !== null" class="linha-meta" :x1="desenho.esquerda"
              :x2="desenho.direita" :y1="desenho.meta" :y2="desenho.meta"></line>
            <line class="cursor" :x1="desenho.lugares[indice].x" :x2="desenho.lugares[indice].x"
              y1="26" :y2="ALTURA - 26"></line>
            <path class="serie" :d="desenho.caminho"></path>
            <circle v-for="ponto in desenho.visiveis" :key="ponto.inicio" class="ponto" r="2.5"
              :cx="ponto.x" :cy="ponto.y"></circle>
            <circle v-if="desenho.lugares[indice].y !== null" class="ponto" r="5"
              :cx="desenho.lugares[indice].x" :cy="desenho.lugares[indice].y"></circle>
          </svg>
        </div>
      </div>
      <template v-if="total > 0">
        <p class="numero inspecao">{{ inspecao }}</p>
        <p id="grafico-resumo" class="numero">{{ resumo }}</p>
        <ul v-if="meta !== null" class="legenda numero">
          <li>
            <svg aria-hidden="true" class="amostra-meta" viewBox="0 0 24 12"><line class="linha-meta"
              x1="0" x2="24" y1="6" y2="6"></line></svg>
            {{ textoMeta }}
          </li>
        </ul>
      </template>
    </div>
  `,
};
