// eixo.js — marcas do eixo de valores, comuns à linha no tempo e ao gráfico de escopo.

// De 3 a 5 marcas em passos de 1, 2 ou 5 × 10ⁿ; com passo inteiro mínimo, às vezes só 2.
export function marcasDoEixo({ min, max }, inteiro) {
  const amplitude = max - min;
  const cabem = (passo) => Math.floor(amplitude / passo + 1e-9);
  let base = 10 ** (Math.floor(Math.log10(amplitude)) - 1);
  if (inteiro) base = Math.max(1, base);
  let passo = base;
  for (const fator of [1, 2, 5, 10, 20, 50]) {
    passo = base * fator;
    if (cabem(passo) <= 4) break;
  }
  return Array.from({ length: cabem(passo) + 1 }, (_, i) =>
    Number((min + i * passo).toPrecision(12)));
}
