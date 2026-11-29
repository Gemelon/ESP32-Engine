/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_rtc_codec.h"

#include <stddef.h>

static bool leap(int year)
{
    return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

static int month_days(int year, int month)
{
    static const uint8_t days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return days[month - 1] + (month == 2 && leap(year));
}

/* Days since 1970-01-01 (H. Hinnant's days_from_civil). */
static int64_t days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const int64_t yoe = y - era * 400;
    const int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

bool eng_rtc_fields_valid(const eng_rtc_fields_t *f)
{
    return f != NULL && f->year >= 2000 && f->year <= 2199 && f->month >= 1 && f->month <= 12 && f->day >= 1 &&
           f->day <= month_days(f->year, f->month) && f->hour >= 0 && f->hour <= 23 && f->minute >= 0 &&
           f->minute <= 59 && f->second >= 0 && f->second <= 59;
}

int64_t eng_rtc_fields_to_utc(const eng_rtc_fields_t *f)
{
    return days_from_civil(f->year, f->month, f->day) * 86400 + f->hour * 3600 + f->minute * 60 + f->second;
}

void eng_rtc_utc_to_fields(int64_t utc, eng_rtc_fields_t *f)
{
    int64_t days = utc / 86400;
    int64_t rem = utc % 86400;
    if (rem < 0) {
        rem += 86400;
        --days;
    }
    f->hour = (int)(rem / 3600);
    f->minute = (int)(rem / 60 % 60);
    f->second = (int)(rem % 60);
    f->weekday = (int)((days + 4) % 7); /* 1970-01-01 was a Thursday */
    if (f->weekday < 0) {
        f->weekday += 7;
    }
    /* civil_from_days */
    const int64_t z = days + 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int64_t doe = z - era * 146097;
    const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int64_t mp = (5 * doy + 2) / 153;
    f->day = (int)(doy - (153 * mp + 2) / 5 + 1);
    f->month = (int)(mp < 10 ? mp + 3 : mp - 9);
    f->year = (int)(yoe + era * 400 + (f->month <= 2));
}

int eng_rtc_from_bcd(uint8_t value)
{
    return (value & 0x0F) <= 9 && (value >> 4) <= 9 ? (value >> 4) * 10 + (value & 0x0F) : -1;
}

uint8_t eng_rtc_to_bcd(int value)
{
    return (uint8_t)(((value / 10) << 4) | (value % 10));
}

static bool finish(const eng_rtc_fields_t *f, int64_t *utc)
{
    if (!eng_rtc_fields_valid(f)) {
        return false;
    }
    const int64_t value = eng_rtc_fields_to_utc(f);
    if (value < ENG_RTC_VALID_AFTER || value >= ENG_RTC_VALID_BEFORE) {
        return false;
    }
    *utc = value;
    return true;
}

static bool encodable(int64_t utc, eng_rtc_fields_t *f)
{
    if (utc < ENG_RTC_VALID_AFTER || utc >= ENG_RTC_VALID_BEFORE) {
        return false; /* 2025 .. 2199 */
    }
    eng_rtc_utc_to_fields(utc, f);
    return true;
}

/* ---- DS3231 ------------------------------------------------------------------ */

bool eng_rtc_ds3231_decode(const uint8_t r[7], int64_t *utc)
{
    if (r == NULL || utc == NULL) {
        return false;
    }
    eng_rtc_fields_t f = {0};
    f.second = eng_rtc_from_bcd(r[0] & 0x7F);
    f.minute = eng_rtc_from_bcd(r[1] & 0x7F);
    if (r[2] & 0x40) { /* 12-hour mode */
        const int h = eng_rtc_from_bcd(r[2] & 0x1F);
        if (h < 1 || h > 12) {
            return false;
        }
        f.hour = h % 12 + ((r[2] & 0x20) ? 12 : 0);
    } else {
        f.hour = eng_rtc_from_bcd(r[2] & 0x3F);
    }
    f.day = eng_rtc_from_bcd(r[4] & 0x3F);
    f.month = eng_rtc_from_bcd(r[5] & 0x1F);
    const int yy = eng_rtc_from_bcd(r[6]);
    if (yy < 0) {
        return false;
    }
    f.year = 2000 + yy + ((r[5] & 0x80) ? 100 : 0);
    return finish(&f, utc);
}

bool eng_rtc_ds3231_encode(int64_t utc, uint8_t r[7])
{
    eng_rtc_fields_t f;
    if (r == NULL || !encodable(utc, &f)) {
        return false;
    }
    r[0] = eng_rtc_to_bcd(f.second);
    r[1] = eng_rtc_to_bcd(f.minute);
    r[2] = eng_rtc_to_bcd(f.hour); /* 24-hour mode */
    r[3] = (uint8_t)(f.weekday + 1); /* 1..7 */
    r[4] = eng_rtc_to_bcd(f.day);
    r[5] = (uint8_t)(eng_rtc_to_bcd(f.month) | (f.year >= 2100 ? 0x80 : 0));
    r[6] = eng_rtc_to_bcd(f.year % 100);
    return true;
}

/* ---- PCF8563 / BM8563 ---------------------------------------------------------- */

bool eng_rtc_pcf8563_decode(const uint8_t r[7], int64_t *utc)
{
    if (r == NULL || utc == NULL || (r[0] & 0x80)) {
        return false; /* VL: clock integrity not guaranteed */
    }
    eng_rtc_fields_t f = {0};
    f.second = eng_rtc_from_bcd(r[0] & 0x7F);
    f.minute = eng_rtc_from_bcd(r[1] & 0x7F);
    f.hour = eng_rtc_from_bcd(r[2] & 0x3F);
    f.day = eng_rtc_from_bcd(r[3] & 0x3F);
    f.month = eng_rtc_from_bcd(r[5] & 0x1F);
    const int yy = eng_rtc_from_bcd(r[6]);
    if (yy < 0) {
        return false;
    }
    /* Century bit: 0 = 20xx (as written by eng_rtc_pcf8563_encode), 1 = 21xx. */
    f.year = 2000 + yy + ((r[5] & 0x80) ? 100 : 0);
    return finish(&f, utc);
}

bool eng_rtc_pcf8563_encode(int64_t utc, uint8_t r[7])
{
    eng_rtc_fields_t f;
    if (r == NULL || !encodable(utc, &f)) {
        return false;
    }
    r[0] = eng_rtc_to_bcd(f.second); /* VL cleared */
    r[1] = eng_rtc_to_bcd(f.minute);
    r[2] = eng_rtc_to_bcd(f.hour);
    r[3] = eng_rtc_to_bcd(f.day);
    r[4] = (uint8_t)f.weekday; /* 0..6 */
    r[5] = (uint8_t)(eng_rtc_to_bcd(f.month) | (f.year >= 2100 ? 0x80 : 0));
    r[6] = eng_rtc_to_bcd(f.year % 100);
    return true;
}
