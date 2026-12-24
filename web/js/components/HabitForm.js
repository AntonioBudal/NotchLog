// HabitForm.js — criar e editar um hábito.
// O rascunho guarda o preenchimento de todas as opções; só o que vale para a direção, o tipo e a
// frequência atuais é enviado. Campos: specs/007-ui-today-habits/data-model.md.
import {
  computed, nextTick, onMounted, reactive, ref,
} from '/vendor/vue.esm-browser.prod.js';
import { api, mensagemDe, t } from '../api.js';
import { areasVisiveis, direcoesVisiveis } from '../habits.js';
import { medidaDe, medidas } from '../measures/index.js';
import { formatarNumero, lerNumero } from '../numbers.js';
import { opcoesDeProjeto } from '../projects.js';
import HabitEmblem from './HabitEmblem.js';
import SelectBox from './SelectBox.js';

const NOME_MAX = 100;
const META_MAX = 1e9;
const FREQUENCIAS = ['diaria', 'dias_fixos', 'x_por_semana', 'x_por_mes', 'livre'];
const PERIODOS = ['dia', 'semana', 'mes'];
const SINAIS = { criar: '△', perder: '▽' };
const VEZES_MAX = { x_por_semana: 7, x_por_mes: 31 };

function abrirRascunho(habito) {
  const { frequencia, meta } = habito ?? {};
  return {
    nome: habito?.nome ?? '',
    direcao: habito?.direcao ?? direcoesVisiveis()[0] ?? 'criar',
    tipo_medida: habito?.tipo_medida ?? medidas[0].nome,
    parametros: Object.fromEntries(medidas.map((medida) => [
      medida.nome,
      medida.nome === habito?.tipo_medida
        ? medida.parametrosIniciais(habito.parametros)
        : medida.parametrosIniciais(),
    ])),
    frequencia: {
      tipo: frequencia?.tipo ?? 'diaria',
      dias: [...(frequencia?.dias ?? [])],
      vezes: String(frequencia?.vezes ?? ''),
    },
    meta: { valor: meta ? formatarNumero(meta.valor) : '', periodo: meta?.periodo ?? 'dia' },
    projeto_id: habito?.projeto_id ?? null,
  };
}

