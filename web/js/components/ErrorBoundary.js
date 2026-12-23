// ErrorBoundary.js — mantém a falha de uma parte da página no lugar dela.
// A `key` de quem usa a desfaz.
import { onErrorCaptured, ref } from '/vendor/vue.esm-browser.prod.js';
import { t } from '../api.js';

export default {
  setup() {
    const falhou = ref(false);
    onErrorCaptured((erro) => {
      console.error(erro);
      falhou.value = true;
      return false;
    });
    return { falhou, t };
  },
  template: `
    <p v-if="falhou" class="mensagem" role="alert">{{ t('historico.falha') }}</p>
    <slot v-else></slot>
  `,
};
