/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "eng_rtc_codec.h"

static int failures;

#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
            ++failures;                                                \
        }                                                              \
    } while (0)

static void test_calendar(void)
{
    /* Compare with the C library for every day from 2025 to 2199. */
    for (int64_t t = ENG_RTC_VALID_AFTER; t < ENG_RTC_VALID_BEFORE; t += 86400 + 3601) {
        const time_t tt = (time_t)t;
        struct tm tm;
        gmtime_r(&tt, &tm);
        eng_rtc_fields_t f;
        eng_rtc_utc_to_fields(t, &f);
        if (f.year != tm.tm_year + 1900 || f.month != tm.tm_mon + 1 || f.day != tm.tm_mday ||
            f.hour != tm.tm_hour || f.minute != tm.tm_min || f.second != tm.tm_sec || f.weekday != tm.tm_wday) {
            printf("FAIL calendar at %lld\n", (long long)t);
            ++failures;
            return;
        }
        CHECK(eng_rtc_fields_valid(&f));
        if (eng_rtc_fields_to_utc(&f) != t) {
            printf("FAIL round trip at %lld\n", (long long)t);
            ++failures;
            return;
        }
    }
    eng_rtc_fields_t bad = {2025, 2, 29, 0, 0, 0, 0};
    CHECK(!eng_rtc_fields_valid(&bad));
    eng_rtc_fields_t leap = {2028, 2, 29, 23, 59, 59, 0};
    CHECK(eng_rtc_fields_valid(&leap));
}

static void test_bcd(void)
{
    CHECK(eng_rtc_from_bcd(0x59) == 59);
    CHECK(eng_rtc_from_bcd(0x0A) == -1);
    CHECK(eng_rtc_from_bcd(0xA0) == -1);
    CHECK(eng_rtc_to_bcd(42) == 0x42);
}

static void test_ds3231(void)
{
    /* 2026-11-28 12:34:56 UTC, Saturday */
    const int64_t t = 1795869296;
    uint8_t r[7];
    CHECK(eng_rtc_ds3231_encode(t, r));
    CHECK(r[0] == 0x56 && r[1] == 0x34 && r[2] == 0x12 && r[3] == 7 && r[4] == 0x28 && r[5] == 0x11 && r[6] == 0x26);
    int64_t back = 0;
    CHECK(eng_rtc_ds3231_decode(r, &back) && back == t);

    /* 12-hour mode: 12:34 PM */
    uint8_t pm[7] = {0x56, 0x34, 0x40 | 0x20 | 0x12, 7, 0x28, 0x11, 0x26};
    CHECK(eng_rtc_ds3231_decode(pm, &back) && back == t);
    /* 12 AM = 00 h */
    uint8_t am[7] = {0x00, 0x00, 0x40 | 0x12, 7, 0x28, 0x11, 0x26};
    CHECK(eng_rtc_ds3231_decode(am, &back) && back == t - 12 * 3600 - 34 * 60 - 56);

    /* power-on value 2000-01-01: not set */
    uint8_t reset[7] = {0, 0, 0, 1, 1, 1, 0};
    CHECK(!eng_rtc_ds3231_decode(reset, &back));
    /* invalid BCD and dates */
    uint8_t badr[7] = {0x5A, 0x34, 0x12, 7, 0x28, 0x11, 0x26};
    CHECK(!eng_rtc_ds3231_decode(badr, &back));
    uint8_t feb30[7] = {0, 0, 0, 1, 0x30, 0x02, 0x26};
    CHECK(!eng_rtc_ds3231_decode(feb30, &back));

    /* century bit */
    const int64_t t2150 = 5680281600; /* 2150-01-01 */
    CHECK(eng_rtc_ds3231_encode(t2150, r) && (r[5] & 0x80) && r[6] == 0x50);
    CHECK(eng_rtc_ds3231_decode(r, &back) && back == t2150);
    CHECK(!eng_rtc_ds3231_encode(1000, r));
}

static void test_pcf8563(void)
{
    const int64_t t = 1795869296;
    uint8_t r[7];
    CHECK(eng_rtc_pcf8563_encode(t, r));
    CHECK(r[0] == 0x56 && r[1] == 0x34 && r[2] == 0x12 && r[3] == 0x28 && r[4] == 6 && r[5] == 0x11 && r[6] == 0x26);
    int64_t back = 0;
    CHECK(eng_rtc_pcf8563_decode(r, &back) && back == t);
    r[0] |= 0x80; /* VL: low voltage */
    CHECK(!eng_rtc_pcf8563_decode(r, &back));
}

int main(void)
{
    test_calendar();
    test_bcd();
    test_ds3231();
    test_pcf8563();
    if (failures == 0) {
        printf("rtc_codec: all tests passed\n");
    }
    return failures == 0 ? 0 : 1;
}