export default {
  components: { HabitEmblem, SelectBox },
  props: { habito: { type: Object, default: null } },
  emits: ['salvo', 'cancelar'],
  setup(props, { emit }) {
    const criando = props.habito === null;
    let original = null; // hábito do servidor, base do PUT

    const raiz = ref(null);
    const rascunho = ref(null);
    const travado = ref(false);
    const enviando = ref(false);
    const erro = ref(null); // {campo, texto}; campo com o caminho usado pelo servidor
    const falhaLeitura = ref(null);

    const medida = computed(() => medidaDe(rascunho.value.tipo_medida));
    const direcoes = computed(() => ['criar', 'perder'].filter((direcao) =>
      direcoesVisiveis().includes(direcao) || direcao === rascunho.value.direcao));

    // Unidade ao lado da meta, quando os parâmetros já permitem saber qual é.
    const unidadeMeta = computed(() => {
      const { meta, parametros: rascunhos } = rascunho.value;
      const { parametros } = medida.value.lerParametros(rascunhos[medida.value.nome]);
      const valor = lerNumero(meta.valor);
      return parametros ? medida.value.unidadeMeta({ parametros, meta: { valor } }) : '';
    });

    const grupoDoErro = computed(() => {
      const grupo = erro.value?.campo?.split(/[.[]/)[0];
      const comLugar = ['nome', 'direcao', 'tipo_medida', 'frequencia', 'meta'].includes(grupo)
        || (grupo === 'parametros' && medida.value.Parametros !== null)
        || (grupo === 'projeto_id' && projetos.value.length > 0);
      return comLugar ? grupo : null;
    });
    const erroParametros = computed(() => (grupoDoErro.value === 'parametros'
      ? { campo: erro.value.campo.replace(/^parametros\.?/, ''), texto: erro.value.texto }
      : null));

    // Voltar a preencher retira a indicação do campo; ela é conferida de novo ao enviar.
    function editou() {
      if (grupoDoErro.value) erro.value = null;
    }

    const descricaoTravado = computed(() => (travado.value ? 'habito-travado' : null));

    // Sem projetos, sem a lista ou com a área Projetos oculta não há campo, e o vínculo é mantido.
    const projetos = ref([]); // opções
    const projetosIlegiveis = ref(false);

    async function lerProjetos() {
      if (!areasVisiveis().includes('projetos')) return;
      projetosIlegiveis.value = false;
      try {
        projetos.value = opcoesDeProjeto((await api('GET', '/api/projects')).projetos);
      } catch {
        projetosIlegiveis.value = true;
      }
    }

    async function abrir() {
      falhaLeitura.value = null;
      if (criando) {
        rascunho.value = reactive(abrirRascunho(null));
      } else {
        try {
          const caminho = `/api/habits/${props.habito.id}`;
          const [{ habito }, { registros }] = await Promise.all([
            api('GET', caminho), api('GET', `${caminho}/entries`),
          ]);
          original = habito;
          travado.value = registros.length > 0;
          rascunho.value = reactive(abrirRascunho(habito));
        } catch (falha) {
          falhaLeitura.value = mensagemDe(falha);
          return;
        }
      }
      await nextTick();
      raiz.value?.querySelector('input')?.focus();
    }

    // {frequencia} ou {erro}
    function lerFrequencia({ tipo, dias, vezes }) {
      if (tipo === 'dias_fixos') {
        return dias.length > 0
          ? { frequencia: { tipo, dias: [...dias].sort() } }
          : { erro: { campo: 'frequencia.dias', texto: t('erro.dias') } };
      }
      if (!VEZES_MAX[tipo]) return { frequencia: { tipo } };
      const limite = { min: 1, max: VEZES_MAX[tipo] };
      const numero = lerNumero(vezes, { inteiro: true, ...limite });
      return numero === null
        ? { erro: { campo: 'frequencia.vezes', texto: t('erro.vezes', limite) } }
        : { frequencia: { tipo, vezes: numero } };
    }

    // {meta}, {} sem meta ou {erro}
    function lerMeta({ valor, periodo }, direcao) {
      if (valor.trim() === '') return {};
      // Texto intocado: o valor gravado pode ter mais casas do que a tela mostra.
      const intocada = original?.meta && valor === formatarNumero(original.meta.valor)
        && !(direcao === 'criar' && original.meta.valor === 0);
      const numero = intocada
        ? original.meta.valor
        : lerNumero(valor, { min: direcao === 'perder' ? 0 : 0.000001, max: META_MAX });
      return numero === null
        ? { erro: { campo: 'meta.valor', texto: t('erro.meta') } }
        : { meta: { valor: numero, periodo } };
    }

    // {corpo} pronto para envio ou {erro} do primeiro campo com problema.
    function montar() {
      const {
        nome, direcao, tipo_medida, parametros, frequencia, meta, projeto_id,
      } = rascunho.value;
      const limpo = nome.trim();
      if (!limpo || [...limpo].length > NOME_MAX) {
        return { erro: { campo: 'nome', texto: t('erro.nome_habito') } };
      }
      const lidos = medida.value.lerParametros(parametros[tipo_medida]);
      if (lidos.erro) {
        return { erro: { campo: `parametros.${lidos.erro.campo}`, texto: lidos.erro.texto } };
      }
      const daFrequencia = direcao === 'criar' ? lerFrequencia(frequencia) : {};
      if (daFrequencia.erro) return daFrequencia;
      const daMeta = lerMeta(meta, direcao);
      if (daMeta.erro) return daMeta;

      const { frequencia: _f, meta: _m, projeto_id: _p, ...base } = original
        ?? { preset: 'personalizado' };
      return {
        corpo: {
          ...base, nome: limpo, direcao, tipo_medida, ...lidos, ...daFrequencia, ...daMeta,
          ...(projeto_id && { projeto_id }),
        },
      };
    }

    async function mostrarErro(novo) {
      erro.value = novo;
      await nextTick();
      raiz.value?.querySelector('[aria-invalid="true"]')?.focus();
    }

    // O servidor recusou mudança travada: bloqueia, restaura só o que trava e mantém o resto.
    function travar() {
      travado.value = true;
      rascunho.value.direcao = original.direcao;
      rascunho.value.tipo_medida = original.tipo_medida;
      medida.value.travarParametros(
        rascunho.value.parametros[original.tipo_medida], original.parametros);
    }

    async function enviar() {
      if (enviando.value) return;
      const { corpo, erro: invalido } = montar();
      if (invalido) {
        await mostrarErro(invalido);
        return;
      }
      enviando.value = true;
      erro.value = null;
      try {
        const { habito } = criando
          ? await api('POST', '/api/habits', corpo)
          : await api('PUT', `/api/habits/${original.id}`, corpo);
        emit('salvo', habito);
      } catch (falha) {
        const texto = mensagemDe(falha);
        if (falha.codigo === 'habit_locked') {
          travar();
          await mostrarErro({ campo: null, texto });
        } else {
          await mostrarErro({ campo: falha.campo, texto });
        }
      } finally {
        enviando.value = false;
      }
    }

    function cancelar() {
      if (!enviando.value) emit('cancelar');
    }

    onMounted(abrir);
    lerProjetos();

    return {
      abrir, cancelar, criando, descricaoTravado, direcoes, editou, enviando, enviar, erro,
      erroParametros, falhaLeitura, FREQUENCIAS, grupoDoErro, medida, medidas, NOME_MAX, PERIODOS,
      projetos, projetosIlegiveis, raiz, rascunho, SINAIS, t, travado, unidadeMeta, VEZES_MAX,
    };
  },
  template: `
    <div v-if="falhaLeitura" class="acoes">
      <p class="mensagem" role="alert">{{ falhaLeitura }}</p>
      <button type="button" @click="abrir">{{ t('ui.tentar_novamente') }}</button>
      <button type="button" @click="cancelar">{{ t('ui.cancelar') }}</button>
    </div>
    <p v-else-if="!rascunho" role="status">{{ t('ui.carregando') }}</p>
    <form v-else ref="raiz" class="painel classico" novalidate
      :aria-label="t(criando ? 'habito.novo' : 'habito.editar')" @submit.prevent="enviar"
      @input="editou">
      <div class="mesa">
        <div class="mesa-desenho">
          <HabitEmblem :direcao="rascunho.direcao" :tipo="rascunho.tipo_medida"
            :frequencia="rascunho.frequencia.tipo" :lado="56"></HabitEmblem>
        </div>
        <div class="campo">
          <label for="habito-nome" class="marco">{{ t('habito.nome') }}</label>
          <input id="habito-nome" v-model="rascunho.nome" type="text" autocomplete="off"
            :maxlength="NOME_MAX" :aria-invalid="grupoDoErro === 'nome'"
            :aria-describedby="grupoDoErro === 'nome' ? 'erro-nome' : null">
          <p v-if="grupoDoErro === 'nome'" id="erro-nome" class="mensagem" role="alert">
            {{ erro.texto }}
          </p>
        </div>
        <fieldset :disabled="travado" :aria-describedby="descricaoTravado">
          <legend class="marco">{{ t('habito.direcao') }}</legend>
          <div class="segmentado">
            <label v-for="direcao in direcoes" :key="direcao">
              <input v-model="rascunho.direcao" type="radio" name="habito-direcao" :value="direcao">
              <span aria-hidden="true">{{ SINAIS[direcao] }}</span>
              <span>{{ t('habito.direcao_' + direcao) }}</span>
            </label>
          </div>
          <p v-if="grupoDoErro === 'direcao'" class="mensagem" role="alert">{{ erro.texto }}</p>
        </fieldset>
      </div>
      <p v-if="travado" id="habito-travado" class="apoio">{{ t('habito.travado') }}</p>

      <div class="campo">
        <label for="habito-tipo" class="marco">{{ t('habito.tipo_medida') }}</label>
        <SelectBox>
          <select id="habito-tipo" v-model="rascunho.tipo_medida" :disabled="travado"
            :aria-describedby="descricaoTravado">
            <option v-for="tipo in medidas" :key="tipo.nome" :value="tipo.nome">
              {{ t('medida.' + tipo.nome) }}
            </option>
          </select>
        </SelectBox>
        <p v-if="grupoDoErro === 'tipo_medida'" class="mensagem" role="alert">{{ erro.texto }}</p>
      </div>
      <component v-if="medida.Parametros" :is="medida.Parametros" :key="rascunho.tipo_medida"
        :rascunho="rascunho.parametros[rascunho.tipo_medida]" :travado="travado" :erro="erroParametros">
      </component>

      <template v-if="rascunho.direcao === 'criar'">
        <div class="em-linha grupo">
          <div class="campo">
            <label for="habito-frequencia" class="marco">{{ t('habito.frequencia') }}</label>
            <SelectBox>
              <select id="habito-frequencia" v-model="rascunho.frequencia.tipo">
                <option v-for="tipo in FREQUENCIAS" :key="tipo" :value="tipo">
                  {{ t('habito.frequencia_' + tipo) }}
                </option>
              </select>
            </SelectBox>
          </div>
          <div v-if="VEZES_MAX[rascunho.frequencia.tipo]" class="campo curto">
            <label for="habito-vezes">{{ t('habito.vezes') }}</label>
            <input id="habito-vezes" v-model="rascunho.frequencia.vezes" type="text"
              inputmode="numeric" autocomplete="off" class="numero"
              :aria-invalid="grupoDoErro === 'frequencia'"
              :aria-describedby="grupoDoErro === 'frequencia' ? 'erro-frequencia' : null">
          </div>
        </div>
        <fieldset v-if="rascunho.frequencia.tipo === 'dias_fixos'" class="em-linha"
          :aria-describedby="grupoDoErro === 'frequencia' ? 'erro-frequencia' : null">
          <legend>{{ t('habito.dias') }}</legend>
          <label v-for="dia in 7" :key="dia" class="opcao">
            <input v-model="rascunho.frequencia.dias" type="checkbox" :value="dia"
              :aria-invalid="grupoDoErro === 'frequencia'">
            <span>{{ t('habito.dia_' + dia) }}</span>
          </label>
        </fieldset>
        <p v-if="grupoDoErro === 'frequencia'" id="erro-frequencia" class="mensagem" role="alert">
          {{ erro.texto }}
        </p>
      </template>

      <div class="em-linha grupo">
        <div class="campo">
          <label for="habito-meta" class="marco">
            {{ t(rascunho.direcao === 'perder' ? 'habito.maximo_opcional' : 'habito.meta_opcional') }}
            <span v-if="unidadeMeta" class="literal">({{ unidadeMeta }})</span>
          </label>
          <input id="habito-meta" v-model="rascunho.meta.valor" type="text" inputmode="decimal"
            autocomplete="off" class="numero" :aria-invalid="grupoDoErro === 'meta'"
            :aria-describedby="grupoDoErro === 'meta' ? 'erro-meta' : null">
        </div>
        <div class="campo">
          <label for="habito-periodo">{{ t('habito.periodo') }}</label>
          <SelectBox>
            <select id="habito-periodo" v-model="rascunho.meta.periodo">
              <option v-for="periodo in PERIODOS" :key="periodo" :value="periodo">
                {{ t('habito.por_' + periodo) }}
              </option>
            </select>
          </SelectBox>
        </div>
        <p v-if="grupoDoErro === 'meta'" id="erro-meta" class="mensagem" role="alert">
          {{ erro.texto }}
        </p>
      </div>

      <div v-if="projetos.length > 0" class="campo">
        <label for="habito-projeto" class="marco">{{ t('projeto.titulo') }}</label>
        <SelectBox>
          <select id="habito-projeto" v-model="rascunho.projeto_id"
            :aria-invalid="grupoDoErro === 'projeto_id'"
            :aria-describedby="grupoDoErro === 'projeto_id' ? 'erro-projeto' : null">
            <option :value="null">{{ t('projeto.nenhum') }}</option>
            <option v-for="opcao in projetos" :key="opcao.id" :value="opcao.id">
              {{ opcao.texto }}
            </option>
          </select>
        </SelectBox>
        <p v-if="grupoDoErro === 'projeto_id'" id="erro-projeto" class="mensagem" role="alert">
          {{ erro.texto }}
        </p>
      </div>
      <p v-if="projetosIlegiveis" class="apoio" role="status">{{ t('projeto.lista_ilegivel') }}</p>

      <p v-if="erro && !grupoDoErro" class="mensagem" role="alert">{{ erro.texto }}</p>
      <div class="acoes">
        <button type="submit" class="principal" :aria-disabled="enviando">
          {{ t(criando ? 'habito.criar' : 'ui.salvar') }}
        </button>
        <button type="button" :aria-disabled="enviando" @click="cancelar">
          {{ t('ui.cancelar') }}
        </button>
      </div>
    </form>
  `,
};
