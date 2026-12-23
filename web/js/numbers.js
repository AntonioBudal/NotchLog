// numbers.js — leitura e escrita de números em pt-BR, com até 6 casas (o limite do servidor).
// Sem separador de milhar nos dois sentidos: "1.500" poderia ser 1500 ou 1,5 e é recusado.
const NUMERO = /^\d+(?:[.,]\d{1,6})?$/;
const PARECE_MILHAR = /^[1-9]\d{0,2}(?:\.\d{3})+$/;

const formatos = new Map(); // casas → Intl.NumberFormat, caro de criar

export function lerNumero(texto, { inteiro = false, min = 0, max = Infinity } = {}) {
  const limpo = String(texto ?? '').trim();
  if (!NUMERO.test(limpo) || PARECE_MILHAR.test(limpo)) return null;
  const numero = Number(limpo.replace(',', '.'));
  if (inteiro && !Number.isInteger(numero)) return null;
  return numero >= min && numero <= max ? numero : null;
}

export function formatarNumero(n, casas = 6) {
  if (!formatos.has(casas)) {
    formatos.set(casas, new Intl.NumberFormat('pt-BR', {
      useGrouping: false, maximumFractionDigits: casas,
    }));
  }
  return formatos.get(casas).format(n);
}
