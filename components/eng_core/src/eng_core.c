/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_core_internal.h"
#include "eng_order.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

static const char *TAG = "eng_core";

ESP_EVENT_DEFINE_BASE(ENG_EVENT);

/* Filled by constructors before app_main; never modified afterwards except by eng_start. */
static eng_module_t *registered;
/* Modules in start order followed by unavailable ones. */
static eng_module_t **modules;
static size_t module_total;
static bool started;
static volatile bool stable;
static esp_timer_handle_t stable_timer;

static const eng_setting_def_t enabled_setting[] = {
    ENG_SETTING_BOOL("enabled", "Enabled", "Switches the module on or off.", true,
                     ENG_SETTING_F_REBOOT),
};
static const eng_setting_def_t enabled_setting_off[] = {
    ENG_SETTING_BOOL("enabled", "Enabled", "Switches the module on or off.", false,
                     ENG_SETTING_F_REBOOT),
};

static bool device_name_valid(const char *value)
{
    /* At least one visible character, no leading or trailing spaces. */
    const size_t len = strlen(value);
    return len > 0 && value[0] != ' ' && value[len - 1] != ' ';
}

static const eng_setting_def_t system_settings[] = {
    {
        .key = "name",
        .label = "Device name",
        .help = "Shown in the web interface and used for the network host name.",
        .type = ENG_SETTING_TYPE_STRING,
        .def_str = CONFIG_ENG_DEVICE_NAME,
        .min = 1,
        .max = 32,
        .validate = device_name_valid,
    },
};

void eng_module_register(eng_module_t *module)
{
    /* Runs from constructors: no logging, no allocation. */
    if (module == NULL || started) {
        return;
    }
    for (eng_module_t *m = registered; m; m = m->next_registered) {
        if (m == module) {
            return;
        }
    }
    module->state = ENG_MODULE_REGISTERED;
    module->error = ESP_OK;
    module->next_registered = registered;
    registered = module;
}

const char *eng_module_state_name(eng_module_state_t state)
{
    switch (state) {
    case ENG_MODULE_REGISTERED: return "registered";
    case ENG_MODULE_UNAVAILABLE: return "unavailable";
    case ENG_MODULE_FAILED: return "failed";
    case ENG_MODULE_BLOCKED: return "blocked";
    case ENG_MODULE_DISABLED: return "disabled";
    case ENG_MODULE_INITIALIZED: return "initialized";
    case ENG_MODULE_RUNNING: return "running";
    case ENG_MODULE_STOPPED: return "stopped";
    case ENG_MODULE_WAITING: return "waiting";
    }
    return "unknown";
}

size_t eng_module_count(void)
{
    return module_total;
}

const eng_module_t *eng_module_at(size_t index)
{
    return index < module_total ? modules[index] : NULL;
}

const eng_module_t *eng_module_find(const char *name)
{
    if (name == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < module_total; ++i) {
        if (strcmp(modules[i]->name, name) == 0) {
            return modules[i];
        }
    }
    return NULL;
}

bool eng_module_is_running(const char *name)
{
    const eng_module_t *m = eng_module_find(name);
    return m != NULL && m->state == ENG_MODULE_RUNNING;
}

bool eng_system_is_stable(void)
{
    return stable;
}

static void set_state(eng_module_t *m, eng_module_state_t state, esp_err_t error)
{
    m->state = state;
    m->error = error;
    eng_event_module_t event = {.state = state, .error = error};
    strlcpy(event.module, m->name, sizeof(event.module));
    esp_event_post(ENG_EVENT, ENG_EVENT_MODULE_STATE, &event, sizeof(event), pdMS_TO_TICKS(20));
}

static bool deps_in_state(const eng_module_t *m, eng_module_state_t a, eng_module_state_t b)
{
    for (const char *const *dep = m->depends; dep && *dep; ++dep) {
        const eng_module_t *d = eng_module_find(*dep);
        if (d == NULL || (d->state != a && d->state != b)) {
            return false;
        }
    }
    return true;
}

static int compare_names(const void *a, const void *b)
{
    const eng_module_t *ma = *(eng_module_t *const *)a;
    const eng_module_t *mb = *(eng_module_t *const *)b;
    return strcmp(ma->name, mb->name);
}

