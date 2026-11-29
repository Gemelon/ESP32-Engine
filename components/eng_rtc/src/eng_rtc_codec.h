/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Platform-independent date arithmetic and register layouts of the built-in
 * chips. Host-tested (tests/host/test_rtc_codec.c).
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

/** Times before 2025-01-01 count as "not set". */
#define ENG_RTC_VALID_AFTER INT64_C(1735689600)
/** 2200-01-01: end of the range of the chips (two-digit year plus century bit). */
#define ENG_RTC_VALID_BEFORE INT64_C(7258118400)

typedef struct {
    int year, month, day;      /**< 2000.., 1..12, 1..31 */
    int hour, minute, second;  /**< 0..23, 0..59, 0..59 */
    int weekday;               /**< 0 = Sunday .. 6 = Saturday */
} eng_rtc_fields_t;

bool eng_rtc_fields_valid(const eng_rtc_fields_t *f);
/** Fields (UTC) to seconds since 1970. */
int64_t eng_rtc_fields_to_utc(const eng_rtc_fields_t *f);
void eng_rtc_utc_to_fields(int64_t utc, eng_rtc_fields_t *f);

/** BCD helpers; eng_rtc_from_bcd returns -1 for invalid digits. */
int eng_rtc_from_bcd(uint8_t value);
uint8_t eng_rtc_to_bcd(int value);

/** DS3231 registers 0x00..0x06. */
bool eng_rtc_ds3231_decode(const uint8_t r[7], int64_t *utc);
bool eng_rtc_ds3231_encode(int64_t utc, uint8_t r[7]);

/** PCF8563 registers 0x02..0x08 (VL bit in r[0] means "time invalid"). */
bool eng_rtc_pcf8563_decode(const uint8_t r[7], int64_t *utc);
bool eng_rtc_pcf8563_encode(int64_t utc, uint8_t r[7]);
