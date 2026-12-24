// ProjectScopeChart.js — evolução do escopo: concluídas e total por dia, entre o início e o prazo.
// Cada dia ocupa um intervalo, e o valor dele vai até o fim do dia. Nada é interpolado nem projetado
// para depois do fim do histórico. Regras: specs/009-ui-projects-tasks/data-model.md.
import {
  computed, onBeforeUnmount, onMounted, ref,
} from '/vendor/vue.esm-browser.prod.js';
import { t } from '../api.js';
import { dataLocal, diasEntre, somarDias } from '../dates.js';
import { textoInicio, textoPrazo } from '../projects.js';
import { usarConsulta } from '../visualizations/consulta.js';
import { marcasDoEixo } from '../visualizations/eixo.js';

const ALTURA = 246;
const FAIXA = 16; // altura do rótulo de cada marco: em faixas próprias, nunca se sobrepõem
const TOPO = 3 * FAIXA + 6;
const BASE = 26; // abaixo da área: as datas
const MARGEM = 8;
const SALTOS = {
  ArrowLeft: -1, ArrowDown: -1, ArrowRight: 1, ArrowUp: 1, PageDown: -30, PageUp: 30,
};

const menorData = (...datas) => datas.reduce((a, b) => (b < a ? b : a));
const maiorData = (...datas) => datas.reduce((a, b) => (b > a ? b : a));

