/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_core_internal.h"

#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "esp_log.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

static const char *TAG = "eng_system";
static volatile bool pending;

esp_err_t eng_device_name(char *buf, size_t len)
{
    return eng_settings_get_str("system", "name", buf, len);
}

void eng_device_id(char out[13])
{
    uint8_t mac[6] = {0};
    if (esp_efuse_mac_get_default(mac) != ESP_OK) {
        memset(mac, 0, sizeof(mac));
    }
    snprintf(out, 13, "%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

uint32_t eng_uptime_s(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000000LL);
}

typedef struct {
    uint32_t delay_ms;
    bool erase;
} restart_job_t;

static restart_job_t job;

static void restart_task(void *arg)
{
    const restart_job_t *j = arg;
    vTaskDelay(pdMS_TO_TICKS(j->delay_ms));
    if (j->erase) {
        ESP_LOGW(TAG, "Factory reset: erasing all settings");
        nvs_flash_deinit();
        const esp_err_t err = nvs_flash_erase();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Erasing NVS failed: %s", esp_err_to_name(err));
        }
    }
    ESP_LOGI(TAG, "Restarting");
    esp_restart();
}

static esp_err_t schedule(uint32_t delay_ms, bool erase)
{
    if (pending) {
        return ESP_ERR_INVALID_STATE;
    }
    pending = true;
    job.delay_ms = delay_ms;
    job.erase = erase;
    esp_event_post(ENG_EVENT, ENG_EVENT_RESTARTING, NULL, 0, pdMS_TO_TICKS(50));
    if (eng_task_create(restart_task, "eng_restart", 3072, &job, 5, NULL) != pdPASS) {
        pending = false;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t eng_system_restart(uint32_t delay_ms)
{
    return schedule(delay_ms, false);
}

esp_err_t eng_system_factory_reset(uint32_t delay_ms)
{
    return schedule(delay_ms, true);
}

/* ---- identify --------------------------------------------------------------- */

static bool identify_available;

void eng_identify_set_available(void)
{
    identify_available = true;
}

bool eng_identify_available(void)
{
    return identify_available;
}

esp_err_t eng_identify(uint32_t duration_ms)
{
    if (!identify_available) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    return esp_event_post(ENG_EVENT, ENG_EVENT_IDENTIFY, &duration_ms, sizeof(duration_ms), pdMS_TO_TICKS(50));
}

/* ---- time ------------------------------------------------------------------- */

#define TIME_VALID_AFTER 1735689600 /* 2025-01-01 */

static portMUX_TYPE time_lock = portMUX_INITIALIZER_UNLOCKED;
static char time_source[ENG_NAME_MAX + 1];

bool eng_time_valid(void)
{
    return time(NULL) >= TIME_VALID_AFTER;
}

esp_err_t eng_time_set(int64_t utc, const char *source)
{
    if (utc < TIME_VALID_AFTER || source == NULL || source[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    const struct timeval tv = {.tv_sec = (time_t)utc, .tv_usec = 0};
    if (settimeofday(&tv, NULL) != 0) {
        return ESP_FAIL;
    }
    eng_event_time_t ev = {.utc = utc};
    snprintf(ev.source, sizeof(ev.source), "%s", source);
    taskENTER_CRITICAL(&time_lock);
    memcpy(time_source, ev.source, sizeof(time_source));
    taskEXIT_CRITICAL(&time_lock);
    ESP_LOGI(TAG, "Time set from %s", ev.source);
    return esp_event_post(ENG_EVENT, ENG_EVENT_TIME_SET, &ev, sizeof(ev), pdMS_TO_TICKS(50));
}

void eng_time_source(char *buf, size_t len)
{
    taskENTER_CRITICAL(&time_lock);
    snprintf(buf, len, "%s", time_source);
    taskEXIT_CRITICAL(&time_lock);
}

/* ---- tasks ---- */

BaseType_t eng_task_core(void)
{
#if CONFIG_ENG_TASK_CORE >= 0
    return CONFIG_ENG_TASK_CORE;
#else
    return tskNO_AFFINITY;
#endif
}

BaseType_t eng_task_create(TaskFunction_t fn, const char *name, uint32_t stack_size,
                           void *arg, UBaseType_t priority, TaskHandle_t *handle)
{
    return xTaskCreatePinnedToCore(fn, name, stack_size, arg, priority, handle, eng_task_core());
}

const char *eng_version(void)
{
    return ENG_VERSION;
}

const char *eng_version_git(void)
{
#ifdef ENG_GIT_DESCRIBE
    return ENG_GIT_DESCRIBE;
#else
    return "";
#endif
}