static bool valid_module_name(const char *name)
{
    if (name == NULL || name[0] == '\0' || strlen(name) > ENG_NAME_MAX || strcmp(name, "system") == 0) {
        return false;
    }
    for (const char *c = name; *c; ++c) {
        if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_')) {
            return false;
        }
    }
    return true;
}

/* Builds `modules`: start order first, unavailable modules after. */
static esp_err_t build_order(void)
{
    size_t count = 0;
    for (eng_module_t *m = registered; m; m = m->next_registered) {
        ++count;
    }
    eng_module_t **sorted = calloc(count ? count : 1, sizeof(*sorted));
    eng_order_node_t *nodes = calloc(count ? count : 1, sizeof(*nodes));
    size_t *order = calloc(count ? count : 1, sizeof(*order));
    eng_order_result_t *result = calloc(count ? count : 1, sizeof(*result));
    uint8_t *scratch = calloc(count ? count : 1, 1);
    modules = calloc(count ? count : 1, sizeof(*modules));
    if (!sorted || !nodes || !order || !result || !scratch || !modules) {
        free(sorted); free(nodes); free(order); free(result); free(scratch);
        return ESP_ERR_NO_MEM;
    }

    size_t n = 0;
    for (eng_module_t *m = registered; m; m = m->next_registered) {
        sorted[n++] = m;
    }
    /* Name order keeps the start sequence deterministic regardless of link order. */
    qsort(sorted, n, sizeof(*sorted), compare_names);

    size_t usable = 0;
    for (size_t i = 0; i < n; ++i) {
        if (!valid_module_name(sorted[i]->name)) {
            ESP_LOGE(TAG, "Ignoring module with invalid name '%s'",
                     sorted[i]->name ? sorted[i]->name : "(null)");
            sorted[i]->state = ENG_MODULE_UNAVAILABLE;
            sorted[i]->error = ESP_ERR_INVALID_ARG;
            continue;
        }
        sorted[usable++] = sorted[i];
    }
    /* Invalid ones were dropped from the front part; collect them again at the end. */
    size_t tail = usable;
    for (eng_module_t *m = registered; m; m = m->next_registered) {
        if (m->state == ENG_MODULE_UNAVAILABLE) {
            sorted[tail++] = m;
        }
    }

    for (size_t i = 0; i < usable; ++i) {
        nodes[i].name = sorted[i]->name;
        nodes[i].depends = sorted[i]->depends;
    }
    const size_t ordered = eng_order_resolve(nodes, usable, order, result, scratch);

    module_total = 0;
    for (size_t i = 0; i < ordered; ++i) {
        modules[module_total++] = sorted[order[i]];
    }
    for (size_t i = 0; i < usable; ++i) {
        if (result[i] == ENG_ORDER_OK) {
            continue;
        }
        eng_module_t *m = sorted[i];
        m->state = ENG_MODULE_UNAVAILABLE;
        m->error = ESP_ERR_NOT_FOUND;
        const char *reason = result[i] == ENG_ORDER_CYCLE       ? "dependency cycle"
                             : result[i] == ENG_ORDER_DUPLICATE ? "duplicate module name"
                                                                : "missing dependency";
        ESP_LOGE(TAG, "Module '%s' unavailable: %s", m->name, reason);
        modules[module_total++] = m;
    }
    for (size_t i = usable; i < tail; ++i) {
        modules[module_total++] = sorted[i];
    }

    free(sorted); free(nodes); free(order); free(result); free(scratch);
    return ESP_OK;
}

static void on_stable(void *arg)
{
    (void)arg;
    stable = true;
    ESP_LOGI(TAG, "System stable");
    esp_event_post(ENG_EVENT, ENG_EVENT_SYSTEM_STABLE, NULL, 0, pdMS_TO_TICKS(100));
}

static esp_err_t init_nvs(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS partition needs erasing (%s); settings are reset", esp_err_to_name(err));
        err = nvs_flash_erase();
        if (err == ESP_OK) {
            err = nvs_flash_init();
        }
    }
    return err;
}

