/*
 * calendar_math.c — aritmética de calendário civil em eras de 400 anos. Contratos em
 * calendar_math.h; decisões em specs/004-habits-measures/research.md (R2).
 */
#include "calendar_math.h"

#include <string.h>

#define DAYS_PER_ERA 146097   /* 400 anos */
#define EPOCH_SHIFT 719468    /* dias de 0000-03-01 a 1970-01-01 */
#define MS_PER_DAY INT64_C(86400000)

/* O ano interno começa em março: o dia bissexto fica no fim e some das contas. */
static cal_day from_civil(int y, int m, int d) {
    if (m <= 2) y--;
    int era = y / 400; /* y ≥ 0 em toda a faixa aceita */
    int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * DAYS_PER_ERA + doe - EPOCH_SHIFT;
}

static void to_civil(cal_day days, int *y, int *m, int *d) {
    int z = days + EPOCH_SHIFT; /* positivo em toda a faixa, inclusive 1969 */
    int era = z / DAYS_PER_ERA;
    int doe = z - era * DAYS_PER_ERA;
    int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp < 10 ? mp + 3 : mp - 9;
    *y = yoe + era * 400 + (*m <= 2 ? 1 : 0);
}

/* Escreve v com n dígitos, sem NUL. */
static void put_digits(char *out, int n, int v) {
    for (int i = n; i-- > 0; v /= 10) out[i] = (char)('0' + v % 10);
}

/* Lê n dígitos; −1 se houver outro caractere. */
static int get_digits(const char *s, int n) {
    int v = 0;
    for (int i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') return -1;
        v = v * 10 + (s[i] - '0');
    }
    return v;
}

static int month_days(int y, int m) {
    static const int n[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    return m == 2 && leap ? 29 : n[m - 1];
}

bool cal_parse(const char *s, size_t len, cal_day *out) {
    if (s == NULL || len != CAL_DATE_LEN || s[4] != '-' || s[7] != '-') return false;
    int y = get_digits(s, 4), m = get_digits(s + 5, 2), d = get_digits(s + 8, 2);
    if (y < 1970 || m < 1 || m > 12 || d < 1 || d > month_days(y, m)) return false;
    *out = from_civil(y, m, d);
    return true;
}

void cal_format(cal_day day, char out[CAL_DATE_LEN + 1]) {
    int y, m, d;
    to_civil(day, &y, &m, &d);
    put_digits(out, 4, y);
    out[4] = '-';
    put_digits(out + 5, 2, m);
    out[7] = '-';
    put_digits(out + 8, 2, d);
    out[CAL_DATE_LEN] = '\0';
}

int cal_weekday(cal_day d) {
    int r = (d + 3) % 7; /* 1970-01-01 foi quinta-feira */
    return (r < 0 ? r + 7 : r) + 1;
}

cal_day cal_period_start(cal_period p, cal_day day) {
    if (p == CAL_WEEK) return day - (cal_weekday(day) - 1);
    if (p == CAL_MONTH) {
        int y, m, d;
        to_civil(day, &y, &m, &d);
        return day - (d - 1);
    }
    return day;
}

cal_day cal_period_next(cal_period p, cal_day day) {
    if (p == CAL_WEEK) return cal_period_start(p, day) + 7;
    if (p == CAL_MONTH) {
        int y, m, d;
        to_civil(day, &y, &m, &d);
        return m == 12 ? from_civil(y + 1, 1, 1) : from_civil(y, m + 1, 1);
    }
    return day + 1;
}

void cal_period_label(cal_period p, cal_day day, char out[CAL_PERIOD_CAP]) {
    char date[CAL_DATE_LEN + 1];
    if (p == CAL_WEEK) {
        /* Ano e número da semana ISO são os da sua quinta-feira. */
        cal_day thu = cal_period_start(CAL_WEEK, day) + 3;
        int y, m, d;
        to_civil(thu, &y, &m, &d);
        put_digits(out, 4, y);
        memcpy(out + 4, "-W", 2);
        put_digits(out + 6, 2, (thu - from_civil(y, 1, 1)) / 7 + 1);
        out[8] = '\0';
        return;
    }
    cal_format(day, date);
    size_t n = p == CAL_MONTH ? 7 : CAL_DATE_LEN;
    memcpy(out, date, n);
    out[n] = '\0';
}

cal_day cal_from_unix_ms(int64_t ms) {
    int64_t d = ms / MS_PER_DAY;
    if (ms % MS_PER_DAY < 0) d--;
    return (cal_day)d;
}

void cal_format_moment(int64_t ms, char out[CAL_MOMENT_LEN + 1]) {
    cal_day day = cal_from_unix_ms(ms);
    int rest = (int)(ms - (int64_t)day * MS_PER_DAY);
    cal_format(day, out);
    out[10] = 'T';
    put_digits(out + 11, 2, rest / 3600000);
    out[13] = ':';
    put_digits(out + 14, 2, rest / 60000 % 60);
    out[16] = ':';
    put_digits(out + 17, 2, rest / 1000 % 60);
    out[19] = '.';
    put_digits(out + 20, 3, rest % 1000);
    out[23] = 'Z';
    out[CAL_MOMENT_LEN] = '\0';
}

bool cal_valid_moment(const char *s, size_t len) {
    cal_day d;
    if (s == NULL || len != CAL_MOMENT_LEN || !cal_parse(s, CAL_DATE_LEN, &d)) return false;
    if (s[10] != 'T' || s[13] != ':' || s[16] != ':' || s[19] != '.' || s[23] != 'Z') return false;
    int h = get_digits(s + 11, 2), mi = get_digits(s + 14, 2), se = get_digits(s + 17, 2);
    return h >= 0 && h < 24 && mi >= 0 && mi < 60 && se >= 0 && se < 60 &&
           get_digits(s + 20, 3) >= 0;
}
