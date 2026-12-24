// estruturado.js — tipo `estruturado`: cada registro é uma sessão, uma lista de itens com nome e
// um valor por campo. Os campos são definidos no hábito; os ocultos não são pedidos, e os valores
// que já tinham são mantidos na correção.
import { computed, nextTick, reactive, ref, useId } from '/vendor/vue.esm-browser.prod.js';
import { t } from '../api.js';
import SelectBox from '../components/SelectBox.js';
import { formatarNumero, lerNumero } from '../numbers.js';

const ITENS_MAX = 100;
const CAMPOS_MAX = 16;
const NUMERO = { min: 0, max: 1e9 };

let sequencia = 0; // chaves de v-for para o que ainda não tem id

const ativos = (parametros) => parametros.campos.filter((campo) => !campo.oculto);
const valorDe = (item, nome) => (Object.hasOwn(item.valores, nome) ? item.valores[nome] : undefined);

function textoDe(item, { nome, tipo }) {
  const valor = valorDe(item, nome);
  if (valor === undefined) return '';
  return tipo === 'numero' ? formatarNumero(valor) : valor;
}

// Rascunho de um item. `textos` é um Map porque nome de campo é livre (até "__proto__").
function abrirItem(original, campos) {
  sequencia += 1;
  return {
    chave: sequencia,
    nome: original.nome,
    original,
    textos: new Map(campos.map((campo) => [campo.nome, textoDe(original, campo)])),
  };
}

const novoItem = (campos) => abrirItem({ nome: '', valores: {} }, campos);