esp_err_t eng_start(void)
{
    if (started) {
        return ESP_ERR_INVALID_STATE;
    }
    started = true;

    ESP_LOGI(TAG, "ESP32 Engine %s%s%s%s", eng_version(), eng_version_git()[0] ? " (" : "", eng_version_git(),
             eng_version_git()[0] ? ")" : "");
    esp_err_t err = init_nvs();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS unavailable: %s", esp_err_to_name(err));
        return err;
    }
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }
    err = eng_settings_init();
    if (err != ESP_OK) {
        return err;
    }
    err = eng_settings_register("system", system_settings, ENG_ARRAY_SIZE(system_settings));
    if (err != ESP_OK) {
        return err;
    }
    /* Before the modules' init: they read hardware settings there. */
    err = eng_hw_init();
    if (err != ESP_OK) {
        return err;
    }
    err = build_order();
    if (err != ESP_OK) {
        return err;
    }

    /* Init phase: register settings, allocate. */
    for (size_t i = 0; i < module_total; ++i) {
        eng_module_t *m = modules[i];
        if (m->state == ENG_MODULE_UNAVAILABLE) {
            continue;
        }
        if (!deps_in_state(m, ENG_MODULE_INITIALIZED, ENG_MODULE_INITIALIZED)) {
            set_state(m, ENG_MODULE_BLOCKED, ESP_ERR_INVALID_STATE);
            ESP_LOGW(TAG, "Module '%s' blocked: a dependency failed to initialize", m->name);
            continue;
        }
        if (m->can_disable) {
            err = eng_settings_register(m->name, m->off_by_default ? enabled_setting_off : enabled_setting, 1);
            if (err != ESP_OK) {
                set_state(m, ENG_MODULE_FAILED, err);
                continue;
            }
        }
        err = m->init ? m->init() : ESP_OK;
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Module '%s' init failed: %s", m->name, esp_err_to_name(err));
            set_state(m, ENG_MODULE_FAILED, err);
            continue;
        }
        set_state(m, ENG_MODULE_INITIALIZED, ESP_OK);
    }

    /* Start phase. */
    for (size_t i = 0; i < module_total; ++i) {
        eng_module_t *m = modules[i];
        if (m->state != ENG_MODULE_INITIALIZED) {
            continue;
        }
        if (m->can_disable && !eng_settings_get_bool(m->name, "enabled")) {
            set_state(m, ENG_MODULE_DISABLED, ESP_OK);
            continue;
        }
        if (m->hardware && !eng_hw_active()) {
            set_state(m, ENG_MODULE_WAITING, ESP_OK);
            ESP_LOGW(TAG, "Module '%s' waits for the hardware setup", m->name);
            continue;
        }
        if (!deps_in_state(m, ENG_MODULE_RUNNING, ENG_MODULE_RUNNING)) {
            set_state(m, ENG_MODULE_BLOCKED, ESP_ERR_INVALID_STATE);
            ESP_LOGW(TAG, "Module '%s' blocked: a dependency is not running", m->name);
            continue;
        }
        err = m->start ? m->start() : ESP_OK;
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Module '%s' start failed: %s", m->name, esp_err_to_name(err));
            set_state(m, ENG_MODULE_FAILED, err);
            continue;
        }
        set_state(m, ENG_MODULE_RUNNING, ESP_OK);
    }

    for (size_t i = 0; i < module_total; ++i) {
        ESP_LOGI(TAG, "  %-15s %s", modules[i]->name, eng_module_state_name(modules[i]->state));
    }

    const esp_timer_create_args_t args = {.callback = on_stable, .name = "eng_stable"};
    err = esp_timer_create(&args, &stable_timer);
    if (err == ESP_OK) {
        err = esp_timer_start_once(stable_timer, (uint64_t)CONFIG_ENG_STABLE_DELAY_MS * 1000ULL);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Cannot schedule stable event: %s", esp_err_to_name(err));
    }
    return ESP_OK;
}

void eng_status_add(eng_status_t *status, const char *label, const char *fmt, ...)
{
    if (status == NULL || label == NULL || fmt == NULL || status->count >= ENG_STATUS_MAX_ITEMS) {
        return;
    }
    eng_status_item_t *item = &status->items[status->count++];
    strlcpy(item->label, label, sizeof(item->label));
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(item->value, sizeof(item->value), fmt, ap);
    va_end(ap);
}
