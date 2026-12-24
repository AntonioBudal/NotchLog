// Crest.js — brasão da conta: escudo com as iniciais ou, quando houver `foto`, a imagem recortada
// na mesma forma. As cores vêm das classes de web/css/cabecalho.css.
import { computed } from '/vendor/vue.esm-browser.prod.js';

// "ana_lima" → "AL"; "ana" → "A". Nome só com separadores usa o primeiro caractere.
function iniciaisDe(usuario) {
  const partes = usuario.split(/[_-]+/).filter(Boolean);
  const letras = partes.slice(0, 2).map((parte) => parte[0]).join('');
  return (letras || usuario.slice(0, 1)).toUpperCase();
}

export default {
  props: {
    usuario: { type: String, required: true },
    foto: { type: String, default: null }, // endereço local da imagem; ainda sem origem na API
  },
  setup(props) {
    return { iniciais: computed(() => iniciaisDe(props.usuario)) };
  },
  template: `
    <svg class="brasao" viewBox="0 0 56 64" aria-hidden="true">
      <clipPath id="brasao-recorte"><path d="M6 6H50V37L40 49 28 56 16 49 6 37Z"></path></clipPath>
      <path class="brasao-fora" d="M1.5 1.5H54.5V38.5L43 53 28 62 13 53 1.5 38.5Z"></path>
      <image v-if="foto" :href="foto" x="6" y="6" width="44" height="50"
        preserveAspectRatio="xMidYMid slice" clip-path="url(#brasao-recorte)"></image>
      <path class="brasao-dentro" d="M6 6H50V37L40 49 28 56 16 49 6 37Z"></path>
      <text v-if="!foto" class="brasao-iniciais" x="28" y="35">{{ iniciais }}</text>
    </svg>
  `,
};
