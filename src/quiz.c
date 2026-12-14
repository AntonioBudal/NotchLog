/*
 * quiz.c — validação/normalização das respostas, aplicação das regras e sobrescritas.
 * Contratos em quiz.h; semântica em specs/003-content-quiz-config/research.md (R6, R7).
 */
#include "quiz.h"

#include <errno.h>
#include <string.h>

quiz_result quiz_parse_answers(const content *c, const json_value *body, quiz_answers *out,
                               const char **pergunta) {
    memset(out, 0, sizeof *out);
    if (pergunta) *pergunta = NULL;
    if (body == NULL || json_type_of(body) != JSON_OBJECT) return QUIZ_ERR_INVALID_BODY;
    const json_value *resp = json_object_get(body, "respostas");
    if (resp == NULL || json_type_of(resp) != JSON_OBJECT) return QUIZ_ERR_INVALID_BODY;

    bool given[QUIZ_MAX_QUESTIONS] = {false};
    for (size_t i = 0; i < json_object_len(resp); i++) {
        size_t klen;
        const char *key = json_object_key_at(resp, i, &klen);
        const json_value *v = json_object_value_at(resp, i);
        int q = content_question_find(c, key, klen);
        if (pergunta) *pergunta = key;
        if (q < 0) return QUIZ_ERR_INVALID_ANSWERS;
        if (pergunta) *pergunta = content_question_id(c, (size_t)q);
        quiz_tipo tipo = content_question_type(c, (size_t)q);

        /* Lista de opções: string isolada (só em unica) ou array. */
        const json_value *one = NULL;
        size_t n;
        if (json_type_of(v) == JSON_STRING) {
            if (tipo != QUIZ_UNICA) return QUIZ_ERR_INVALID_ANSWERS;
            one = v;
            n = 1;
        } else if (json_type_of(v) == JSON_ARRAY) {
            n = json_array_len(v);
            if (tipo == QUIZ_UNICA && n != 1) return QUIZ_ERR_INVALID_ANSWERS;
        } else {
            return QUIZ_ERR_INVALID_ANSWERS;
        }
        uint16_t sel = 0;
        for (size_t k = 0; k < n; k++) {
            const json_value *e = one ? one : json_array_get(v, k);
            if (json_type_of(e) != JSON_STRING) return QUIZ_ERR_INVALID_ANSWERS;
            size_t olen;
            const char *os = json_string(e, &olen);
            int o = content_option_find(c, (size_t)q, os, olen);
            if (o < 0 || (sel & (1u << o))) return QUIZ_ERR_INVALID_ANSWERS;
            sel = (uint16_t)(sel | (1u << o));
        }
        unsigned min, max;
        content_question_limits(c, (size_t)q, &min, &max);
        if (tipo == QUIZ_MULTIPLA && (n < min || n > max)) return QUIZ_ERR_INVALID_ANSWERS;
        out->sel[q] = sel;
        given[q] = true; /* o parser JSON já recusa chave repetida */
    }
    for (size_t q = 0; q < content_question_count(c); q++) {
        if (content_question_required(c, q) && (!given[q] || out->sel[q] == 0)) {
            if (pergunta) *pergunta = content_question_id(c, q);
            memset(out, 0, sizeof *out);
            return QUIZ_ERR_INVALID_ANSWERS;
        }
    }
    if (pergunta) *pergunta = NULL;
    return QUIZ_OK;
}

json_value *quiz_answers_to_json(const content *c, const quiz_answers *a) {
    json_value *o = json_new_object();
    if (o == NULL) return NULL;
    for (size_t q = 0; q < content_question_count(c); q++) {
        if (a->sel[q] == 0) continue;
        json_value *v = NULL;
        if (content_question_type(c, q) == QUIZ_UNICA) {
            for (size_t k = 0; k < content_option_count(c, q); k++)
                if (a->sel[q] & (1u << k)) {
                    const char *id = content_option_id(c, q, k);
                    v = json_new_string(id, strlen(id));
                    break;
                }
        } else {
            v = json_new_array();
            for (size_t k = 0; v != NULL && k < content_option_count(c, q); k++) {
                if (!(a->sel[q] & (1u << k))) continue;
                const char *id = content_option_id(c, q, k);
                json_value *s = json_new_string(id, strlen(id));
                if (s == NULL || json_array_append(v, s) != 0) {
                    json_free(s);
                    json_free(v);
                    v = NULL;
                }
            }
        }
        const char *qid = content_question_id(c, q);
        if (v == NULL || json_object_set(o, qid, strlen(qid), v) != 0) {
            json_free(v);
            json_free(o);
            return NULL;
        }
    }
    return o;
}

