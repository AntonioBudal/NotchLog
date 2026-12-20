/*
 * test_calendar_math.c — datas civis (calendar_math.h): leitura e escrita, bissextos, dia da
 * semana, semana ISO nas viradas de ano, períodos, relógio UTC e independência de TZ.
 */
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "calendar_math.h"
#include "harness.h"

static cal_day day(const char *s) {
    cal_day d = -999999;
    CHECK(cal_parse(s, strlen(s), &d));
    return d;
}

static const char *label(cal_period p, const char *s) {
    static char buf[CAL_PERIOD_CAP];
    cal_period_label(p, day(s), buf);
    return buf;
}

static const char *fmt(cal_day d) {
    static char buf[CAL_DATE_LEN + 1];
    cal_format(d, buf);
    return buf;
}

/* Verificações que não podem depender do fuso do processo. */
static void check_fixed(void) {
    CHECK_INT_EQ(day("1970-01-01"), 0);
    CHECK_INT_EQ(day("2026-12-20"), 20807);
    CHECK_STR_EQ(fmt(20807), "2026-12-20");
    char m[CAL_MOMENT_LEN + 1];
    cal_format_moment(INT64_C(1797794763123), m); /* 2026-12-20T19:26:03.123Z */
    CHECK_STR_EQ(m, "2026-12-20T19:26:03.123Z");
    CHECK_INT_EQ(cal_from_unix_ms(INT64_C(1797794763123)), 20807);
    cal_format_moment(0, m);
    CHECK_STR_EQ(m, "1970-01-01T00:00:00.000Z");
    CHECK_INT_EQ(cal_from_unix_ms(INT64_C(86399999)), 0);
    CHECK_INT_EQ(cal_from_unix_ms(INT64_C(86400000)), 1);
}

