// theme.js — preenche os tokens de cor e fonte e a densidade em :root.
// Só App.js chama aplicarTema; as telas mudam o tema pela configuração ou por previa.tema.
import { reactive } from '/vendor/vue.esm-browser.prod.js';

export const TOKENS = [
  '--bg', '--surface', '--text', '--muted', '--border', '--accent',
  '--cal-0', '--cal-1', '--cal-2', '--cal-3', '--cal-4',
  '--font-body', '--font-mono',
];

// Tema ainda não salvo, preenchido só pela Personalização.
export const previa = reactive({ tema: null });

const escolher = (lista, id, padrao) =>
  lista.find((item) => item.id === id) ?? lista.find((item) => item.id === padrao);

// Preenche os tokens de um elemento; o que ele contém passa a usá-los. Chaves fora de TOKENS são
// ignoradas.
export function aplicarTokens(elemento, valores) {
  for (const token of TOKENS) elemento.style.setProperty(token, valores[token] ?? '');
}

export function aplicarTema(conteudo, tema) {
  const { temas, fontes, densidades, padrao } = conteudo;
  const paleta = escolher(temas, tema.paleta, padrao.paleta);
  const fonte = escolher(fontes, tema.fonte, padrao.fonte);
  const densidade = escolher(densidades, tema.densidade, padrao.densidade);

  // A fonte escolhida prevalece sobre a da paleta.
  const raiz = document.documentElement;
  aplicarTokens(raiz, { ...paleta.tokens, ...fonte.tokens });
  raiz.dataset.densidade = densidade.id;
}