const Entrada = {
  props: {
    habito: { type: Object, required: true },
    valor: { default: undefined },
    enviando: Boolean,
    embutida: Boolean, // quem usa tem o próprio Salvar e lê o valor por ler()
    rotulo: { type: String, required: true },
  },
  emits: ['confirmar', 'cancelar'],
  setup(props, { emit, expose }) {
    const correcao = props.valor !== undefined;
    const id = useId();
    const raiz = ref(null);
    const campos = computed(() => ativos(props.habito.parametros));
    const itens = ref([]);
    const aberta = ref(correcao);
    const erro = ref(null); // {chave, campo: nome do campo ou null (nome do item), texto}

    const focar = async (seletor) => {
      await nextTick();
      raiz.value?.querySelector(seletor)?.focus();
    };

    function limpar() {
      erro.value = null;
      aberta.value = correcao;
      itens.value = correcao
        ? props.valor.itens.map((item) => abrirItem(item, campos.value))
        : [novoItem(campos.value)];
    }

    function abrir() {
      aberta.value = true;
      focar('input');
    }

    function acrescentar() {
      if (itens.value.length >= ITENS_MAX) return;
      itens.value.push(novoItem(campos.value));
      focar('fieldset:last-of-type input');
    }

    function retirar(indice) {
      itens.value.splice(indice, 1);
      erro.value = null;
      focar('fieldset:last-of-type input');
    }

    function lerItem(item) {
      const nome = item.nome.trim();
      if (!nome) throw { chave: item.chave, campo: null, texto: t('erro.item_nome') };
      const valores = new Map(Object.entries(item.original.valores));
      for (const campo of campos.value) {
        const texto = item.textos.get(campo.nome) ?? '';
        if (texto === textoDe(item.original, campo)) continue; // sem mudança: valor intacto
        if (texto.trim() === '') {
          valores.delete(campo.nome);
        } else if (campo.tipo === 'numero') {
          const numero = lerNumero(texto, NUMERO);
          if (numero === null) {
            throw { chave: item.chave, campo: campo.nome, texto: t('erro.valor') };
          }
          valores.set(campo.nome, numero);
        } else {
          valores.set(campo.nome, texto.trim());
        }
      }
      return { nome, valores: Object.fromEntries(valores) };
    }

    // {valor}, ou null depois de indicar e focar o erro.
    function ler() {
      try {
        const valor = { itens: itens.value.map(lerItem) };
        erro.value = null;
        return { valor };
      } catch (falha) {
        if (!falha.texto) throw falha;
        erro.value = falha;
        focar('[aria-invalid="true"]');
        return null;
      }
    }

    function confirmar() {
      if (props.enviando) return;
      const lido = ler();
      if (lido) emit('confirmar', lido.valor);
    }

    // Embutido, o formulário não tem botão de envio, e Enter não o enviaria.
    function aoTeclar(evento) {
      if (!props.embutida || !evento.target.matches('input')) return;
      evento.preventDefault();
      if (!props.enviando) emit('confirmar');
    }

    async function cancelar() {
      limpar();
      emit('cancelar');
      if (!correcao) focar('button');
    }

    const invalido = (item, campo) =>
      erro.value?.chave === item.chave && erro.value.campo === campo;

    limpar();
    expose({ ler, limpar });
    return {
      aberta, abrir, acrescentar, aoTeclar, campos, cancelar, confirmar, correcao, erro, id, invalido,
      itens, ITENS_MAX, raiz, retirar, t,
    };
  },
  template: `
    <div ref="raiz" class="sessao">
      <button v-if="!aberta" type="button" :aria-disabled="enviando" @click="abrir"
        :aria-label="t('medida.nova_sessao') + ': ' + rotulo">{{ t('medida.nova_sessao') }}</button>
      <form v-else novalidate class="sessao-aberta" :aria-label="rotulo" @submit.prevent="confirmar"
        @keydown.esc.prevent="cancelar" @keydown.enter="aoTeclar" @input="erro = null">
        <fieldset v-for="(item, indice) in itens" :key="item.chave" class="em-linha grupo">
          <legend>{{ t('medida.item', { numero: indice + 1 }) }}</legend>
          <div class="campo largo">
            <label :for="id + '-' + item.chave">{{ t('medida.item_nome') }}</label>
            <input :id="id + '-' + item.chave" v-model="item.nome" type="text" autocomplete="off"
              maxlength="100" :aria-invalid="invalido(item, null)"
              :aria-describedby="invalido(item, null) ? id + '-erro' : null">
          </div>
          <div v-for="(campo, n) in campos" :key="campo.nome" class="campo"
            :class="campo.tipo === 'numero' ? 'curto' : 'largo'">
            <label :for="id + '-' + item.chave + '-' + n" class="literal">
              {{ campo.nome }}<template v-if="campo.unidade"> ({{ campo.unidade }})</template>
            </label>
            <input :id="id + '-' + item.chave + '-' + n" type="text" autocomplete="off"
              :inputmode="campo.tipo === 'numero' ? 'decimal' : 'text'"
              :maxlength="campo.tipo === 'numero' ? 20 : 200" :value="item.textos.get(campo.nome)"
              :aria-invalid="invalido(item, campo.nome)"
              :aria-describedby="invalido(item, campo.nome) ? id + '-erro' : null"
              @input="item.textos.set(campo.nome, $event.target.value)">
          </div>
          <button v-if="itens.length > 1" type="button" class="discreto" @click="retirar(indice)"
            :aria-label="t('medida.retirar_item') + ' ' + (indice + 1)">
            {{ t('medida.retirar_item') }}
          </button>
          <p v-if="erro?.chave === item.chave" :id="id + '-erro'" class="mensagem" role="alert">
            {{ erro.texto }}
          </p>
        </fieldset>
        <div class="acoes">
          <button v-if="!embutida" type="submit" :aria-disabled="enviando">
            {{ t(correcao ? 'ui.salvar' : 'medida.registrar') }}
          </button>
          <button v-if="itens.length < ITENS_MAX" type="button" @click="acrescentar">
            {{ t('medida.acrescentar_item') }}
          </button>
          <button v-if="!embutida" type="button" class="discreto" @click="cancelar">
            {{ t('ui.cancelar') }}
          </button>
        </div>
      </form>
    </div>
  `,
};

// Rascunho de um campo. `original` é o nome gravado, ou null no que ainda não foi enviado.
function abrirCampo({ nome = '', tipo = 'numero', unidade = '', oculto = false } = {}, original = null) {
  sequencia += 1;
  return { chave: sequencia, nome, tipo, unidade, oculto, original };
}

