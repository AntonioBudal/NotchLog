// index.js — tabela dos tipos de medida, na ordem do formulário. As telas só conhecem os tipos por
// aqui. Contrato de cada módulo: specs/007-ui-today-habits/contracts/ui.md ("Tipos de medida").
// Tipo novo: criar o módulo, acrescentar uma linha a `medidas` e os textos em strings.json.
import duracao from './duracao.js';
import escala from './escala.js';
import estruturado from './estruturado.js';
import feito from './feito.js';
import quantidade from './quantidade.js';

export const medidas = [
  feito,
  quantidade,
  duracao,
  escala,
  estruturado,
];

export function medidaDe(nome) {
  return medidas.find((medida) => medida.nome === nome) ?? null;
}
