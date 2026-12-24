// HabitRow.js — um hábito em Hoje, em uma plaqueta de duas faixas: em cima, o nome e o projeto; em
// baixo, os números do dia, o registro, o desfazer e, quando aberta, a correção.
// Os números são sempre os do servidor: depois de gravar, a linha espera o `item` relido.
import {
  computed, nextTick, ref, shallowRef, watch,
} from '/vendor/vue.esm-browser.prod.js';
import {
  api, desatualizado, mensagemDe, pausa, sessao, t,
} from '../api.js';
import { formatarData } from '../dates.js';
import { textoUltima } from '../habits.js';
import { medidaDe } from '../measures/index.js';
import { formatarNumero } from '../numbers.js';
import { destino } from '../router.js';
import HabitEmblem from './HabitEmblem.js';

const SEM_VALOR = '–';
const NO_PERIODO = { semana: 'hoje.na_semana', mes: 'hoje.no_mes' };
const PERIODO_DA_FREQUENCIA = { x_por_semana: 'semana', x_por_mes: 'mes' };

export default {
  components: { HabitEmblem },
  props: {
    item: { type: Object, required: true },
    esperado: Boolean, // esperado nesta data, e não só disponível para registro
    projeto: { type: String, default: null }, // nome do projeto ligado
    data: { type: String, required: true },
  },
  emits: ['gravado', 'desatualizado'],
  setup(props, { emit, expose }) {
    const raiz = ref(null);
    const entrada = ref(null);
    const enviando = ref(false);
    const erro = ref(null);
    const abertos = shallowRef(null); // registros em correção, ou null
    let dataAberta = null; // dia desses registros; pode ficar para trás na virada do dia
    let digitando = false;
    let aguardando = null; // promessa da pausa, enquanto o item relido não chega

    const dono = computed(() => props.item.habito);
    const medida = computed(() => medidaDe(dono.value.tipo_medida));
    const comPagina = destino('habitos', sessao) === 'habitos';

    const registravel = computed(() => !(dono.value.direcao === 'criar'
      && medida.value.registroUnico && props.item.registros.length > 0));

    const numeros = computed(() => {
      if (!medida.value) return [];
      const { meta, periodo, registros, valor_do_dia: valorDoDia } = props.item;
      const doDia = medida.value.formatarDia(valorDoDia, dono.value.parametros);
      const partes = [];
      // Com meta diária numérica, o acumulado já é o valor do dia.
      if (doDia && !(meta?.periodo === 'dia' && typeof valorDoDia === 'number')) partes.push(doDia);
      if (meta) {
        const feito = meta.acumulado === null ? SEM_VALOR : formatarNumero(meta.acumulado);
        partes.push([
          feito, '/', formatarNumero(meta.valor), medida.value.unidadeMeta(dono.value),
          NO_PERIODO[meta.periodo] && t(NO_PERIODO[meta.periodo]),
        ].filter(Boolean).join(' '));
      }
      if (periodo) {
        const qual = PERIODO_DA_FREQUENCIA[dono.value.frequencia.tipo];
        partes.push(`${periodo.contagem} / ${periodo.alvo} ${t(NO_PERIODO[qual])}`);
      }
      if (registros.length > 1) partes.push(t('hoje.registros', { total: registros.length }));
      return partes;
    });

    const ultima = computed(() => textoUltima(props.item.dias_desde_ultima_ocorrencia));

    // Já registrado nesta data. Sem registro, a faixa de baixo diz isso antes dos números; em um
    // hábito a perder, quem diz é a última ocorrência.
    const marcado = computed(() => props.item.registros.length > 0);
    const estado = computed(() => {
      if (marcado.value || dono.value.direcao === 'perder') return numeros.value;
      return [t(props.esperado ? 'hoje.pendente' : 'historico.sem_registro'), ...numeros.value];
    });

    // Só quando o elemento que tinha o foco saiu da tela.
    async function recuperarFoco() {
      await nextTick();
      if (document.activeElement && document.activeElement !== document.body) return;
      const alvo = raiz.value?.querySelector(
        abertos.value ? '.correcao input, .correcao button' : '.acao-dia')
        ?? raiz.value?.querySelector('.registro input, .registro button');
      alvo?.focus();
    }

    function abrirCorrecao() {
      erro.value = null;
      dataAberta = props.data;
      abertos.value = props.item.registros;
      nextTick(() => raiz.value?.querySelector('.correcao input, .correcao button')?.focus());
    }

    async function fecharCorrecao() {
      abertos.value = null;
      erro.value = null;
      await recuperarFoco();
    }

    // Uma gravação por vez. aoGravar só roda depois da confirmação do servidor.
    async function gravar(pedido, texto, aoGravar) {
      if (enviando.value) return;
      enviando.value = true;
      erro.value = null;
      try {
        await pedido();
      } catch (falha) {
        enviando.value = false;
        if (desatualizado(falha)) {
          digitando = false;
          abertos.value = null;
          emit('desatualizado', mensagemDe(falha));
          await recuperarFoco();
        } else {
          erro.value = mensagemDe(falha);
        }
        return;
      }
      aguardando = pausa();
      aoGravar?.();
      emit('gravado', t(texto, { habito: dono.value.nome }));
    }

    const rotuloRegistro = (indice) =>
      t('hoje.registro_n', { habito: dono.value.nome, numero: indice + 1 });

    const registrar = (valor) => gravar(
      () => api('POST', `/api/habits/${dono.value.id}/entries`, { data: props.data, valor }),
      'hoje.registrado',
      () => {
        digitando = false;
        entrada.value?.limpar();
      },
    );

    // O PUT substitui os três campos: data e nota vão como estavam.
    const corrigir = ({ id, data, nota }, valor) => gravar(
      () => api('PUT', `/api/entries/${id}`, { data, valor, ...(nota !== undefined && { nota }) }),
      'hoje.corrigido',
      fecharCorrecao,
    );

    const excluir = ({ id }) => gravar(
      () => api('DELETE', `/api/entries/${id}`),
      'hoje.excluido',
      () => {
        if (!abertos.value) return;
        const restantes = abertos.value.filter((registro) => registro.id !== id);
        abertos.value = restantes.length > 0 ? restantes : null;
        recuperarFoco();
      },
    );

    const desfazer = () => excluir(props.item.registros.at(-1));

    watch(() => props.item, async ({ registros }) => {
      if (abertos.value && dataAberta === props.data) {
        abertos.value = registros.length > 0 ? registros : null;
      }
      if (!aguardando) return;
      const fim = aguardando;
      aguardando = null;
      await recuperarFoco();
      await fim;
      enviando.value = false;
    }, { flush: 'post' });

    // Lido por TodayView na virada do dia, para não descartar um preenchimento em andamento.
    expose({ preenchendo: () => digitando || abertos.value !== null });

    return {
      abertos, abrirCorrecao, comPagina, corrigir, desfazer, dono, entrada, enviando, erro, estado,
      excluir, fecharCorrecao, formatarData, marcado, marcar(sim) { digitando = sim; }, medida, raiz,
      registrar, registravel, rotuloRegistro, t, ultima,
    };
  },
  template: `
    <li ref="raiz" class="plaqueta" :class="{ feita: marcado }">
      <div class="plaqueta-corpo">
        <HabitEmblem :direcao="dono.direcao" :tipo="dono.tipo_medida"
          :frequencia="dono.frequencia?.tipo" :marcado="marcado"></HabitEmblem>
        <div class="plaqueta-cima">
          <a v-if="comPagina" class="nome" :href="'#/habitos/' + dono.id">{{ dono.nome }}</a>
          <span v-else class="nome">{{ dono.nome }}</span>
          <span v-if="projeto" class="etiqueta">{{ projeto }}</span>
        </div>
        <div class="plaqueta-baixo">
          <p class="estado">
            <span v-if="estado.length > 0">{{ estado.join(' · ') }}</span>
            <span v-if="ultima" class="apoio">{{ ultima }}</span>
            <span v-if="!medida" class="apoio">{{ t('medida.desconhecida') }}</span>
          </p>
          <div v-if="medida" class="linha-controles">
            <div v-if="registravel" v-show="!abertos" class="registro" @input="marcar(true)">
              <component :is="medida.Entrada" ref="entrada" :habito="dono" :enviando="enviando"
                :rotulo="dono.nome" @confirmar="registrar" @cancelar="marcar(false)"></component>
            </div>
            <template v-if="item.registros.length > 0 || abertos">
              <button v-if="!medida.corrigivel" type="button" class="discreto acao-dia"
                :aria-disabled="enviando" :aria-label="t('hoje.desfazer') + ': ' + dono.nome"
                @click="desfazer">{{ t('hoje.desfazer') }}</button>
              <button v-else type="button" class="discreto acao-dia" :aria-expanded="abertos !== null"
                :aria-label="t(abertos ? 'hoje.fechar' : 'hoje.corrigir') + ': ' + dono.nome"
                @click="abertos ? fecharCorrecao() : abrirCorrecao()">
                {{ t(abertos ? 'hoje.fechar' : 'hoje.corrigir') }}
              </button>
            </template>
          </div>
        </div>
        <ul v-if="abertos" class="correcao">
          <li v-for="(registro, indice) in abertos" :key="registro.id">
            <span v-if="registro.data !== data" class="apoio">{{ formatarData(registro.data) }}</span>
            <div class="registro">
              <component :is="medida.Entrada" :habito="dono" :valor="registro.valor"
                :enviando="enviando"
                :rotulo="rotuloRegistro(indice)"
                @confirmar="corrigir(registro, $event)" @cancelar="fecharCorrecao"></component>
            </div>
            <button type="button" class="discreto" :aria-disabled="enviando"
              :aria-label="t('hoje.excluir') + ': ' + rotuloRegistro(indice)"
              @click="excluir(registro)">{{ t('hoje.excluir') }}</button>
          </li>
        </ul>
        <p v-if="erro" class="mensagem" role="alert">{{ erro }}</p>
      </div>
    </li>
  `,
};
