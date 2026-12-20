/*
 * calendar_math.h — datas civis do Notchlog como número de dias desde 1970-01-01.
 *
 * Cobre a conversão de "YYYY-MM-DD", dia da semana, semana ISO 8601 (segunda a domingo), mês e
 * o momento UTC dos registros. Não conhece hábitos, disco nem HTTP.
 *
 * Todas as funções são puras e reentrantes: não alocam, não guardam estado e não consultam o
 * fuso do processo (sem localtime/mktime). Os buffers de saída são do chamador e recebem NUL.
 */
#ifndef NOTCHLOG_CALENDAR_MATH_H
#define NOTCHLOG_CALENDAR_MATH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef int32_t cal_day;    /* dias desde 1970-01-01 */
#define CAL_DAY_MAX 2932896 /* 9999-12-31 */
#define CAL_DATE_LEN 10     /* "YYYY-MM-DD" */
#define CAL_MOMENT_LEN 24   /* "YYYY-MM-DDTHH:MM:SS.mmmZ" */
#define CAL_PERIOD_CAP 16

typedef enum { CAL_DAY_P, CAL_WEEK, CAL_MONTH } cal_period;

/* Lê s[0..len): exatamente 10 bytes, data existente entre 1970-01-01 e 9999-12-31.
 * true e *out preenchido; senão false e *out intacto. s NULL → false. */
bool cal_parse(const char *s, size_t len, cal_day *out);

/* Escreve "YYYY-MM-DD". Aceita também os dias de 1969 que iniciam a semana de 1970-01-01. */
void cal_format(cal_day d, char out[CAL_DATE_LEN + 1]);

/* Dia da semana ISO: 1 = segunda … 7 = domingo. */
int cal_weekday(cal_day d);

/* Primeiro dia do período que contém d, e primeiro dia do período seguinte. O início pode ser
 * anterior a 1970-01-01 (semana de 1970-01-01), e o próximo, posterior a CAL_DAY_MAX. */
cal_day cal_period_start(cal_period p, cal_day d);
cal_day cal_period_next(cal_period p, cal_day d);

/* Nome do período que contém d: "2026-W53" (o ano é o ISO), "2026-12" ou a própria data. */
void cal_period_label(cal_period p, cal_day d, char out[CAL_PERIOD_CAP]);

/* Relógio UTC em ms desde 1970 → dia UTC e momento "YYYY-MM-DDTHH:MM:SS.mmmZ". */
cal_day cal_from_unix_ms(int64_t ms);
void cal_format_moment(int64_t ms, char out[CAL_MOMENT_LEN + 1]);

/* true se s[0..len) tem exatamente o formato de cal_format_moment, com data e hora existentes. */
bool cal_valid_moment(const char *s, size_t len);

#endif
