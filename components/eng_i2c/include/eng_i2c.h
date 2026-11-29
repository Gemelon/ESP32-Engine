/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * eng_i2c: the shared I2C master bus of the board (pins in menuconfig).
 * ESP-IDF allows one bus per pin pair, so every component that talks to an
 * I2C chip (RTC, sensors, displays) gets its devices from here.
 */

#pragma once

#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Returns the bus; created on the first call. Thread-safe. */
esp_err_t eng_i2c_bus(i2c_master_bus_handle_t *out);

/**
 * Adds a device with a 7-bit address. `speed_hz` 0 means 100 kHz.
 * ESP_ERR_NOT_FOUND when no device answers at that address.
 */
esp_err_t eng_i2c_add_device(uint8_t address, uint32_t speed_hz, i2c_master_dev_handle_t *out);

#ifdef __cplusplus
}
#endif
