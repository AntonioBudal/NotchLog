/*
 * harness.h — mini-harness de testes do Notchlog.
 *
 * Uso:
 *   #include "harness.h"
 *   SUITE(exemplo) {
 *       CHECK(1 + 1 == 2);
 *       CHECK_INT_EQ(soma(2, 2), 4);
 *       CHECK_STR_EQ(nome(), "notchlog");
 *       CHECK_MEM_EQ(buf, "abc", 3);
 *   }
 * e registre `suite_exemplo` na lista explícita de tests/test_main.c.
 *
 * Cada CHECK incrementa `harness_checks`. Uma falha incrementa `harness_failures`,
 * imprime `arquivo:linha: expressão (valores)` em stderr e NÃO aborta: a suite segue para a
 * próxima verificação.
 *
 * Concorrência: os contadores são globais e sem lock. Só a thread principal do teste pode usar
 * as macros CHECK*. Threads auxiliares devolvem resultados por estrutura própria, e a thread
 * principal verifica depois do join (senão o TSan acusa corrida).
 */
#ifndef NOTCHLOG_TESTS_HARNESS_H
#define NOTCHLOG_TESTS_HARNESS_H

#include <stddef.h>

extern unsigned long harness_checks;
extern unsigned long harness_failures;

/* Implementadas em test_main.c. Registram a falha e imprimem a mensagem. */
void harness_fail(const char *file, int line, const char *expr);
void harness_fail_int(const char *file, int line, const char *expr, long long a, long long b);
/* Strings podem ser NULL; são impressas escapadas e truncadas em 200 bytes. */
void harness_fail_str(const char *file, int line, const char *expr, const char *a, const char *b);
void harness_fail_mem(const char *file, int line, const char *expr, const void *a, const void *b,
                      size_t n);
int harness_str_eq(const char *a, const char *b);
int harness_mem_eq(const void *a, const void *b, size_t n);

/* Declara (ou define) uma suite: SUITE(x) { ... } → void suite_x(void) { ... } */
#define SUITE(name) void suite_##name(void)

#define CHECK(expr)                                                                       \
    do {                                                                                  \
        harness_checks++;                                                                 \
        if (!(expr)) harness_fail(__FILE__, __LINE__, #expr);                             \
    } while (0)

#define CHECK_INT_EQ(a, b)                                                                \
    do {                                                                                  \
        long long h_a_ = (long long)(a), h_b_ = (long long)(b);                           \
        harness_checks++;                                                                 \
        if (h_a_ != h_b_) harness_fail_int(__FILE__, __LINE__, #a " == " #b, h_a_, h_b_); \
    } while (0)

#define CHECK_STR_EQ(a, b)                                                                \
    do {                                                                                  \
        const char *h_a_ = (a), *h_b_ = (b);                                              \
        harness_checks++;                                                                 \
        if (!harness_str_eq(h_a_, h_b_))                                                  \
            harness_fail_str(__FILE__, __LINE__, #a " == " #b, h_a_, h_b_);               \
    } while (0)

#define CHECK_MEM_EQ(a, b, n)                                                             \
    do {                                                                                  \
        const void *h_a_ = (a), *h_b_ = (b);                                              \
        size_t h_n_ = (n);                                                                \
        harness_checks++;                                                                 \
        if (!harness_mem_eq(h_a_, h_b_, h_n_))                                            \
            harness_fail_mem(__FILE__, __LINE__, #a " == " #b, h_a_, h_b_, h_n_);         \
    } while (0)

#endif
