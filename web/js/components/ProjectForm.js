// ProjectForm.js — criar e editar um projeto.
// Na edição, só os campos que a pessoa mudou substituem os do servidor, lidos de novo antes do
// envio; o status vai sempre como está lá.
import {
  nextTick, onMounted, reactive, ref,
} from '/vendor/vue.esm-browser.prod.js';
import { api, mensagemDe, t } from '../api.js';
import { dataLocal, dataValida } from '../dates.js';
import Divider from './Divider.js';
import DossierField from './DossierField.js';

const NOME_MAX = 100;
const ESCOPO_MAX = 4000;
const DATAS = ['inicio', 'prazo'];
const CAMPOS = ['nome', 'escopo', ...DATAS];

export default {
  components: { Divider, DossierField },
  props: { projeto: { type: Object, default: null } },
  emits: ['salvo', 'cancelar'],
  setup(props, { emit }) {
    const criando = props.projeto === null;
    const { nome, escopo, inicio, prazo } = props.projeto
      ?? { nome: '', escopo: '', inicio: dataLocal(), prazo: '' };
    const inicial = { nome, escopo, inicio, prazo };

    const raiz = ref(null);
    const rascunho = reactive({ ...inicial });
    const enviando = ref(false);
    const erro = ref(null); // {campo, texto}; campo null é mostrado no fim do formulário

    const campoDe = (id) => raiz.value.querySelector(`#projeto-${id}`);
    onMounted(() => campoDe('nome').focus());

    const comTamanho = (texto, max) => texto.length > 0 && [...texto].length <= max;

    // {campos} aparados ou {erro} do primeiro campo com problema.
    function lerCampos() {
      const campos = {
        ...rascunho, nome: rascunho.nome.trim(), escopo: rascunho.escopo.trim(),
      };
      const recusar = (campo, chave) => ({ erro: { campo, texto: t(chave) } });
      if (!comTamanho(campos.nome, NOME_MAX)) return recusar('nome', 'erro.nome_habito');
      if (!comTamanho(campos.escopo, ESCOPO_MAX)) return recusar('escopo', 'erro.escopo');
      const errada = DATAS.find((data) => !dataValida(campos[data]));
      if (errada) return recusar(errada, 'erro.data');
      if (campos.prazo < campos.inicio) return recusar('prazo', 'erro.prazo');
      return { campos };
    }

    async function mostrarErro(novo) {
      erro.value = novo;
      await nextTick();
      raiz.value?.querySelector('[aria-invalid="true"]')?.focus();
    }

    async function editar(campos) {
      const caminho = `/api/projects/${props.projeto.id}`;
      const { projeto: atual } = await api('GET', caminho);
      const corpo = { status: atual.status };
      for (const campo of CAMPOS) {
        corpo[campo] = campos[campo] === inicial[campo] ? atual[campo] : campos[campo];
      }
      return api('PUT', caminho, corpo);
    }

    async function enviar() {
      if (enviando.value) return;
      const { campos, erro: invalido } = lerCampos();
      if (invalido) {
        await mostrarErro(invalido);
        return;
      }
      enviando.value = true;
      erro.value = null;
      try {
        const { projeto } = criando
          ? await api('POST', '/api/projects', campos) : await editar(campos);
        emit('salvo', projeto);
      } catch (falha) {
        const campo = CAMPOS.includes(falha.campo) ? falha.campo : null;
        await mostrarErro({ campo, texto: mensagemDe(falha) });
      } finally {
        enviando.value = false;
      }
    }

    function cancelar() {
      if (!enviando.value) emit('cancelar');
    }

    return {
      cancelar, criando, DATAS, enviando, enviar, erro, ESCOPO_MAX, NOME_MAX, raiz, rascunho, t,
      // Voltar a preencher retira a indicação do campo; ela é conferida de novo ao enviar.
      editou() { if (erro.value?.campo) erro.value = null; },
      descrito: (campo) => (erro.value?.campo === campo ? `erro-projeto-${campo}` : null),
    };
  },
  template: `
    <form ref="raiz" class="painel" novalidate
      :aria-label="t(criando ? 'projeto.novo' : 'projeto.editar')" @submit.prevent="enviar"
      @input="editou" @keydown.esc.prevent="cancelar">
      <div class="campo">
        <label for="projeto-nome">{{ t('projeto.nome') }}</label>
        <input id="projeto-nome" v-model="rascunho.nome" type="text" autocomplete="off"
          :maxlength="NOME_MAX" :aria-invalid="erro?.campo === 'nome'"
          :aria-describedby="descrito('nome')">
        <p v-if="erro?.campo === 'nome'" id="erro-projeto-nome" class="mensagem" role="alert">
          {{ erro.texto }}
        </p>
      </div>
      <div class="campo">
        <DossierField campo="projeto-escopo" :rotulo="t('projeto.escopo')" :texto="rascunho.escopo"
          :max="ESCOPO_MAX">
          <textarea id="projeto-escopo" v-model="rascunho.escopo" rows="5" :maxlength="ESCOPO_MAX"
            :aria-invalid="erro?.campo === 'escopo'" :aria-describedby="descrito('escopo')"></textarea>
        </DossierField>
        <p v-if="erro?.campo === 'escopo'" id="erro-projeto-escopo" class="mensagem" role="alert">
          {{ erro.texto }}
        </p>
      </div>
      <div class="em-linha grupo">
        <div v-for="data in DATAS" :key="data" class="campo curto">
          <label :for="'projeto-' + data">{{ t('projeto.' + data) }}</label>
          <input :id="'projeto-' + data" v-model="rascunho[data]" type="date" class="numero"
            :aria-invalid="erro?.campo === data" :aria-describedby="descrito(data)">
        </div>
        <p v-if="DATAS.includes(erro?.campo)" :id="'erro-projeto-' + erro.campo" class="mensagem"
          role="alert">{{ erro.texto }}</p>
      </div>
      <p v-if="erro && !erro.campo" class="mensagem" role="alert">{{ erro.texto }}</p>
      <Divider></Divider>
      <div class="acoes">
        <button type="submit" class="principal" :aria-disabled="enviando">
          {{ t(criando ? 'projeto.criar' : 'ui.salvar') }}
        </button>
        <button type="button" :aria-disabled="enviando" @click="cancelar">
          {{ t('ui.cancelar') }}
        </button>
      </div>
    </form>
  `,
};
