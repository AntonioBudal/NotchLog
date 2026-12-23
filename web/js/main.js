// main.js — abertura: conteúdo e sessão em paralelo, depois rotas e montagem.
import { createApp } from '/vendor/vue.esm-browser.prod.js';
import { abrirSessao, carregarConteudo, sessao } from './api.js';
import { iniciarRotas, irPara, telaInicial } from './router.js';
import App from './App.js';

const raiz = document.getElementById('app');

// Textos fixos: strings.json pode ser justamente o que não carregou.
function mostrarFalha() {
  const mensagem = document.createElement('p');
  mensagem.setAttribute('role', 'alert');
  mensagem.textContent = 'Não foi possível carregar o Notchlog.';
  const botao = document.createElement('button');
  botao.type = 'button';
  botao.textContent = 'Tentar novamente';
  botao.addEventListener('click', abrir, { once: true });
  const quadro = document.createElement('main');
  quadro.append(mensagem, botao);
  raiz.replaceChildren(quadro);
}

async function abrir() {
  try {
    await Promise.all([carregarConteudo(), abrirSessao()]);
  } catch {
    mostrarFalha();
    return;
  }
  iniciarRotas(sessao);
  // O quiz pendente é imposto só aqui e ao entrar, não a cada navegação.
  if (sessao.ativa && telaInicial(sessao) === 'quiz') irPara('quiz', { substituir: true });
  createApp(App).mount(raiz);
}

abrir();
