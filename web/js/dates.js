// dates.js — datas do calendário local, em YYYY-MM-DD. Nada aqui passa por UTC.
const doisDigitos = (n) => String(n).padStart(2, '0');

// Meio-dia: existe em todo fuso, mesmo quando o horário de verão começa à meia-noite.
function paraData(texto) {
  const partes = /^(\d{4})-(\d{2})-(\d{2})$/.exec(texto ?? '');
  if (!partes) return null;
  const [ano, mes, dia] = partes.slice(1).map(Number);
  const data = new Date(2000, 0, 1, 12);
  data.setFullYear(ano, mes - 1, dia);
  return data.getMonth() === mes - 1 && data.getDate() === dia ? data : null;
}

export function dataLocal(agora = new Date()) {
  const ano = String(agora.getFullYear()).padStart(4, '0');
  return `${ano}-${doisDigitos(agora.getMonth() + 1)}-${doisDigitos(agora.getDate())}`;
}

export function msAteVirada(agora = new Date()) {
  return new Date(agora.getFullYear(), agora.getMonth(), agora.getDate() + 1) - agora;
}

export function dataValida(texto) {
  return paraData(texto) !== null;
}

export function somarDias(texto, n) {
  const data = paraData(texto);
  data.setDate(data.getDate() + n);
  return dataLocal(data);
}

// Dias inteiros de `a` até `b`, com sinal. O arredondamento desfaz a hora do horário de verão.
export function diasEntre(a, b) {
  return Math.round((paraData(b) - paraData(a)) / 86400000);
}

// 1 (segunda) a 7 (domingo).
export function diaDaSemana(texto) {
  return paraData(texto).getDay() || 7;
}

// `periodo` é 'week' (de segunda a domingo) ou 'month', como o `bucket` da API.
export function inicioDoPeriodo(periodo, texto) {
  return periodo === 'month' ? `${texto.slice(0, 8)}01` : somarDias(texto, 1 - diaDaSemana(texto));
}

// `inicio` é o primeiro dia de um período; o fim dele é somarDias(início do próximo, -1).
export function somarPeriodos(periodo, inicio, n) {
  if (periodo !== 'month') return somarDias(inicio, 7 * n);
  const data = paraData(inicio);
  data.setMonth(data.getMonth() + n);
  return dataLocal(data);
}

// Chama aoMudar na meia-noite local e na volta à tela, pois o temporizador não dispara com o
// aparelho suspenso. Quem usa compara a data. Devolve a função que encerra a observação.
export function observarDia(aoMudar) {
  let relogio = null;
  function agendar() {
    clearTimeout(relogio);
    relogio = setTimeout(() => { aoMudar(); agendar(); }, msAteVirada() + 50);
  }
  const aoVoltar = () => {
    if (document.visibilityState !== 'visible') return;
    aoMudar();
    agendar();
  };
  document.addEventListener('visibilitychange', aoVoltar);
  window.addEventListener('focus', aoVoltar);
  agendar();
  return () => {
    clearTimeout(relogio);
    document.removeEventListener('visibilitychange', aoVoltar);
    window.removeEventListener('focus', aoVoltar);
  };
}

export function formatarData(texto) {
  const data = paraData(texto);
  if (!data) return texto;
  return new Intl.DateTimeFormat('pt-BR', {
    weekday: 'long', day: 'numeric', month: 'long', year: 'numeric',
  }).format(data);
}

// Nome do mês da data: "dezembro de 2026" ou, curto, "dez.".
export function formatarMes(texto, curto = false) {
  return new Intl.DateTimeFormat('pt-BR', curto ? { month: 'short' } : {
    month: 'long', year: 'numeric',
  }).format(paraData(texto));
}

// "23 dez 2026"
export function formatarDataCurta(texto) {
  const [ano, , dia] = texto.split('-');
  return `${Number(dia)} ${formatarMes(texto, true).replace('.', '')} ${ano}`;
}

// "quarta-feira · 23 dez 2026"
export function formatarDataPlaca(texto) {
  const semana = new Intl.DateTimeFormat('pt-BR', { weekday: 'long' }).format(paraData(texto));
  return `${semana} · ${formatarDataCurta(texto)}`;
}

// "23/12" ou, fora do ano de `hoje`, "10/01/27".
export function formatarDataCompacta(texto, hoje) {
  const [ano, mes, dia] = texto.split('-');
  return ano === hoje.slice(0, 4) ? `${dia}/${mes}` : `${dia}/${mes}/${ano.slice(-2)}`;
}
