/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Example of a project module. It follows the same contract as every engine
 * module: one descriptor, settings through eng_core, status for the UI.
 * Its settings appear on the web settings page and its status on the
 * overview without any web code.
 */

#include <string.h>

#include "demo.h"
#include "eng_core.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "demo";
static const char *MODULE = "demo";

static const eng_setting_def_t settings[] = {
    ENG_SETTING_STRING("greeting", "Greeting", "Printed to the log on every tick.", "Hello", 1, 40, 0),
    ENG_SETTING_INT("interval_s", "Tick interval (s)", NULL, 30, 5, 3600, 0),
};

static esp_timer_handle_t timer;
static uint32_t ticks;

static void tick(void *arg)
{
    (void)arg;
    char greeting[41];
    eng_settings_get_str(MODULE, "greeting", greeting, sizeof(greeting));
    ++ticks;
    ESP_LOGI(TAG, "%s (tick %lu)", greeting, (unsigned long)ticks);
}

uint32_t demo_ticks(void)
{
    return ticks;
}

static void restart_timer(void)
{
    const int32_t seconds = eng_settings_get_int(MODULE, "interval_s");
    esp_timer_stop(timer);
    esp_timer_start_periodic(timer, (uint64_t)seconds * 1000000ULL);
}

static void on_setting(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    const eng_event_setting_t *changed = data;
    if (strcmp(changed->module, MODULE) == 0 && strcmp(changed->key, "interval_s") == 0) {
        restart_timer();
    }
}

static esp_err_t demo_init(void)
{
    return eng_settings_register(MODULE, settings, ENG_ARRAY_SIZE(settings));
}

static esp_err_t demo_start(void)
{
    const esp_timer_create_args_t args = {.callback = tick, .name = "demo_tick"};
    esp_err_t err = esp_timer_create(&args, &timer);
    if (err != ESP_OK) {
        return err;
    }
    err = esp_event_handler_register(ENG_EVENT, ENG_EVENT_SETTING_CHANGED, on_setting, NULL);
    if (err != ESP_OK) {
        return err;
    }
    restart_timer();
    return ESP_OK;
}

static void demo_describe(eng_status_t *status)
{
    eng_status_add(status, "Ticks", "%lu", (unsigned long)ticks);
    eng_status_add(status, "Interval", "%ld s", (long)eng_settings_get_int(MODULE, "interval_s"));
}

static eng_module_t demo_module = {
    .name = "demo",
    .title = "Demo",
    .init = demo_init,
    .start = demo_start,
    .describe = demo_describe,
    .can_disable = true,
};
ENG_MODULE_REGISTER(demo_module);