export default {
  props: {
    projeto: { type: Object, required: true },
    hoje: { type: String, required: true },
    versao: { type: Number, required: true },
  },
  setup(props) {
    // Também nos encerrados até hoje: as tarefas podem ter mudado depois do encerramento.
    const { dados, erro, ler } = usarConsulta(
      () => `/api/projects/${props.projeto.id}/history?date=${props.hoje}`,
      () => props.versao,
    );

    /* ----------------------------------- período ----------------------------------- */

    const ativo = computed(() => props.projeto.status === 'ativo');
    const conclusao = computed(() => {
      const { concluido_em: momento } = props.projeto;
      return momento ? dataLocal(new Date(momento)) : null;
    });
    const periodo = computed(() => {
      const { inicio, prazo, serie } = dados.value;
      const fim = ativo.value
        ? props.hoje : maiorData(serie.at(-1).data, conclusao.value ?? serie.at(-1).data);
      const primeiro = menorData(inicio, serie[0].data, fim);
      const ultimo = maiorData(prazo, fim);
      return {
        primeiro, fim, ultimo, dias: diasEntre(primeiro, ultimo) + 1, comValor: diasEntre(primeiro, fim) + 1,
      };
    });

    // Trechos de valor constante; antes da primeira mudança, zero.
    const trechos = computed(() => {
      const { serie } = dados.value;
      const { primeiro } = periodo.value;
      return serie[0].data === primeiro
        ? serie : [{ data: primeiro, concluidas: 0, total: 0 }, ...serie];
    });

    /* ------------------------------------ textos ----------------------------------- */

    const contagem = computed(() => {
      const { concluidas, total } = dados.value;
      return total === 1
        ? t('projeto.contagem_um', { concluidas }) : t('projeto.contagem', { concluidas, total });
    });
    const situacao = computed(() => {
      const { dias_ate_prazo: ate, dias_desde_inicio: desde } = dados.value;
      if (ativo.value) return [textoInicio(desde), textoPrazo(ate)];
      return conclusao.value ? [t('projeto.concluido_em', { data: conclusao.value })] : [];
    });
    const resumo = computed(() => [
      ...(dados.value.serie.length > 0 ? [contagem.value] : []), ...situacao.value,
    ].join(' · '));
    const nome = computed(() => t('projeto.grafico', {
      projeto: props.projeto.nome,
      periodo: t('historico.faixa', { menor: periodo.value.primeiro, maior: periodo.value.ultimo }),
    }));

    /* ----------------------------------- desenho ----------------------------------- */

    const moldura = ref(null);
    const largura = ref(0);
    const medir = new ResizeObserver(([{ contentRect }]) => { largura.value = contentRect.width; });
    onMounted(() => medir.observe(moldura.value));
    onBeforeUnmount(() => medir.disconnect());

    const desenho = computed(() => {
      const { primeiro, fim, ultimo, dias } = periodo.value;
      const maior = Math.max(1, ...trechos.value.map(({ total }) => total));
      const marcas = marcasDoEixo({ min: 0, max: maior }, true);
      const esquerda = Math.max(...marcas.map((marca) => String(marca).length)) * 8 + MARGEM;
      const direita = largura.value - MARGEM;
      const base = ALTURA - BASE;
      const x = (data) => esquerda + (diasEntre(primeiro, data) / dias) * (direita - esquerda);
      const depois = (data) => x(somarDias(data, 1)); // fim do dia
      const y = (valor) => base - (valor / maior) * (base - TOPO);

      const degraus = (campo) => trechos.value.map((trecho, i, lista) => {
        const ate = i + 1 < lista.length ? x(lista[i + 1].data) : depois(fim);
        const [de, altura] = [x(trecho.data), y(trecho[campo])].map((n) => n.toFixed(2));
        return `${i === 0 ? `M${de} ${altura}` : `V${altura}`}H${ate.toFixed(2)}`;
      }).join('');

      const { inicio, prazo } = dados.value;
      const marcos = [
        { id: 'inicio', data: inicio, x: x(inicio) },
        ...(ativo.value ? [{ id: 'hoje', data: props.hoje, x: depois(props.hoje) }] : []),
        { id: 'prazo', data: prazo, x: depois(prazo) },
      ].map((marco, i) => {
        const daEsquerda = marco.x < (esquerda + direita) / 2; // o texto vai para o lado com espaço
        return {
          ...marco,
          classe: daEsquerda ? '' : 'fim',
          textoX: marco.x + (daEsquerda ? 4 : -4),
          textoY: i * FAIXA + 11,
          topo: i * FAIXA + 2,
          texto: t(`projeto.marco_${marco.id}`, { data: marco.data }),
        };
      });

      return {
        area: `${degraus('concluidas')}V${base}H${esquerda}Z`,
        base,
        datas: [
          { texto: primeiro, x: esquerda, classe: '' },
          ...(ultimo === primeiro ? [] : [{ texto: ultimo, x: direita, classe: 'fim' }]),
        ],
        direita,
        esquerda,
        marcas: marcas.map((marca) => ({ texto: marca, y: y(marca) })),
        marcos,
        meioDoDia: (data) => (x(data) + depois(data)) / 2,
        total: degraus('total'),
        y,
      };
    });

    /* ----------------------------------- inspeção ---------------------------------- */

    const escolha = ref(null); // data; null é o fim do histórico
    const indice = computed(() => {
      const { primeiro, fim, comValor } = periodo.value;
      const dia = diasEntre(primeiro, escolha.value ?? fim);
      return Math.min(comValor - 1, Math.max(0, dia));
    });
    const inspecionado = computed(() => {
      const data = somarDias(periodo.value.primeiro, indice.value);
      const { concluidas, total } = trechos.value.findLast((trecho) => trecho.data <= data);
      return { data, concluidas, total };
    });
    const inspecao = computed(() => t(
      inspecionado.value.concluidas === 1 ? 'projeto.dia_um' : 'projeto.dia', inspecionado.value));
    const cursor = computed(() => {
      const { data, concluidas, total } = inspecionado.value;
      const { meioDoDia, y } = desenho.value;
      return { x: meioDoDia(data), concluidas: y(concluidas), total: y(total) };
    });

    function escolher(dia) {
      const limitado = Math.min(periodo.value.comValor - 1, Math.max(0, dia));
      escolha.value = somarDias(periodo.value.primeiro, limitado);
    }

    function apontar(evento) {
      if (evento.type === 'pointermove' && evento.pointerType !== 'mouse') return; // toque rola
      const { direita, esquerda } = desenho.value;
      const x = evento.clientX - moldura.value.getBoundingClientRect().left;
      escolher(Math.floor(((x - esquerda) / (direita - esquerda)) * periodo.value.dias));
    }

    function teclar(evento) {
      if (evento.altKey || evento.ctrlKey || evento.metaKey) return;
      if (evento.key === 'Home') escolher(0);
      else if (evento.key === 'End') escolher(periodo.value.comValor - 1);
      else if (SALTOS[evento.key]) escolher(indice.value + SALTOS[evento.key]);
      else return;
      evento.preventDefault();
    }

    return {
      ALTURA, apontar, cursor, dados, desenho, erro, indice, inspecao, largura, ler, moldura, nome,
      periodo, resumo, t, teclar,
      temSerie: computed(() => (dados.value?.serie.length ?? 0) > 0),
    };
  },
  template: `
    <div class="visualizacao">
      <template v-if="erro">
        <p class="mensagem" role="alert">
          <template v-if="dados">{{ t('hoje.desatualizada') }} </template>{{ erro }}
        </p>
        <div class="acoes">
          <button type="button" @click="ler">{{ t('ui.tentar_novamente') }}</button>
        </div>
      </template>
      <p v-if="!dados && !erro" role="status">{{ t('ui.carregando') }}</p>
      <p v-if="dados && !temSerie" class="vazio">{{ t('projeto.sem_tarefas') }}</p>
      <div ref="moldura" class="moldura">
        <div v-if="temSerie && largura > 0" class="grafico" tabindex="0" role="slider"
          :aria-label="nome" aria-describedby="escopo-resumo" aria-valuemin="1"
          :aria-valuemax="periodo.comValor" :aria-valuenow="indice + 1" :aria-valuetext="inspecao"
          @keydown="teclar" @pointermove="apontar" @click="apontar">
          <svg aria-hidden="true" :width="largura" :height="ALTURA">
            <g v-for="marca in desenho.marcas" :key="marca.texto">
              <line class="grade" :x1="desenho.esquerda" :x2="desenho.direita" :y1="marca.y"
                :y2="marca.y"></line>
              <text class="rotulo-eixo fim" :x="desenho.esquerda - 6" :y="marca.y + 4">
                {{ marca.texto }}
              </text>
            </g>
            <text v-for="data in desenho.datas" :key="data.texto" class="rotulo-eixo"
              :class="data.classe" :x="data.x" :y="ALTURA - 8">{{ data.texto }}</text>
            <path class="area-concluidas" :d="desenho.area"></path>
            <line v-for="marco in desenho.marcos" :key="marco.id" class="marco"
              :class="'marco-' + marco.id" :x1="marco.x" :x2="marco.x" :y1="marco.topo"
              :y2="desenho.base"></line>
            <text v-for="marco in desenho.marcos" :key="marco.id" class="rotulo-eixo rotulo-marco"
              :class="marco.classe" :x="marco.textoX" :y="marco.textoY">{{ marco.texto }}</text>
            <path class="serie" :d="desenho.total"></path>
            <circle class="ponto" r="3.5" :cx="cursor.x" :cy="cursor.total"></circle>
            <circle class="ponto" r="3.5" :cx="cursor.x" :cy="cursor.concluidas"></circle>
            <line class="cursor" :x1="cursor.x" :x2="cursor.x" :y1="cursor.total"
              :y2="desenho.base"></line>
          </svg>
        </div>
      </div>
      <template v-if="dados">
        <p v-if="temSerie" class="numero inspecao">{{ inspecao }}</p>
        <p v-if="resumo" id="escopo-resumo" class="numero">{{ resumo }}</p>
        <ul v-if="temSerie" class="legenda">
          <li>
            <svg aria-hidden="true" viewBox="0 0 12 12"><rect class="area-concluidas" x="0" y="3"
              width="12" height="9"></rect></svg>
            {{ t('projeto.concluidas') }}
          </li>
          <li>
            <svg aria-hidden="true" class="amostra-meta" viewBox="0 0 24 12"><path class="serie"
              d="M0 9H12V3H24"></path></svg>
            {{ t('projeto.total') }}
          </li>
        </ul>
      </template>
    </div>
  `,
};