SUITE(calendar_math) {
    /* Inválidas. */
    static const char *const bad[] = {
        "",           "2026-02-30", "2026-2-3",   "1969-12-31",  "2026-12-201", "abcd-ef-gh",
        "2026/12/20", "2026-00-10", "2026-13-01", "2026-01-00",  "2026-01-32",  "2025-02-29",
        "2100-02-29", "2026-04-31", "0000-01-01", "+026-01-01",  "2026-1a-01",  " 2026-01-1",
        "10000-01-1", "2026-01-1 "};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        cal_day d;
        bool ok = cal_parse(bad[i], strlen(bad[i]), &d);
        if (ok) CHECK_STR_EQ(bad[i], "(deveria ser recusada)");
        CHECK(!ok);
    }
    cal_day d;
    CHECK(!cal_parse("2026-01-01\0", 11, &d));
    CHECK(!cal_parse(NULL, 0, &d));
    /* Bissextos. */
    CHECK_INT_EQ(day("2024-03-01") - day("2024-02-29"), 1);
    CHECK_INT_EQ(day("2000-03-01") - day("2000-02-29"), 1);
    CHECK_INT_EQ(day("2100-03-01") - day("2100-02-28"), 1);
    CHECK_INT_EQ(day("9999-12-31"), CAL_DAY_MAX);

    /* Faixa inteira contra a libc: data, dia da semana e semana ISO. */
    size_t diverg = 0;
    for (cal_day k = 0; k <= CAL_DAY_MAX; k++) {
        char got[CAL_DATE_LEN + 1], week[CAL_PERIOD_CAP];
        cal_format(k, got);
        cal_day back = -1;
        time_t t = (time_t)k * 86400;
        struct tm tm;
        gmtime_r(&t, &tm);
        int y = (got[0] - '0') * 1000 + (got[1] - '0') * 100 + (got[2] - '0') * 10 + got[3] - '0';
        int mo = (got[5] - '0') * 10 + got[6] - '0', dd = (got[8] - '0') * 10 + got[9] - '0';
        bool ok = y == tm.tm_year + 1900 && mo == tm.tm_mon + 1 && dd == tm.tm_mday &&
                  cal_parse(got, CAL_DATE_LEN, &back) && back == k &&
                  cal_weekday(k) == (tm.tm_wday == 0 ? 7 : tm.tm_wday);
        if (ok && (k % 7 == 0 || mo == 1 || mo == 12)) {
            char want[32];
            strftime(want, sizeof want, "%G-W%V", &tm);
            cal_period_label(CAL_WEEK, k, week);
            ok = strcmp(want, week) == 0;
        }
        if (!ok) diverg++;
    }
    CHECK_INT_EQ(diverg, 0);

    /* Semana ISO nas viradas. */
    CHECK_STR_EQ(label(CAL_WEEK, "2026-12-31"), "2026-W53");
    CHECK_STR_EQ(label(CAL_WEEK, "2027-01-01"), "2026-W53");
    CHECK_STR_EQ(label(CAL_WEEK, "2027-01-04"), "2027-W01");
    CHECK_STR_EQ(label(CAL_WEEK, "2025-12-29"), "2026-W01");
    CHECK_STR_EQ(label(CAL_WEEK, "2024-12-30"), "2025-W01");
    CHECK_STR_EQ(label(CAL_WEEK, "2023-01-01"), "2022-W52");
    CHECK_STR_EQ(label(CAL_MONTH, "2026-12-31"), "2026-12");
    CHECK_STR_EQ(label(CAL_MONTH, "2027-01-01"), "2027-01");
    CHECK_STR_EQ(label(CAL_DAY_P, "2027-01-01"), "2027-01-01");

    /* Início e próximo. */
    CHECK_STR_EQ(fmt(cal_period_start(CAL_WEEK, day("2027-01-01"))), "2026-12-28");
    CHECK_STR_EQ(fmt(cal_period_next(CAL_WEEK, day("2027-01-01"))), "2027-01-04");
    CHECK_STR_EQ(fmt(cal_period_start(CAL_WEEK, day("2026-12-28"))), "2026-12-28");
    CHECK_STR_EQ(fmt(cal_period_next(CAL_WEEK, day("2026-12-28"))), "2027-01-04");
    CHECK_STR_EQ(fmt(cal_period_start(CAL_MONTH, day("2026-12-31"))), "2026-12-01");
    CHECK_STR_EQ(fmt(cal_period_next(CAL_MONTH, day("2026-12-31"))), "2027-01-01");
    CHECK_STR_EQ(fmt(cal_period_next(CAL_MONTH, day("2024-02-29"))), "2024-03-01");
    CHECK_STR_EQ(fmt(cal_period_next(CAL_MONTH, day("2026-01-31"))), "2026-02-01");
    CHECK_STR_EQ(fmt(cal_period_start(CAL_DAY_P, day("2026-01-31"))), "2026-01-31");
    CHECK_STR_EQ(fmt(cal_period_next(CAL_DAY_P, day("2026-01-31"))), "2026-02-01");
    /* A semana de 1970-01-01 começa em 1969. */
    CHECK_INT_EQ(cal_period_start(CAL_WEEK, 0), -3);
    CHECK_STR_EQ(fmt(-3), "1969-12-29");
    CHECK_INT_EQ(cal_weekday(-3), 1);
    CHECK_STR_EQ(label(CAL_WEEK, "1970-01-01"), "1970-W01");

    /* Momento. */
    static const char ok_m[] = "2026-12-20T19:26:03.123Z";
    CHECK(cal_valid_moment(ok_m, sizeof ok_m - 1));
    static const char *const bad_m[] = {
        "2026-12-20T24:00:00.000Z", "2026-12-20T19:60:03.123Z", "2026-12-20T19:26:60.123Z",
        "2026-02-30T19:26:03.123Z", "2026-12-20 19:26:03.123Z", "2026-12-20T19:26:03.123z",
        "2026-12-20T19:26:03.12Z",  "2026-12-20T19:26:03,123Z", "2026-12-20T1a:26:03.123Z", ""};
    for (size_t i = 0; i < sizeof bad_m / sizeof bad_m[0]; i++)
        CHECK(!cal_valid_moment(bad_m[i], strlen(bad_m[i])));
    CHECK(!cal_valid_moment(NULL, 0));

    /* O fuso do processo não muda nada. */
    const char *old = getenv("TZ");
    char *saved = old ? strdup(old) : NULL;
    static const char *const zones[] = {"Pacific/Kiritimati", "America/Sao_Paulo", "XYZ-14",
                                        "ABC12"};
    for (size_t i = 0; i < sizeof zones / sizeof zones[0]; i++) {
        setenv("TZ", zones[i], 1);
        tzset();
        check_fixed();
    }
    if (saved) setenv("TZ", saved, 1);
    else unsetenv("TZ");
    tzset();
    free(saved);
    check_fixed();
}