static bool rule_applies(const content_rule *r, const quiz_answers *a) {
    for (size_t i = 0; i < r->n_se; i++)
        if (r->se[i].q >= QUIZ_MAX_QUESTIONS || !(a->sel[r->se[i].q] & (1u << r->se[i].o)))
            return false;
    return true;
}

static void assign(user_config *u, const content_rule_set *s) {
    config_field f = (config_field)s->campo;
    switch (f) {
    case CF_ORDEM_AREAS: memcpy(u->ordem, s->ordem, sizeof u->ordem); break;
    case CF_VISIVEL_TAREFAS:
    case CF_VISIVEL_PROJETOS:
    case CF_VISIVEL_HAB_CRIAR:
    case CF_VISIVEL_HAB_PERDER: u->visivel[f - CF_VISIVEL_TAREFAS] = s->valor != 0; break;
    case CF_VIS_TAREFAS:
    case CF_VIS_PROJETOS:
    case CF_VIS_HAB_CRIAR:
    case CF_VIS_HAB_PERDER: u->vis[f - CF_VIS_TAREFAS] = (view_id)s->valor; break;
    case CF_PALETA: u->paleta = s->valor; break;
    case CF_FONTE: u->fonte = s->valor; break;
    case CF_DENSIDADE: u->densidade = (densidade_id)s->valor; break;
    default: break;
    }
}

quiz_result quiz_apply(const content *c, const quiz_answers *a, const user_config *start,
                       user_config *result, uint32_t *touched) {
    memset(result, 0, sizeof *result);
    *touched = 0;
    user_config u;
    if (config_copy(start, &u) != 0) return QUIZ_ERR_INTERNAL;
    uint32_t t = 0;
    for (size_t i = 0; i < content_rule_count(c); i++) {
        const content_rule *r = content_rule_at(c, i);
        if (!rule_applies(r, a)) continue;
        for (size_t k = 0; k < r->n_definir; k++) {
            assign(&u, &r->definir[k]);
            t |= 1u << r->definir[k].campo;
        }
    }
    if (config_validate(&u) != CONFIG_OK) {
        config_clear(&u);
        return QUIZ_ERR_INVALID_RESULT;
    }
    *result = u;
    *touched = t;
    return QUIZ_OK;
}

json_value *quiz_overwrites(const content *c, const user_config *before,
                            const user_config *after, uint32_t touched, bool had_config) {
    json_value *arr = json_new_array();
    if (arr == NULL || !had_config) return arr;
    for (unsigned f = 0; f < CF_COUNT; f++) {
        if (!(touched & (1u << f)) || config_field_equal(before, after, (config_field)f)) continue;
        const char *name = config_field_name((config_field)f);
        json_value *o = json_new_object();
        json_value *campo = json_new_string(name, strlen(name));
        json_value *de = config_field_value(c, before, (config_field)f);
        json_value *para = config_field_value(c, after, (config_field)f);
        bool ok = o != NULL && campo != NULL && de != NULL && para != NULL &&
                  json_object_set(o, "campo", 5, campo) == 0;
        if (ok) campo = NULL;
        ok = ok && json_object_set(o, "de", 2, de) == 0;
        if (ok) de = NULL;
        ok = ok && json_object_set(o, "para", 4, para) == 0;
        if (ok) para = NULL;
        ok = ok && json_array_append(arr, o) == 0;
        if (ok) o = NULL;
        json_free(campo);
        json_free(de);
        json_free(para);
        json_free(o);
        if (!ok) {
            json_free(arr);
            errno = ENOMEM;
            return NULL;
        }
    }
    return arr;
}
