// RawListView.js — lista crua: todos os registros, do mais recente ao mais antigo, com filtro por
// datas, edição e exclusão na própria linha. Uma linha por vez fica aberta.
import {
  computed, nextTick, ref, watch,
} from '/vendor/vue.esm-browser.prod.js';
import {
  api, desatualizado, mensagemDe, pausa, t,
} from '../api.js';
import ConfirmDialog from '../components/ConfirmDialog.js';
import DossierField from '../components/DossierField.js';
import { dataLocal, dataValida } from '../dates.js';
import { medidaDe } from '../measures/index.js';
import { usarConsulta } from './consulta.js';

const POR_VEZ = 200;
const NOTA_MAX = 2000;

export default {
  components: { ConfirmDialog, DossierField },
  props: {
    habito: { type: Object, required: true },
    hoje: { type: String, required: true },
    versao: { type: Number, required: true },
  },
  emits: ['gravado', 'desatualizado'],
  setup(props, { emit }) {
    const raiz = ref(null);
    const medida = computed(() => medidaDe(props.habito.tipo_medida));
    const corrigivel = computed(() => medida.value.corrigivel); // `feito` só tem data e nota

    /* ----------------------------------- leitura ----------------------------------- */

    const aplicado = ref({ from: '', to: '' });
    const { dados, erro, ler } = usarConsulta(() => {
      const busca = new URLSearchParams(Object.entries(aplicado.value).filter(([, data]) => data));
      return `/api/habits/${props.habito.id}/entries${busca.size > 0 ? `?${busca}` : ''}`;
    }, () => props.versao);

    const visiveis = ref(POR_VEZ);
    const total = computed(() => dados.value.registros.length);
    const linhas = computed(() => dados.value.registros.slice(0, visiveis.value)
      .map((registro) => {
        const feitoEm = dataLocal(new Date(registro.momento_do_registro));
        return {
          registro,
          valor: medida.value.formatar(registro.valor, props.habito.parametros),
          feitoEm: feitoEm === registro.data ? null : feitoEm,
        };
      }));
    const contagem = computed(() => {
      if (total.value > visiveis.value) {
        return t('historico.visiveis', { visiveis: visiveis.value, total: total.value });
      }
      return total.value === 1
        ? t('historico.registro') : t('historico.registros', { total: total.value });
    });

    async function mostrarMais() {
      const primeira = visiveis.value;
      visiveis.value += POR_VEZ;
      await nextTick();
      raiz.value?.querySelectorAll('.registro-linha')[primeira]?.querySelector('button')?.focus();
    }

    /* ----------------------------------- filtro ------------------------------------ */

    const inicio = ref(null); // os campos: só o elemento sabe se há uma data pela metade
    const fim = ref(null);
    const erroFiltro = ref(null); // {campo, texto}
    const invalido = (campo) => campo.validity.badInput || (campo.value !== '' && !dataValida(campo.value));

    function filtrar() {
      const errado = [inicio.value, fim.value].find(invalido);
      const from = inicio.value.value;
      const to = fim.value.value;
      if (errado) {
        erroFiltro.value = {
          campo: errado === inicio.value ? 'inicio' : 'fim', texto: t('erro.data'),
        };
        errado.focus();
        return;
      }
      if (from && to && from > to) {
        erroFiltro.value = { campo: 'inicio', texto: t('erro.intervalo_datas') };
        inicio.value.focus();
        return;
      }
      erroFiltro.value = null;
      aberta.value = null;
      visiveis.value = POR_VEZ;
      aplicado.value = { from, to };
    }

    function limpar() {
      inicio.value.value = '';
      fim.value.value = '';
      filtrar();
    }

    /* ------------------------------ edição e exclusão ------------------------------ */

    // {registro, valor, modo: 'editar' ou 'excluir', data, nota, erro, erroData}, ou null.
    const aberta = ref(null);
    const enviando = ref(false);
    const entrada = ref(null); // Entrada montada na linha em edição

    const focar = async (seletor) => {
      await nextTick();
      raiz.value?.querySelector(seletor)?.focus();
    };

    function abrir({ registro, valor }, modo) {
      if (enviando.value) return;
      aberta.value = {
        registro, valor, modo, data: registro.data, nota: registro.nota ?? '', erro: null,
        erroData: null,
      };
      focar(modo === 'editar' ? '.edicao input' : '.confirmacao .cancelar');
    }

    // O foco volta à linha do registro ou, se ela saiu, à que ocupou o lugar dela.
    async function fechar(id = aberta.value.registro.id, posicao = 0) {
      aberta.value = null;
      await nextTick();
      if (document.activeElement && document.activeElement !== document.body) return;
      const itens = [...(raiz.value?.querySelectorAll('.registro-linha') ?? [])];
      const linha = itens.find((item) => item.dataset.id === id)
        ?? itens[Math.min(posicao, itens.length - 1)];
      (linha?.querySelector('button') ?? raiz.value?.querySelector('.filtro input'))?.focus();
    }

    function cancelar() {
      if (!enviando.value) fechar();
    }

    // Espera a visualização ser relida (ou a leitura falhar) depois que a página muda `versao`.
    function releitura() {
      const antes = dados.value;
      return new Promise((pronto) => {
        const parar = watch(() => dados.value !== antes || erro.value !== null, (chegou) => {
          if (!chegou) return;
          parar();
          pronto();
        });
      });
    }

    async function gravar(pedido, texto) {
      if (enviando.value) return;
      enviando.value = true;
      const linha = aberta.value;
      linha.erro = null;
      const { id } = linha.registro;
      const posicao = dados.value.registros.findIndex((registro) => registro.id === id);
      let evento = 'gravado';
      let aviso = texto;
      try {
        await pedido();
      } catch (falha) {
        if (!desatualizado(falha)) {
          linha.erro = mensagemDe(falha);
          enviando.value = false;
          return;
        }
        evento = 'desatualizado';
        aviso = mensagemDe(falha);
      }
      const relida = releitura();
      emit(evento, aviso);
      await Promise.all([relida.then(() => fechar(id, posicao)), pausa()]);
      enviando.value = false;
    }

    const limiteData = computed(() => {
      const { data } = aberta.value.registro;
      return data > props.hoje ? data : props.hoje; // gravada em um fuso à frente
    });

    // O PUT substitui os três campos: o que não foi mexido vai como estava.
    function salvar() {
      if (enviando.value) return;
      const { registro, data, nota } = aberta.value;
      aberta.value.erroData = null;
      if (!dataValida(data) || (data > props.hoje && data !== registro.data)) {
        aberta.value.erroData = t('hoje.outra_data_invalida');
        raiz.value.querySelector('.edicao input[type="date"]').focus();
        return;
      }
      const lido = medida.value.corrigivel ? entrada.value.ler() : { valor: registro.valor };
      if (!lido) return;
      const corpo = { data, valor: lido.valor, ...(nota.trim() && { nota }) };
      gravar(() => api('PUT', `/api/entries/${registro.id}`, corpo),
        t('historico.corrigido', { data }));
    }

    function excluir() {
      const { registro } = aberta.value;
      gravar(() => api('DELETE', `/api/entries/${registro.id}`),
        t('historico.excluido', { data: registro.data }));
    }

    const rotulo = ({ registro, valor }) =>
      t('historico.rotulo_registro', { data: registro.data, valor });

    return {
      aberta, abrir, cancelar, contagem, corrigivel, dados, enviando, entrada, erro, erroFiltro, excluir,
      filtrar, fim, inicio, ler, limiteData, limpar, linhas, medida, mostrarMais, NOTA_MAX, raiz,
      rotulo, salvar, t, total, visiveis,
      guardarEntrada(componente) { entrada.value = componente; },
      filtrado: computed(() => Boolean(aplicado.value.from || aplicado.value.to)),
    };
  },
  template: `
    <div ref="raiz" class="visualizacao">
      <form class="em-linha grupo filtro" novalidate @submit.prevent="filtrar"
        @input="erroFiltro = null">
        <div class="campo curto">
          <label for="filtro-inicio">{{ t('historico.inicio') }}</label>
          <input id="filtro-inicio" ref="inicio" type="date" class="numero"
            :aria-invalid="erroFiltro?.campo === 'inicio'"
            :aria-describedby="erroFiltro ? 'erro-filtro' : null">
        </div>
        <div class="campo curto">
          <label for="filtro-fim">{{ t('historico.fim') }}</label>
          <input id="filtro-fim" ref="fim" type="date" class="numero"
            :aria-invalid="erroFiltro?.campo === 'fim'"
            :aria-describedby="erroFiltro ? 'erro-filtro' : null">
        </div>
        <button type="submit">{{ t('historico.filtrar') }}</button>
        <button type="button" class="discreto" @click="limpar">{{ t('historico.limpar') }}</button>
        <p v-if="erroFiltro" id="erro-filtro" class="mensagem" role="alert">{{ erroFiltro.texto }}</p>
      </form>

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
        <p v-if="total === 0" class="vazio" role="status">
          {{ t(filtrado ? 'historico.sem_dados' : 'historico.nenhum') }}
        </p>
        <template v-else>
          <p class="apoio numero" role="status">{{ contagem }}</p>
          <ul class="linhas">
            <li v-for="linha in linhas" :key="linha.registro.id" class="linha registro-linha"
              :data-id="linha.registro.id">
              <div v-if="aberta?.modo === 'editar' && aberta.registro.id === linha.registro.id"
                class="edicao" role="group" :aria-label="t('habito.editar') + ': ' + rotulo(aberta)">
                <div class="campo curto">
                  <label for="edicao-data">{{ t('historico.data') }}</label>
                  <input id="edicao-data" v-model="aberta.data" type="date" class="numero"
                    :max="limiteData" :aria-invalid="aberta.erroData !== null"
                    :aria-describedby="aberta.erroData ? 'erro-edicao-data' : null"
                    @keydown.enter.prevent="salvar" @keydown.esc.prevent="cancelar">
                </div>
                <p v-if="aberta.erroData" id="erro-edicao-data" class="mensagem" role="alert">
                  {{ aberta.erroData }}
                </p>
                <component v-if="corrigivel" :is="medida.Entrada" :ref="guardarEntrada"
                  embutida :habito="habito" :valor="aberta.registro.valor" :enviando="enviando"
                  :rotulo="rotulo(aberta)" @confirmar="salvar" @cancelar="cancelar"></component>
                <div class="campo">
                  <DossierField campo="edicao-nota" :rotulo="t('historico.nota')"
                    :texto="aberta.nota" :max="NOTA_MAX">
                    <textarea id="edicao-nota" v-model="aberta.nota" rows="3" :maxlength="NOTA_MAX"
                      @keydown.esc.prevent="cancelar"></textarea>
                  </DossierField>
                </div>
                <p v-if="aberta.erro" class="mensagem" role="alert">{{ aberta.erro }}</p>
                <div class="acoes">
                  <button type="button" class="principal" :aria-disabled="enviando" @click="salvar">
                    {{ t('ui.salvar') }}
                  </button>
                  <button type="button" class="discreto" :aria-disabled="enviando"
                    @click="cancelar">{{ t('ui.cancelar') }}</button>
                </div>
              </div>
              <template v-else>
                <div class="linha-topo">
                  <div class="linha-texto">
                    <span class="numero">
                      <span class="apoio">{{ t('historico.dia') }}</span>
                      <time :datetime="linha.registro.data">{{ ' ' + linha.registro.data }}</time>
                    </span>
                    <span class="numero valor">{{ linha.valor }}</span>
                    <span v-if="linha.feitoEm" class="apoio numero">
                      {{ t('historico.registrado_em', { data: linha.feitoEm }) }}
                    </span>
                  </div>
                  <div class="linha-controles">
                    <button type="button" class="discreto" :aria-disabled="enviando"
                      :aria-label="t('habito.editar') + ': ' + rotulo(linha)"
                      @click="abrir(linha, 'editar')">{{ t('habito.editar') }}</button>
                    <button type="button" class="discreto" :aria-disabled="enviando"
                      :aria-label="t('hoje.excluir') + ': ' + rotulo(linha)"
                      @click="abrir(linha, 'excluir')">{{ t('hoje.excluir') }}</button>
                  </div>
                </div>
                <p v-if="linha.registro.nota" class="nota">{{ linha.registro.nota }}</p>
                <ConfirmDialog v-if="aberta?.registro.id === linha.registro.id"
                  rotulo="confirmar-exclusao" @cancelar="cancelar">
                  <p id="confirmar-exclusao" class="numero">
                    {{ t('historico.confirmar_exclusao', { data: linha.registro.data, valor: linha.valor }) }}
                  </p>
                  <p v-if="aberta.erro" class="mensagem" role="alert">{{ aberta.erro }}</p>
                  <div class="acoes">
                    <button type="button" class="destrutivo" :aria-disabled="enviando"
                      @click="excluir">{{ t('hoje.excluir') }}</button>
                    <button type="button" class="cancelar" :aria-disabled="enviando"
                      @click="cancelar">{{ t('ui.cancelar') }}</button>
                  </div>
                </ConfirmDialog>
              </template>
            </li>
          </ul>
          <div v-if="total > visiveis" class="acoes">
            <button type="button" @click="mostrarMais">{{ t('historico.mostrar_mais') }}</button>
          </div>
        </template>
      </template>
    </div>
  `,
};
