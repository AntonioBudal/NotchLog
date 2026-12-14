/*
 * cli.h — subcomandos de administração local do Notchlog (contrato em
 * specs/002-storage-auth/contracts/cli.md).
 *
 * `notchlog user-add [--data-dir DIR] <username>` cria uma conta pelo terminal, ignorando
 * allow_signup. É escrito como função testável: main.c só despacha com stdin/stdout/stderr.
 *
 * Códigos de saída: 0 sucesso; 1 falha (nome inválido ou em uso, senha inválida, pasta de
 * dados em uso por outro processo, users.json inválido, erro de E/S); 2 uso incorreto;
 * 130 interrompido por SIGINT/SIGTERM durante a leitura da senha no terminal.
 *
 * Posse: os streams são do chamador e não são fechados. Nada alocado é devolvido.
 * Senhas lidas são apagadas com crypto_wipe e nunca são impressas.
 * Threads: usa estado global só no modo TTY (termios salvo para o handler de sinal); chamar
 * de uma thread por vez.
 */
#ifndef NOTCHLOG_CLI_H
#define NOTCHLOG_CLI_H

#include <stdbool.h>
#include <stdio.h>

#include "auth.h"

/*
 * Executa `user-add` com argv a partir do subcomando (argv[0] == "user-add").
 * in/out/err: streams (stdin/stdout/stderr no binário; memória/arquivos nos testes).
 * is_tty: se true, desliga o eco em fileno(in), pede "Senha: " e "Confirme a senha: " em err e
 *   restaura o terminal (também em SIGINT/SIGTERM, saindo com 130).
 *   Se false, lê uma linha de in (até 1024 bytes + "\n" ou "\r\n"), sem confirmação.
 * kdf: config de auth a usar (NULL = auth_config_default); testes passam custo baixo.
 * Retorna o código de saída do processo (0, 1, 2 ou 130).
 */
int cli_user_add(int argc, char **argv, FILE *in, FILE *out, FILE *err, bool is_tty,
                 const auth_config *kdf);

#endif
