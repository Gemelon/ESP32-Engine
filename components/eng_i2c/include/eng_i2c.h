/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * eng_i2c: the shared I2C master bus of the board. ESP-IDF allows one bus
 * per pin pair, so every component that talks to an I2C chip (RTC, sensors,
 * displays) gets its devices from here.
 *
 * Pins are hardware settings of the group "i2c" (sdkconfig values are the
 * defaults; changeable in the maker mode). A module that uses the bus calls
 * eng_i2c_register_settings() in its init and reports eng_i2c_pins() in its
 * `pins` callback.
 */

#pragma once

#include <stdint.h>

#include "driver/i2c_master.h"
#include "eng_pins.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Registers the pin settings (group "i2c"); several calls are fine. Call in a module's init. */
esp_err_t eng_i2c_register_settings(void);

/** Adds SDA and SCL to a module's GPIO list (both required). */
void eng_i2c_pins(eng_pins_t *pins);

/** True when SDA and SCL are assigned (not -1). */
bool eng_i2c_configured(void);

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
