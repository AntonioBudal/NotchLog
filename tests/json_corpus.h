/*
 * json_corpus.h — corpus de documentos JSON válidos e comparação estrutural, compartilhados
 * entre test_json.c (leitura) e test_json_write.c (ida e volta). Definidos em test_json.c.
 */
#ifndef NOTCHLOG_TESTS_JSON_CORPUS_H
#define NOTCHLOG_TESTS_JSON_CORPUS_H

#include <stdbool.h>
#include <stddef.h>

#include "json.h"

extern const char *const json_valid_corpus[];
extern const size_t json_valid_corpus_len;

/* Igualdade estrutural: mesmo tipo, mesmos valores, mesma ordem de chaves. */
bool json_equal(const json_value *a, const json_value *b);

#endif