const Parametros = {
  components: { SelectBox },
  props: {
    rascunho: { type: Object, required: true },
    travado: Boolean,
    erro: { type: Object, default: null },
  },
  setup(props) {
    const raiz = ref(null);
    // "campos[2].nome" → {indice: 2, parte: 'nome'}; índice −1: a lista inteira.
    const local = computed(() => {
      const partes = /^campos\[(\d+)\](?:\.(\w+))?/.exec(props.erro?.campo ?? '');
      return partes ? { indice: Number(partes[1]), parte: partes[2] } : { indice: -1 };
    });
    const preso = (campo) => props.travado && campo.original !== null;
    const invalido = (indice, parte) =>
      props.erro !== null && local.value.indice === indice && local.value.parte === parte;
    const descricao = (indice, campo) => {
      if (props.erro && local.value.indice === indice) return 'erro-campos';
      return preso(campo) ? 'habito-travado' : null;
    };

    async function focar(indice, seletor) {
      await nextTick();
      raiz.value?.querySelectorAll('fieldset')[indice]?.querySelector(seletor)?.focus();
    }

    function acrescentar() {
      props.rascunho.campos.push(abrirCampo());
      focar(props.rascunho.campos.length - 1, 'input');
    }

    function retirar(indice) {
      props.rascunho.campos.splice(indice, 1);
      focar(Math.max(0, indice - 1), 'input');
    }

    function mover(indice, passo) {
      const { campos } = props.rascunho;
      const novo = indice + passo;
      campos.splice(novo, 0, ...campos.splice(indice, 1));
      // Na ponta da lista, o botão usado fica desabilitado: o foco vai para o outro.
      const sobe = passo < 0 ? novo > 0 : novo === campos.length - 1;
      focar(novo, sobe ? '.subir' : '.descer');
    }

    return {
      acrescentar, CAMPOS_MAX, descricao, invalido, local, mover, preso, raiz, retirar, t,
    };
  },
  template: `
    <div ref="raiz" class="definicao">
      <p class="rotulo">{{ t('medida.campos') }}</p>
      <fieldset v-for="(campo, indice) in rascunho.campos" :key="campo.chave"
        class="em-linha grupo">
        <legend>{{ t('medida.campo', { numero: indice + 1 }) }}</legend>
        <div class="campo largo">
          <label :for="'campo-nome-' + campo.chave">{{ t('medida.campo_nome') }}</label>
          <input :id="'campo-nome-' + campo.chave" v-model="campo.nome" type="text" maxlength="50"
            autocomplete="off" :readonly="preso(campo)" :aria-invalid="invalido(indice, 'nome')"
            :aria-describedby="descricao(indice, campo)">
        </div>
        <div class="campo">
          <label :for="'campo-tipo-' + campo.chave">{{ t('medida.campo_tipo') }}</label>
          <SelectBox>
            <select :id="'campo-tipo-' + campo.chave" v-model="campo.tipo" :disabled="preso(campo)"
              :aria-describedby="descricao(indice, campo)">
              <option value="numero">{{ t('medida.campo_numero') }}</option>
              <option value="texto">{{ t('medida.campo_texto') }}</option>
            </select>
          </SelectBox>
        </div>
        <div v-if="campo.tipo === 'numero'" class="campo">
          <label :for="'campo-unidade-' + campo.chave">{{ t('medida.unidade_opcional') }}</label>
          <input :id="'campo-unidade-' + campo.chave" v-model="campo.unidade" type="text"
            maxlength="32" autocomplete="off" :readonly="preso(campo)"
            :aria-invalid="invalido(indice, 'unidade')" :aria-describedby="descricao(indice, campo)">
        </div>
        <div class="acoes">
          <label class="opcao">
            <input v-model="campo.oculto" type="checkbox">
            <span>{{ t('medida.campo_oculto') }}</span>
          </label>
          <button type="button" class="discreto subir" :disabled="indice === 0"
            :aria-label="t('ui.subir') + ': ' + t('medida.campo', { numero: indice + 1 })"
            @click="mover(indice, -1)">{{ t('ui.subir') }}</button>
          <button type="button" class="discreto descer"
            :disabled="indice === rascunho.campos.length - 1"
            :aria-label="t('ui.descer') + ': ' + t('medida.campo', { numero: indice + 1 })"
            @click="mover(indice, 1)">{{ t('ui.descer') }}</button>
          <button v-if="!preso(campo) && rascunho.campos.length > 1" type="button" class="discreto"
            :aria-label="t('medida.retirar_campo') + ': ' + t('medida.campo', { numero: indice + 1 })"
            @click="retirar(indice)">{{ t('medida.retirar_campo') }}</button>
        </div>
        <p v-if="erro && local.indice === indice" id="erro-campos" class="mensagem" role="alert">
          {{ erro.texto }}
        </p>
      </fieldset>
      <p v-if="erro && local.indice === -1" class="mensagem" role="alert">{{ erro.texto }}</p>
      <button v-if="rascunho.campos.length < CAMPOS_MAX" type="button" @click="acrescentar">
        {{ t('medida.acrescentar_campo') }}
      </button>
    </div>
  `,
};

