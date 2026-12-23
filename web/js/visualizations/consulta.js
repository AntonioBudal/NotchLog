// consulta.js — leitura comum às visualizações.
// caminho() → caminho da API, ou null para não consultar; versao() → número que muda a cada
// gravação. Caminho novo zera `dados`, para nunca mostrar valores de um período sob o título de
// outro; quando só a versão muda, os dados anteriores ficam até a chegada dos novos.
import { ref, shallowRef, watch } from '/vendor/vue.esm-browser.prod.js';
import { api, mensagemDe } from '../api.js';

export function usarConsulta(caminho, versao) {
  const dados = shallowRef(null);
  const erro = ref(null);
  let ultimo = 0;

  async function ler() {
    ultimo += 1;
    const meu = ultimo;
    const alvo = caminho();
    erro.value = null;
    if (alvo === null) return;
    try {
      const resposta = await api('GET', alvo);
      if (meu === ultimo) dados.value = resposta; // senão, resposta atrasada
    } catch (falha) {
      if (meu === ultimo) erro.value = mensagemDe(falha);
    }
  }

  watch([caminho, versao], ([novo], [anterior]) => {
    if (novo !== anterior) dados.value = null;
    ler();
  });
  ler();

  return { dados, erro, ler };
}
