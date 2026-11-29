/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_i2c.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "sdkconfig.h"

static const char *TAG = "eng_i2c";

static StaticSemaphore_t lock_buf;
static SemaphoreHandle_t lock;
static portMUX_TYPE init_mux = portMUX_INITIALIZER_UNLOCKED;
static i2c_master_bus_handle_t bus;

static void take(void)
{
    taskENTER_CRITICAL(&init_mux);
    if (lock == NULL) {
        lock = xSemaphoreCreateMutexStatic(&lock_buf);
    }
    taskEXIT_CRITICAL(&init_mux);
    xSemaphoreTake(lock, portMAX_DELAY);
}

esp_err_t eng_i2c_bus(i2c_master_bus_handle_t *out)
{
    take();
    esp_err_t err = ESP_OK;
    if (bus == NULL) {
        const i2c_master_bus_config_t cfg = {
            .i2c_port = -1,
            .sda_io_num = CONFIG_ENG_I2C_SDA_GPIO,
            .scl_io_num = CONFIG_ENG_I2C_SCL_GPIO,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
            .flags.enable_internal_pullup = CONFIG_ENG_I2C_INTERNAL_PULLUPS,
        };
        err = i2c_new_master_bus(&cfg, &bus);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "I2C bus on SDA %d, SCL %d", CONFIG_ENG_I2C_SDA_GPIO, CONFIG_ENG_I2C_SCL_GPIO);
        } else {
            ESP_LOGE(TAG, "Cannot create the I2C bus: %s", esp_err_to_name(err));
            bus = NULL;
        }
    }
    *out = bus;
    xSemaphoreGive(lock);
    return err;
}

esp_err_t eng_i2c_add_device(uint8_t address, uint32_t speed_hz, i2c_master_dev_handle_t *out)
{
    i2c_master_bus_handle_t b;
    esp_err_t err = eng_i2c_bus(&b);
    if (err != ESP_OK) {
        return err;
    }
    if (i2c_master_probe(b, address, 100) != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }
    const i2c_device_config_t dev = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = address,
        .scl_speed_hz = speed_hz ? speed_hz : 100000,
    };
    return i2c_master_bus_add_device(b, &dev, out);
}
