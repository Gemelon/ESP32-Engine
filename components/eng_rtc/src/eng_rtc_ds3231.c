/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * DS3231 / DS3232 (Maxim/Analog Devices), address 0x68.
 */

#include "eng_rtc.h"
#include "eng_rtc_codec.h"

#define REG_TIME 0x00
#define REG_CONTROL 0x0E
#define REG_STATUS 0x0F
#define REG_TEMP 0x11
#define STATUS_OSF 0x80 /* oscillator was stopped: time invalid */
#define TIMEOUT_MS 100

static esp_err_t read_regs(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t *data, size_t len)
{
    return i2c_master_transmit_receive(dev, &reg, 1, data, len, TIMEOUT_MS);
}

static esp_err_t write_reg(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t value)
{
    const uint8_t data[] = {reg, value};
    return i2c_master_transmit(dev, data, sizeof(data), TIMEOUT_MS);
}

static esp_err_t ds3231_read(i2c_master_dev_handle_t dev, int64_t *utc)
{
    uint8_t r[16];
    esp_err_t err = read_regs(dev, REG_TIME, r, sizeof(r));
    if (err != ESP_OK) {
        return err;
    }
    if ((r[REG_STATUS] & STATUS_OSF) || !eng_rtc_ds3231_decode(r, utc)) {
        return ESP_ERR_INVALID_STATE;
    }
    return ESP_OK;
}

static esp_err_t ds3231_write(i2c_master_dev_handle_t dev, int64_t utc)
{
    uint8_t data[8] = {REG_TIME};
    if (!eng_rtc_ds3231_encode(utc, data + 1)) {
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t control = 0, status = 0;
    esp_err_t err = read_regs(dev, REG_CONTROL, &control, 1);
    /* Oscillator on (EOSC=0), no square wave on battery, alarms off, INTCN=1. */
    if (err == ESP_OK) {
        err = write_reg(dev, REG_CONTROL, (uint8_t)((control & ~0xC3) | 0x04));
    }
    if (err == ESP_OK) {
        err = i2c_master_transmit(dev, data, sizeof(data), TIMEOUT_MS);
    }
    if (err == ESP_OK) {
        err = read_regs(dev, REG_STATUS, &status, 1);
    }
    if (err == ESP_OK) {
        err = write_reg(dev, REG_STATUS, (uint8_t)(status & ~STATUS_OSF));
    }
    return err;
}

static esp_err_t ds3231_temperature(i2c_master_dev_handle_t dev, float *celsius)
{
    uint8_t t[2];
    const esp_err_t err = read_regs(dev, REG_TEMP, t, sizeof(t));
    if (err == ESP_OK) {
        *celsius = (float)(int8_t)t[0] + (float)(t[1] >> 6) * 0.25f;
    }
    return err;
}

const eng_rtc_driver_t eng_rtc_ds3231 = {
    .name = "DS3231",
    .address = 0x68,
    .speed_hz = 100000,
    .read = ds3231_read,
    .write = ds3231_write,
    .temperature = ds3231_temperature,
};
