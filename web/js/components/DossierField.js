// DossierField.js — ficha de um texto longo: barra com o rótulo e a contagem de caracteres, e o
// <textarea> de quem usa no slot.
import { computed } from '/vendor/vue.esm-browser.prod.js';

export default {
  props: {
    campo: { type: String, required: true }, // id do <textarea>
    rotulo: { type: String, required: true },
    texto: { type: String, required: true },
    max: { type: Number, required: true },
  },
  setup(props) {
    // Por caractere, como o limite é conferido no envio, e não por unidade UTF-16.
    return { total: computed(() => [...props.texto].length) };
  },
  template: `
    <div class="ficha">
      <div class="ficha-topo">
        <label :for="campo">{{ rotulo }}</label>
        <span class="contagem" aria-hidden="true">{{ total }} / {{ max }}</span>
      </div>
      <slot></slot>
    </div>
  `,
};
