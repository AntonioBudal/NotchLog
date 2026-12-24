// SelectBox.js — moldura de um <select>: a seta é SVG próprio, na cor dos tokens. O campo em si
// fica com quem usa, no slot.
export default {
  template: `
    <span class="caixa-select">
      <slot></slot>
      <svg viewBox="0 0 10 6" aria-hidden="true"><path d="M1 1 5 5 9 1"></path></svg>
    </span>
  `,
};
