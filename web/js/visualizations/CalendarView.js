// CalendarView.js — calendário: a grade de um mês ou de um ano, com a intensidade de cada dia.
// A cor compara os dias do período exibido entre si, nunca com a meta. O gráfico tem um só ponto de
// foco, e o dia selecionado aparece por extenso na linha abaixo dele.
// Com `compacto`, só a imagem das 12 semanas que terminam na atual, com período e resumo em texto.
import {
  computed, nextTick, ref, watch,
} from '/vendor/vue.esm-browser.prod.js';
import { t } from '../api.js';
import {
  diaDaSemana, formatarMes, inicioDoPeriodo, somarDias, somarPeriodos,
} from '../dates.js';
import { comUnidade, textoUltima } from '../habits.js';
import { medidaDe } from '../measures/index.js';
import { formatarNumero } from '../numbers.js';
import { usarConsulta } from './consulta.js';

const PRIMEIRO_ANO = 1970; // o servidor não aceita datas anteriores

const SEMANAS_COMPACTAS = 12;

// Medidas em unidades do viewBox. `casa` é o espaço de um dia; `bloco`, o retângulo de cor.
// `colunas` diz o que cada coluna representa: um dia da semana ou uma semana.
const MENSAL = {
  classe: 'mensal',
  colunas: 'dias',
  largura: 280,
  altura: 282,
  esquerda: 0,
  topo: 18,
  casa: { largura: 40, altura: 44 },
  bloco: { x: 5, y: 15, largura: 30, altura: 24 },
  teclas: { ArrowLeft: -1, ArrowRight: 1, ArrowUp: -7, ArrowDown: 7 },
};
const ANUAL = {
  classe: 'anual',
  colunas: 'semanas',
  largura: 676, // 28 dos rótulos e até 54 semanas de 12
  altura: 104,
  esquerda: 28,
  topo: 16,
  casa: { largura: 12, altura: 12 },
  bloco: { x: 1, y: 1, largura: 10, altura: 10 },
  teclas: { ArrowLeft: -7, ArrowRight: 7, ArrowUp: -1, ArrowDown: 1 },
};
const COMPACTA = {
  classe: 'compacto',
  colunas: 'semanas',
  largura: 292, // 28 dos rótulos e 12 semanas de 22
  altura: 128,
  esquerda: 28,
  topo: 16,
  casa: { largura: 22, altura: 16 },
  bloco: { x: 1, y: 1, largura: 20, altura: 14 },
};

