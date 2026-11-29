/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * PCF8563 (NXP) and the compatible BM8563, address 0x51.
 */

#include "eng_rtc.h"
#include "eng_rtc_codec.h"

#define REG_CONTROL1 0x00
#define REG_TIME 0x02
#define TIMEOUT_MS 100

static esp_err_t pcf8563_read(i2c_master_dev_handle_t dev, int64_t *utc)
{
    const uint8_t reg = REG_TIME;
    uint8_t r[7];
    const esp_err_t err = i2c_master_transmit_receive(dev, &reg, 1, r, sizeof(r), TIMEOUT_MS);
    if (err != ESP_OK) {
        return err;
    }
    return eng_rtc_pcf8563_decode(r, utc) ? ESP_OK : ESP_ERR_INVALID_STATE;
}

static esp_err_t pcf8563_write(i2c_master_dev_handle_t dev, int64_t utc)
{
    uint8_t data[8] = {REG_TIME};
    if (!eng_rtc_pcf8563_encode(utc, data + 1)) {
        return ESP_ERR_INVALID_ARG;
    }
    /* Clock running (STOP=0), normal mode. */
    const uint8_t control[] = {REG_CONTROL1, 0x00};
    esp_err_t err = i2c_master_transmit(dev, control, sizeof(control), TIMEOUT_MS);
    if (err == ESP_OK) {
        err = i2c_master_transmit(dev, data, sizeof(data), TIMEOUT_MS);
    }
    return err;
}

const eng_rtc_driver_t eng_rtc_pcf8563 = {
    .name = "PCF8563",
    .address = 0x51,
    .speed_hz = 100000,
    .read = pcf8563_read,
    .write = pcf8563_write,
};
