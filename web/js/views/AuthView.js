// AuthView.js — entrada e criação de conta (propriedade modo: 'entrar' ou 'cadastro').
// A mesma instância serve aos dois modos, para manter o nome digitado ao alternar.
import { nextTick, ref, watch } from '/vendor/vue.esm-browser.prod.js';
import { abrirSessao, api, mensagemDe, sessao, t } from '../api.js';
import { irPara } from '../router.js';

// Campo do formulário a que cada código de erro se refere.
const CAMPO = {
  invalid_credentials: 'senha',
  invalid_password: 'senha',
  invalid_username: 'usuario',
  username_taken: 'usuario',
};

export default {
  props: { modo: { type: String, required: true } },
  setup(props) {
    const usuario = ref('');
    const senha = ref('');
    const enviando = ref(false);
    const erro = ref(null); // {campo: 'usuario' | 'senha' | null, texto}
    // Entrada aceita, mas configuração não lida: só essa leitura é repetida.
    const faltaSessao = ref(false);
    const campoUsuario = ref(null);
    const campoSenha = ref(null);

    watch(() => props.modo, () => {
      senha.value = '';
      erro.value = null;
      faltaSessao.value = false;
    });

    async function mostrarErro(falha) {
      erro.value = { campo: CAMPO[falha.codigo] ?? null, texto: mensagemDe(falha) };
      await nextTick();
      if (erro.value?.campo === 'usuario') campoUsuario.value?.focus();
      if (erro.value?.campo === 'senha') campoSenha.value?.focus();
    }

    // Com a sessão aberta, router.js leva à tela inicial.
    async function lerSessao() {
      try {
        const aberta = await abrirSessao();
        faltaSessao.value = false;
        if (!aberta) erro.value = { campo: null, texto: t('erro.sessao') };
      } catch (falha) {
        faltaSessao.value = true;
        await mostrarErro(falha);
      }
    }

    async function enviar() {
      if (enviando.value) return;
      enviando.value = true;
      erro.value = null;
      const credenciais = { username: usuario.value, password: senha.value };
      senha.value = '';
      try {
        if (props.modo === 'cadastro') {
          await api('POST', '/api/auth/register', credenciais, { publica: true });
          try {
            await api('POST', '/api/auth/login', credenciais, { publica: true });
          } catch (falha) {
            // A conta existe: voltar ao login com o nome preenchido.
            irPara('entrar', { substituir: true });
            await nextTick();
            throw falha;
          }
        } else {
          await api('POST', '/api/auth/login', credenciais, { publica: true });
        }
        await lerSessao();
      } catch (falha) {
        await mostrarErro(falha);
      } finally {
        enviando.value = false;
      }
    }

    async function repetirLeitura() {
      if (enviando.value) return;
      enviando.value = true;
      erro.value = null;
      await lerSessao();
      enviando.value = false;
    }

    return {
      campoSenha, campoUsuario, enviando, enviar, erro, faltaSessao, repetirLeitura, senha,
      sessao, t, usuario,
    };
  },
  template: `
    <h1 tabindex="-1">{{ t(modo === 'entrar' ? 'ui.entrar' : 'ui.criar_conta') }}</h1>
    <p v-if="modo === 'entrar' && sessao.aviso && !erro" class="mensagem" role="status">
      {{ t(sessao.aviso) }}
    </p>
    <p v-if="erro && !erro.campo" class="mensagem" role="alert">{{ erro.texto }}</p>

    <button v-if="faltaSessao" type="button" :aria-disabled="enviando" @click="repetirLeitura">
      {{ t('ui.tentar_novamente') }}
    </button>
    <template v-else>
      <form class="estreito" method="post" novalidate @submit.prevent="enviar">
        <div class="campo">
          <label for="usuario">{{ t('ui.usuario') }}</label>
          <input id="usuario" ref="campoUsuario" v-model="usuario" type="text" name="username"
            autocomplete="username" autocapitalize="none" spellcheck="false"
            :aria-invalid="erro?.campo === 'usuario'"
            :aria-describedby="erro?.campo === 'usuario' ? 'erro-usuario' : null">
          <p v-if="erro?.campo === 'usuario'" id="erro-usuario" class="mensagem" role="alert">
            {{ erro.texto }}
          </p>
        </div>
        <div class="campo">
          <label for="senha">{{ t('ui.senha') }}</label>
          <input id="senha" ref="campoSenha" v-model="senha" type="password" name="password"
            :autocomplete="modo === 'entrar' ? 'current-password' : 'new-password'"
            :aria-invalid="erro?.campo === 'senha'"
            :aria-describedby="erro?.campo === 'senha' ? 'erro-senha' : null">
          <p v-if="erro?.campo === 'senha'" id="erro-senha" class="mensagem" role="alert">
            {{ erro.texto }}
          </p>
        </div>
        <button type="submit" class="principal" :aria-disabled="enviando">
          {{ t(modo === 'entrar' ? 'ui.entrar' : 'ui.criar_conta') }}
        </button>
      </form>
      <p>
        <a v-if="modo === 'entrar'" href="#/cadastro">{{ t('ui.criar_conta') }}</a>
        <a v-else href="#/entrar">{{ t('ui.ja_tenho_conta') }}</a>
      </p>
    </template>
  `,
};
