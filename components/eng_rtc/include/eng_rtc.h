/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * eng_rtc: battery-backed real-time clock chip.
 *
 * - At start the system clock is set from the chip, so the device has the
 *   time without network.
 * - When the time is set from elsewhere (NTP, browser; ENG_EVENT_TIME_SET),
 *   it is written to the chip.
 * - Every 6 hours: with NTP the chip is updated, without NTP the system
 *   clock is corrected from the chip (the chip keeps time better).
 *
 * The chip is a driver (eng_rtc_driver_t). Built in: DS3231 (also DS3232,
 * DS1337-compatible register layout) and PCF8563 (also BM8563). Other chips:
 * write a driver and pass it to eng_rtc_set_driver().
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *name;  /**< shown in the overview, e.g. "DS3231" */
    uint8_t address;   /**< 7-bit I2C address */
    uint32_t speed_hz; /**< 0: 100 kHz */
    /**
     * Reads the time (UTC seconds). ESP_ERR_INVALID_STATE when the chip has
     * no valid time (never set, battery empty, oscillator stopped).
     */
    esp_err_t (*read)(i2c_master_dev_handle_t dev, int64_t *utc);
    /** Writes the time and clears the chip's "time invalid" flag. */
    esp_err_t (*write)(i2c_master_dev_handle_t dev, int64_t utc);
    /** Optional (NULL): chip temperature in °C. */
    esp_err_t (*temperature)(i2c_master_dev_handle_t dev, float *celsius);
} eng_rtc_driver_t;

extern const eng_rtc_driver_t eng_rtc_ds3231;
extern const eng_rtc_driver_t eng_rtc_pcf8563;

/**
 * Uses `driver` instead of the chip chosen in menuconfig. Call before
 * eng_start().
 */
void eng_rtc_set_driver(const eng_rtc_driver_t *driver);

#ifdef __cplusplus
}
#endif
