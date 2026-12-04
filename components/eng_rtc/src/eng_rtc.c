/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_rtc.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "eng_core.h"
#include "eng_i2c.h"
#include "esp_event.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "eng_rtc";
static const char *MODULE = "rtc";

static const eng_setting_def_t settings[] = {
    ENG_SETTING_BOOL("fitted", "RTC chip fitted", "Uses the I2C bus.", true, ENG_SETTING_F_HARDWARE),
};

#define SYNC_INTERVAL_MS (6UL * 60 * 60 * 1000)
#define NOTIFY_WRITE 1u
#define MAX_DRIFT_S 2

static const eng_rtc_driver_t *driver;
static i2c_master_dev_handle_t dev;
static TaskHandle_t worker;
static volatile bool chip_valid;
static volatile bool write_pending;

void eng_rtc_set_driver(const eng_rtc_driver_t *d)
{
    driver = d;
}

static const eng_rtc_driver_t *configured_driver(void)
{
    if (driver != NULL) {
        return driver;
    }
#if CONFIG_ENG_RTC_DS3231
    return &eng_rtc_ds3231;
#elif CONFIG_ENG_RTC_PCF8563
    return &eng_rtc_pcf8563;
#else
    return NULL;
#endif
}

/* Writes the system time to the chip. */
static void write_chip(void)
{
    if (!eng_time_valid()) {
        return;
    }
    const esp_err_t err = driver->write(dev, (int64_t)time(NULL));
    if (err == ESP_OK) {
        chip_valid = true;
        ESP_LOGI(TAG, "%s set to the system time", driver->name);
    } else {
        ESP_LOGW(TAG, "Cannot write %s: %s", driver->name, esp_err_to_name(err));
    }
}

/* Reads the chip; sets the system time when it is unset or has drifted. */
static void read_chip(bool force)
{
    int64_t utc = 0;
    const esp_err_t err = driver->read(dev, &utc);
    if (err == ESP_ERR_INVALID_STATE) {
        chip_valid = false;
        ESP_LOGW(TAG, "%s has no valid time (new chip or battery empty); set it by NTP or in the browser",
                 driver->name);
        return;
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Cannot read %s: %s", driver->name, esp_err_to_name(err));
        return;
    }
    chip_valid = true;
    const int64_t now = (int64_t)time(NULL);
    if (force || !eng_time_valid() || llabs(now - utc) >= MAX_DRIFT_S) {
        eng_time_set(utc, "rtc");
    }
}

static void worker_task(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t bits = 0;
        const bool notified = xTaskNotifyWait(0, UINT32_MAX, &bits, pdMS_TO_TICKS(SYNC_INTERVAL_MS)) == pdTRUE;
        if (notified && (bits & NOTIFY_WRITE)) {
            write_chip();
            continue;
        }
        /* Every 6 hours: with NTP the chip follows the network time; without NTP
         * the system clock follows the chip, which keeps time better. */
        char source[ENG_NAME_MAX + 1];
        eng_time_source(source, sizeof(source));
        if (strcmp(source, "ntp") == 0) {
            write_chip();
        } else {
            read_chip(false);
        }
    }
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    if (id != ENG_EVENT_TIME_SET || data == NULL) {
        return;
    }
    const eng_event_time_t *ev = data;
    if (strcmp(ev->source, "rtc") == 0) {
        return; /* came from the chip */
    }
    if (worker != NULL) {
        xTaskNotify(worker, NOTIFY_WRITE, eSetBits);
    } else {
        write_pending = true;
    }
}

/* ---- module -------------------------------------------------------------------- */

static esp_err_t rtc_init(void)
{
    esp_err_t err = eng_settings_register(MODULE, settings, ENG_ARRAY_SIZE(settings));
    if (err == ESP_OK) {
        err = eng_i2c_register_settings();
    }
    /* In init, so a time set by a module started earlier is not missed. */
    if (err == ESP_OK) {
        err = esp_event_handler_register(ENG_EVENT, ENG_EVENT_TIME_SET, on_event, NULL);
    }
    return err;
}

static esp_err_t rtc_start(void)
{
    if (!eng_settings_get_bool(MODULE, "fitted") || !eng_i2c_configured()) {
        ESP_LOGI(TAG, "No RTC chip fitted");
        return ESP_OK;
    }
    driver = configured_driver();
    if (driver == NULL || driver->read == NULL || driver->write == NULL) {
        ESP_LOGE(TAG, "No RTC chip driver (menuconfig or eng_rtc_set_driver)");
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = eng_i2c_add_device(driver->address, driver->speed_hz, &dev);
    if (err == ESP_ERR_NOT_FOUND) {
        ESP_LOGE(TAG, "No %s found at I2C address 0x%02x", driver->name, driver->address);
        return err;
    }
    if (err != ESP_OK) {
        return err;
    }
    if (eng_time_valid()) {
        write_chip(); /* the time is already known (set before this module started) */
    } else {
        read_chip(true);
    }
    if (eng_task_create(worker_task, "eng_rtc", 3072, NULL, 3, &worker) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    if (write_pending) {
        xTaskNotify(worker, NOTIFY_WRITE, eSetBits);
    }
    ESP_LOGI(TAG, "%s ready", driver->name);
    return ESP_OK;
}

static void rtc_describe(eng_status_t *st)
{
    if (!eng_settings_get_bool(MODULE, "fitted") || !eng_i2c_configured()) {
        eng_status_add(st, "Chip", "%s", "not fitted");
        return;
    }
    if (driver == NULL || dev == NULL) {
        return;
    }
    eng_status_add(st, "Chip", "%s", driver->name);
    eng_status_add(st, "Chip time", "%s", chip_valid ? "set" : "not set");
    float celsius;
    if (driver->temperature != NULL && driver->temperature(dev, &celsius) == ESP_OK) {
        eng_status_add(st, "Chip temperature", "%.1f °C", (double)celsius);
    }
}

static void rtc_pins(eng_pins_t *pins)
{
    if (eng_settings_get_bool(MODULE, "fitted")) {
        eng_i2c_pins(pins);
    }
}

static eng_module_t rtc_module = {
    .name = "rtc",
    .title = "Real-time clock",
    .init = rtc_init,
    .start = rtc_start,
    .describe = rtc_describe,
    .can_disable = true,
    .hardware = true,
    .pins = rtc_pins,
};
ENG_MODULE_REGISTER(rtc_module);