export default {
  props: {
    habito: { type: Object, required: true },
    hoje: { type: String, required: true },
    versao: { type: Number, required: true },
    compacto: { type: Boolean, default: false },
  },
  emits: ['gravado', 'desatualizado'],
  setup(props) {
    const grafico = ref(null);
    const medida = computed(() => medidaDe(props.habito.tipo_medida));
    const perder = computed(() => props.habito.direcao === 'perder');

    /* ----------------------------------- período ----------------------------------- */

    const modo = ref('mes'); // ou 'ano'
    const ano = ref(Number(props.hoje.slice(0, 4)));
    const mes = ref(Number(props.hoje.slice(5, 7)));
    const selecionado = ref(props.hoje);

    const inicio = computed(() => {
      if (props.compacto) {
        return somarPeriodos('week', inicioDoPeriodo('week', props.hoje), 1 - SEMANAS_COMPACTAS);
      }
      const numero = modo.value === 'mes' ? String(mes.value).padStart(2, '0') : '01';
      return `${ano.value}-${numero}-01`;
    });
    const fim = computed(() => {
      if (props.compacto) return somarDias(inicio.value, 7 * SEMANAS_COMPACTAS - 1);
      return modo.value === 'mes'
        ? somarDias(somarPeriodos('month', inicio.value, 1), -1) : `${ano.value}-12-31`;
    });
    const titulo = computed(() => {
      if (props.compacto) return t('historico.faixa', { menor: inicio.value, maior: fim.value });
      return modo.value === 'mes' ? formatarMes(inicio.value) : String(ano.value);
    });
    const temAnterior = computed(() => inicio.value > `${PRIMEIRO_ANO}-01-01`);
    const temProximo = computed(() => fim.value < props.hoje);

    // Fora do período, a seleção vai ao dia mais recente dele que não seja futuro.
    function ajustarSelecao() {
      if (selecionado.value >= inicio.value && selecionado.value <= fim.value) return;
      selecionado.value = fim.value < props.hoje ? fim.value : props.hoje;
    }

    function trocarModo(novo) {
      modo.value = novo;
      if (inicio.value > props.hoje) mes.value = Number(props.hoje.slice(5, 7));
      ajustarSelecao();
    }

    function navegar(passo) {
      if (!(passo < 0 ? temAnterior.value : temProximo.value)) return;
      if (modo.value === 'ano') {
        ano.value += passo;
      } else {
        const [novoAno, novoMes] = somarPeriodos('month', inicio.value, passo).split('-');
        ano.value = Number(novoAno);
        mes.value = Number(novoMes);
      }
      ajustarSelecao();
    }

    /* ------------------------------------ dados ------------------------------------ */

    const { dados, erro, ler } = usarConsulta(() => {
      const busca = new URLSearchParams({ from: inicio.value, to: fim.value, ref: props.hoje });
      return `/api/habits/${props.habito.id}/calendar?${busca}`;
    }, () => props.versao);

    const forma = computed(() => {
      if (props.compacto) return COMPACTA;
      return modo.value === 'mes' ? MENSAL : ANUAL;
    });

    // Dias do período em ordem, com posição na grade, valor e nível de 0 a 4.
    const dias = computed(() => {
      const porData = new Map((dados.value?.dias ?? []).map((dia) => [dia.data, dia]));
      const magnitudes = new Map([...porData].map(([data, dia]) =>
        [data, medida.value.magnitude(dia, props.habito)]));
      const maior = Math.max(0, ...magnitudes.values());
      const faixa = medida.value.faixa(props.habito.parametros);
      const nivel = (m) => (faixa
        ? Math.min(4, 1 + Math.floor((4 * (m - faixa.min)) / (faixa.max - faixa.min)))
        : Math.min(4, Math.max(1, Math.ceil((4 * m) / maior))));

      const { bloco, casa, esquerda, topo } = forma.value;
      const antes = diaDaSemana(inicio.value) - 1;
      const lista = [];
      for (let data = inicio.value; data <= fim.value; data = somarDias(data, 1)) {
        const lugar = antes + lista.length;
        const semana = Math.floor(lugar / 7);
        const [coluna, linha] = forma.value.colunas === 'dias'
          ? [lugar % 7, semana] : [semana, lugar % 7];
        const dia = porData.get(data) ?? null;
        const magnitude = magnitudes.get(data) ?? null;
        lista.push({
          data,
          dia,
          magnitude,
          numero: Number(data.slice(8)),
          nivel: dia ? nivel(magnitude) : 0,
          futuro: !dia && data > props.hoje,
          x: esquerda + coluna * casa.largura + bloco.x,
          y: topo + linha * casa.altura + bloco.y,
        });
      }
      return lista;
    });

    const classes = ({ dia, futuro, nivel }) => (futuro
      ? 'dia futuro' : `dia nivel-${nivel}${dia && perder.value ? ' ocorrencia' : ''}`);

    const semValor = computed(() =>
      t(perder.value ? 'historico.sem_ocorrencia' : 'historico.sem_registro'));

    const rotulos = computed(() => {
      const { casa, colunas, esquerda, topo } = forma.value;
      if (colunas === 'dias') {
        return [1, 2, 3, 4, 5, 6, 7].map((dia) => ({
          texto: t(`habito.dia_${dia}`), x: (dia - 0.5) * casa.largura, y: 11, classe: 'meio',
        }));
      }
      return [
        ...[1, 3, 5, 7].map((dia) => ({
          texto: t(`habito.dia_${dia}`), x: 0, y: topo + (dia - 0.5) * casa.altura + 4,
        })),
        // Na coluna da semana do dia 1.
        ...dias.value.filter(({ numero }) => numero === 1).map(({ data, x }) => ({
          texto: formatarMes(data, true), x: Math.max(esquerda, x), y: 11,
        })),
      ];
    });

    // Só os níveis presentes, com o menor e o maior valor observados em cada um.
    const legenda = computed(() => {
      const itens = [{ classe: 'dia nivel-0', texto: semValor.value }];
      for (const nivel of [1, 2, 3, 4]) {
        const doNivel = dias.value.filter((dia) => dia.nivel === nivel);
        if (doNivel.length === 0) continue;
        const valores = doNivel.map(({ magnitude }) => magnitude);
        const [menor, maior] = [Math.min(...valores), Math.max(...valores)];
        const numero = (n) => formatarNumero(n, medida.value.casas);
        const ate = comUnidade(maior, props.habito, medida.value);
        itens.push({
          classe: classes(doNivel[0]),
          texto: numero(menor) === numero(maior)
            ? ate : t('historico.faixa', { menor: numero(menor), maior: ate }),
        });
      }
      if (dias.value.some(({ futuro }) => futuro)) {
        itens.push({ classe: 'dia futuro', texto: t('historico.dia_futuro') });
      }
      return itens;
    });

    const resumo = computed(() => {
      const total = dados.value.dias.length;
      const contagem = perder.value
        ? t(total === 1 ? 'historico.dia_com_ocorrencia' : 'historico.dias_com_ocorrencia', { dias: total })
        : t(total === 1 ? 'historico.dia_com_registro' : 'historico.dias_com_registro', { dias: total });
      return [contagem, textoUltima(dados.value.dias_desde_ultima_ocorrencia)]
        .filter(Boolean).join(' · ');
    });

    /* ----------------------------------- inspeção ---------------------------------- */

    const indice = computed(() =>
      Math.max(0, dias.value.findIndex(({ data }) => data === selecionado.value)));
    const escolhido = computed(() => dias.value[indice.value]);
    const inspecao = computed(() => {
      const { data, dia, futuro } = escolhido.value;
      let texto = futuro ? t('historico.dia_futuro') : semValor.value;
      if (dia) texto = medida.value.textoDia(dia, props.habito);
      return `${data}: ${texto}`;
    });

    function apontar(evento) {
      if (evento.type === 'pointermove' && evento.pointerType !== 'mouse') return; // toque rola
      const { altura, casa, colunas, esquerda, largura, topo } = forma.value;
      const quadro = grafico.value.querySelector('svg').getBoundingClientRect();
      const x = ((evento.clientX - quadro.left) * largura) / quadro.width - esquerda;
      const y = ((evento.clientY - quadro.top) * altura) / quadro.height - topo;
      const coluna = Math.floor(x / casa.largura);
      const linha = Math.floor(y / casa.altura);
      if (x < 0 || y < 0 || (colunas === 'dias' ? coluna : linha) > 6) return;
      const lugar = colunas === 'dias' ? linha * 7 + coluna : coluna * 7 + linha;
      const dia = dias.value[lugar - (diaDaSemana(inicio.value) - 1)];
      if (dia) selecionado.value = dia.data;
    }

    // Mantém à vista, na grade anual, a semana do dia selecionado.
    function acompanhar() {
      const area = grafico.value;
      const { x } = escolhido.value;
      const folga = 2 * ANUAL.casa.largura;
      if (x - folga < area.scrollLeft) area.scrollLeft = x - folga;
      else if (x + folga > area.scrollLeft + area.clientWidth) {
        area.scrollLeft = x + folga - area.clientWidth;
      }
    }

    async function teclar(evento) {
      if (evento.altKey || evento.ctrlKey || evento.metaKey) return;
      let novo;
      if (evento.key === 'Home') novo = 0;
      else if (evento.key === 'End') novo = dias.value.length - 1;
      else if (forma.value.teclas[evento.key]) novo = indice.value + forma.value.teclas[evento.key];
      else return;
      evento.preventDefault();
      if (!dias.value[novo]) return;
      selecionado.value = dias.value[novo].data;
      await nextTick();
      acompanhar();
    }

    // O gráfico é montado de novo a cada período: a anual começa no trecho mais recente.
    watch(grafico, (area) => {
      if (!area || modo.value !== 'ano') return;
      const recente = fim.value < props.hoje ? fim.value : props.hoje;
      const { x } = dias.value.find(({ data }) => data === recente) ?? dias.value.at(-1);
      area.scrollLeft = x + 2 * ANUAL.casa.largura - area.clientWidth;
    }, { flush: 'post' });

    const nome = computed(() => t('historico.grafico', {
      habito: props.habito.nome, visualizacao: t('visualizacao.calendario'), periodo: titulo.value,
    }));

    // Compacto, o gráfico é uma imagem com nome; completo, um só ponto de foco que percorre os dias.
    const papel = computed(() => (props.compacto ? { role: 'img' } : {
      role: 'slider',
      tabindex: 0,
      'aria-describedby': 'grafico-resumo',
      'aria-valuemin': 1,
      'aria-valuemax': dias.value.length,
      'aria-valuenow': indice.value + 1,
      'aria-valuetext': inspecao.value,
      onClick: apontar,
      onKeydown: teclar,
      onPointermove: apontar,
    }));

    return {
      classes, dados, dias, erro, escolhido, forma, grafico, inspecao, legenda, ler, modo, navegar,
      nome, papel, resumo, rotulos, t, temAnterior, temProximo, titulo, trocarModo,
    };
  },
  template: `
    <div class="visualizacao">
      <p v-if="compacto" class="apoio numero">{{ titulo }}</p>
      <div v-else class="acoes controles">
        <div class="alternador" role="group" :aria-label="t('historico.periodo')">
          <button type="button" :aria-pressed="modo === 'mes'" @click="trocarModo('mes')">
            {{ t('historico.mes') }}
          </button>
          <button type="button" :aria-pressed="modo === 'ano'" @click="trocarModo('ano')">
            {{ t('historico.ano') }}
          </button>
        </div>
        <div class="navegacao">
          <button type="button" :aria-disabled="!temAnterior" @click="navegar(-1)">
            {{ t('historico.anterior') }}
          </button>
          <button type="button" :aria-disabled="!temProximo" @click="navegar(1)">
            {{ t('historico.proximo') }}
          </button>
          <p class="numero periodo" role="status">{{ titulo }}</p>
        </div>
      </div>
      <template v-if="erro">
        <p class="mensagem" role="alert">
          <template v-if="dados">{{ t('hoje.desatualizada') }} </template>{{ erro }}
        </p>
        <div class="acoes">
          <button type="button" @click="ler">{{ t('ui.tentar_novamente') }}</button>
        </div>
      </template>
      <p v-if="!dados && !erro" role="status">{{ t('ui.carregando') }}</p>
      <template v-if="dados">
        <div ref="grafico" :key="forma.classe" class="grafico" :class="forma.classe"
          :aria-label="nome" v-bind="papel">
          <svg aria-hidden="true" :viewBox="'0 0 ' + forma.largura + ' ' + forma.altura">
            <text v-for="rotulo in rotulos" :key="rotulo.texto + rotulo.x" class="rotulo-eixo"
              :class="rotulo.classe" :x="rotulo.x" :y="rotulo.y">{{ rotulo.texto }}</text>
            <template v-for="dia in dias" :key="dia.data">
              <text v-if="forma.colunas === 'dias'" class="rotulo-eixo meio" :x="dia.x + forma.bloco.largura / 2"
                :y="dia.y - 4">{{ dia.numero }}</text>
              <rect :class="classes(dia)" :x="dia.x" :y="dia.y" :width="forma.bloco.largura"
                :height="forma.bloco.altura"></rect>
            </template>
            <rect v-if="!compacto" class="selecao" :x="escolhido.x - 1" :y="escolhido.y - 1"
              :width="forma.bloco.largura + 2" :height="forma.bloco.altura + 2"></rect>
          </svg>
        </div>
        <p v-if="!compacto" class="numero inspecao">{{ inspecao }}</p>
        <p :id="compacto ? null : 'grafico-resumo'" class="numero">{{ resumo }}</p>
        <ul v-if="!compacto" class="legenda numero">
          <li v-for="item in legenda" :key="item.classe">
            <svg aria-hidden="true" viewBox="0 0 12 12"><rect :class="item.classe" x="1" y="1"
              width="10" height="10"></rect></svg>
            {{ item.texto }}
          </li>
        </ul>
      </template>
    </div>
  `,
};