function formatarItem(item, parametros) {
  const partes = [];
  for (const campo of ativos(parametros)) {
    const texto = textoDe(item, campo);
    if (texto === '') continue;
    if (campo.unidade) partes.push(`${texto} ${campo.unidade}`);
    else partes.push(campo.tipo === 'numero' ? `${campo.nome} ${texto}` : texto);
  }
  return partes.length > 0 ? `${item.nome} (${partes.join(', ')})` : item.nome;
}

const formatar = (sessao, parametros) =>
  sessao.itens.map((item) => formatarItem(item, parametros)).join('; ');

const formatarDia = (sessoes, parametros) =>
  (sessoes ?? []).map((sessao) => formatar(sessao, parametros)).join(' / ');

export default {
  nome: 'estruturado',
  registroUnico: false,
  corrigivel: true,
  Entrada,
  Parametros,
  parametrosIniciais: (parametros) => reactive({
    campos: parametros
      ? parametros.campos.map((campo) => abrirCampo(campo, campo.nome))
      : [abrirCampo()],
  }),
  // Devolve os campos gravados ao que eram, sem tocar em ordem, `oculto` nem campos novos.
  travarParametros(rascunho, { campos }) {
    for (const gravado of campos) {
      const campo = rascunho.campos.find(({ original }) => original === gravado.nome);
      if (campo) {
        Object.assign(campo, {
          nome: gravado.nome, tipo: gravado.tipo, unidade: gravado.unidade ?? '',
        });
      } else {
        rascunho.campos.push(abrirCampo(gravado, gravado.nome));
      }
    }
  },
  lerParametros(rascunho) {
    const campos = [];
    if (rascunho.campos.length < 1 || rascunho.campos.length > CAMPOS_MAX) {
      return { erro: { campo: 'campos', texto: t('erro.campos') } };
    }
    for (const [indice, { nome, tipo, unidade, oculto }] of rascunho.campos.entries()) {
      const limpo = nome.trim();
      const repetido = campos.some((campo) => campo.nome === limpo);
      if (!limpo || repetido) {
        return {
          erro: {
            campo: `campos[${indice}].nome`,
            texto: t(repetido ? 'erro.campo_repetido' : 'erro.campo_nome'),
          },
        };
      }
      const campo = { nome: limpo, tipo, oculto };
      if (tipo === 'numero' && unidade.trim()) campo.unidade = unidade.trim();
      campos.push(campo);
    }
    return { parametros: { campos } };
  },
  formatar,
  formatarDia,
  unidadeMeta: ({ meta }) => t(meta.valor === 1 ? 'medida.sessao' : 'medida.sessoes'),
  // Gráficos: specs/008-ui-charts-svg/contracts/ui.md.
  casas: 6,
  inteiro: true,
  magnitude: ({ registros }) => registros,
  faixa: () => null,
  textoDia: ({ valor }, { parametros }) => formatarDia(valor, parametros),
  camposSerie: (parametros) => ativos(parametros)
    .filter(({ tipo }) => tipo === 'numero')
    .map(({ nome, unidade }) => ({ nome, unidade })),
  // A meta conta sessões: não se compara a um campo.
  metaNaSerie: ({ meta }, periodo, campo) => campo === null && meta?.periodo === periodo,
};
