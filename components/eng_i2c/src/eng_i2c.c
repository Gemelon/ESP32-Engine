/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_i2c.h"

#include "eng_core.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "sdkconfig.h"

static const char *TAG = "eng_i2c";

static StaticSemaphore_t lock_buf;
static SemaphoreHandle_t lock;
static portMUX_TYPE init_mux = portMUX_INITIALIZER_UNLOCKED;
static i2c_master_bus_handle_t bus;

static const char *GROUP = "i2c";

static const eng_setting_def_t settings[] = {
    ENG_SETTING_GPIO("sda", "SDA GPIO", NULL, CONFIG_ENG_I2C_SDA_GPIO),
    ENG_SETTING_GPIO("scl", "SCL GPIO", NULL, CONFIG_ENG_I2C_SCL_GPIO),
    ENG_SETTING_BOOL("pullups", "Internal pull-ups", "Weak (about 45 kOhm); external 4.7 kOhm pull-ups are better.",
                     CONFIG_ENG_I2C_INTERNAL_PULLUPS, ENG_SETTING_F_HARDWARE),
};

esp_err_t eng_i2c_register_settings(void)
{
    if (eng_settings_find(GROUP, "sda") != NULL) {
        return ESP_OK;
    }
    esp_err_t err = eng_settings_register(GROUP, settings, ENG_ARRAY_SIZE(settings));
    if (err == ESP_OK) {
        err = eng_settings_set_group_title(GROUP, "I2C bus");
    }
    return err;
}

void eng_i2c_pins(eng_pins_t *pins)
{
    const char *module = pins->module;
    pins->module = "I2C bus";
    eng_pins_add(pins, eng_settings_get_int(GROUP, "sda"), "SDA GPIO", true);
    eng_pins_add(pins, eng_settings_get_int(GROUP, "scl"), "SCL GPIO", true);
    pins->module = module;
}

bool eng_i2c_configured(void)
{
    return eng_settings_get_int(GROUP, "sda") >= 0 && eng_settings_get_int(GROUP, "scl") >= 0;
}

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
    if (bus == NULL && (!eng_hw_active() || !eng_i2c_configured())) {
        err = ESP_ERR_INVALID_STATE; /* maker mode not set up, or no pins */
    } else if (bus == NULL) {
        const int sda = eng_settings_get_int(GROUP, "sda");
        const int scl = eng_settings_get_int(GROUP, "scl");
        const i2c_master_bus_config_t cfg = {
            .i2c_port = -1,
            .sda_io_num = sda,
            .scl_io_num = scl,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
            .flags.enable_internal_pullup = eng_settings_get_bool(GROUP, "pullups"),
        };
        err = i2c_new_master_bus(&cfg, &bus);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "I2C bus on SDA %d, SCL %d", sda, scl);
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
