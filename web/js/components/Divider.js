// Divider.js — filete entre seções, com um pequeno emblema no centro. Só decoração.
export default {
  template: `
    <div class="divisor" aria-hidden="true">
      <svg viewBox="0 0 36 12">
        <path d="M18 1 23 6 18 11 13 6Z"></path>
        <path class="nucleo" d="M18 4 20 6 18 8 16 6Z"></path>
        <path d="M0 6H8L10 4M8 6 10 8M36 6H28L26 4M28 6 26 8"></path>
      </svg>
    </div>
  `,
};
