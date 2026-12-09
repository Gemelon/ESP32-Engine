/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_storage_internal.h"
#include "eng_storage_path.h"

#include <string.h>
#include <sys/stat.h>

#include "eng_core.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "eng_storage";

ESP_EVENT_DEFINE_BASE(ENG_STORAGE_EVENT);

storage_medium_t storage_media[ENG_STORAGE_MEDIUM_COUNT];
portMUX_TYPE storage_mux = portMUX_INITIALIZER_UNLOCKED;

#define TASK_PERIOD_MS 500
#define USAGE_REFRESH_MS 60000

/* Lock watchdog. A task holding a medium longer than WARN is logged (with
 * its name) every WARN interval; after RESTART the device restarts, because
 * a stuck holder blocks recording and the file manager until a reset.
 * 0 disables the restart. */
#ifdef CONFIG_ENG_STORAGE_LOCK_WARN_S
#define LOCK_WARN_MS (CONFIG_ENG_STORAGE_LOCK_WARN_S * 1000)
#else
#define LOCK_WARN_MS 30000
#endif
#ifdef CONFIG_ENG_STORAGE_LOCK_RESTART_S
#define LOCK_RESTART_MS (CONFIG_ENG_STORAGE_LOCK_RESTART_S * 1000)
#else
#define LOCK_RESTART_MS 300000
#endif

/* ---- state ------------------------------------------------------------- */

void storage_set_state(eng_storage_medium_t m, bool configured, bool present, bool mounted,
                       bool needs_format, const char *message)
{
    taskENTER_CRITICAL(&storage_mux);
    eng_storage_info_t *i = &storage_media[m].info;
    i->configured = configured;
    i->present = present;
    i->mounted = mounted;
    i->needs_format = needs_format;
    if (!mounted) {
        i->size_known = false;
        i->total_bytes = 0;
        i->used_bytes = 0;
    }
    strlcpy(i->message, message ? message : "", sizeof(i->message));
    taskEXIT_CRITICAL(&storage_mux);
}

void storage_set_usage(eng_storage_medium_t m, bool known, uint64_t total, uint64_t used)
{
    taskENTER_CRITICAL(&storage_mux);
    eng_storage_info_t *i = &storage_media[m].info;
    i->size_known = known;
    i->total_bytes = total;
    i->used_bytes = used;
    taskEXIT_CRITICAL(&storage_mux);
}

void storage_post(eng_storage_event_id_t id, eng_storage_medium_t m)
{
    esp_event_post(ENG_STORAGE_EVENT, id, &m, sizeof(m), pdMS_TO_TICKS(20));
}

/* ---- public helpers ------------------------------------------------------ */

const char *eng_storage_medium_name(eng_storage_medium_t medium)
{
    return medium == ENG_STORAGE_SD ? "sd" : "flash";
}

bool eng_storage_medium_from_name(const char *name, eng_storage_medium_t *medium)
{
    if (name == NULL || medium == NULL) {
        return false;
    }
    if (strcmp(name, "flash") == 0) {
        *medium = ENG_STORAGE_FLASH;
        return true;
    }
    if (strcmp(name, "sd") == 0) {
        *medium = ENG_STORAGE_SD;
        return true;
    }
    return false;
}

const char *eng_storage_root(eng_storage_medium_t medium)
{
#if CONFIG_ENG_STORAGE_SD
    if (medium == ENG_STORAGE_SD) {
        return CONFIG_ENG_STORAGE_SD_MOUNT;
    }
#endif
    return medium == ENG_STORAGE_SD ? "/sd" : CONFIG_ENG_STORAGE_FLASH_MOUNT;
}

void eng_storage_get_info(eng_storage_medium_t medium, eng_storage_info_t *info)
{
    if (info == NULL) {
        return;
    }
    if (medium >= ENG_STORAGE_MEDIUM_COUNT) {
        memset(info, 0, sizeof(*info));
        return;
    }
    taskENTER_CRITICAL(&storage_mux);
    *info = storage_media[medium].info;
    taskEXIT_CRITICAL(&storage_mux);
}

bool eng_storage_is_mounted(eng_storage_medium_t medium)
{
    eng_storage_info_t info;
    eng_storage_get_info(medium, &info);
    return info.mounted;
}

esp_err_t eng_storage_acquire(eng_storage_medium_t medium, TickType_t timeout)
{
    if (medium >= ENG_STORAGE_MEDIUM_COUNT || storage_media[medium].lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    storage_medium_t *sm = &storage_media[medium];
    if (xSemaphoreTakeRecursive(sm->lock, timeout) != pdTRUE) {
        if (timeout > 0 && sm->held_since != 0) {
            TaskHandle_t holder = sm->holder;
            ESP_LOGW(TAG, "%s lock wait timed out; held by '%s' for %lu ms",
                     eng_storage_medium_name(medium), holder ? pcTaskGetName(holder) : "?",
                     (unsigned long)pdTICKS_TO_MS(xTaskGetTickCount() - sm->held_since));
        }
        return ESP_ERR_TIMEOUT;
    }
    if (!eng_storage_is_mounted(medium)) {
        xSemaphoreGiveRecursive(sm->lock);
        return ESP_ERR_INVALID_STATE;
    }
    if (sm->hold_depth++ == 0) {
        sm->holder = xTaskGetCurrentTaskHandle();
        TickType_t now = xTaskGetTickCount();
        sm->held_since = now ? now : 1;
        sm->last_progress = sm->held_since;
    }
    return ESP_OK;
}

void eng_storage_release(eng_storage_medium_t medium)
{
    if (medium < ENG_STORAGE_MEDIUM_COUNT && storage_media[medium].lock) {
        storage_medium_t *sm = &storage_media[medium];
        if (sm->hold_depth > 0 && sm->holder == xTaskGetCurrentTaskHandle() &&
            --sm->hold_depth == 0) {
            sm->held_since = 0;
            sm->last_progress = 0;
            sm->holder = NULL;
            sm->last_hold_warning = 0;
        }
        xSemaphoreGiveRecursive(sm->lock);
    }
}

void eng_storage_keepalive(eng_storage_medium_t medium)
{
    if (medium < ENG_STORAGE_MEDIUM_COUNT &&
        storage_media[medium].holder == xTaskGetCurrentTaskHandle()) {
        TickType_t now = xTaskGetTickCount();
        storage_media[medium].last_progress = now ? now : 1;
    }
}

/* Runs in the storage task. */
static void check_lock_holders(void)
{
    const TickType_t now = xTaskGetTickCount();
    for (size_t m = 0; m < ENG_STORAGE_MEDIUM_COUNT; ++m) {
        storage_medium_t *sm = &storage_media[m];
        const TickType_t since = sm->held_since;
        if (since == 0) {
            continue;
        }
        const TickType_t held = now - since;
        if (held < pdMS_TO_TICKS(LOCK_WARN_MS)) {
            continue;
        }
        TaskHandle_t holder = sm->holder;
        const char *name = holder ? pcTaskGetName(holder) : "?";
        /* Restart only when the holder shows no progress (keepalive) either. */
        const TickType_t progress = sm->last_progress;
        const TickType_t stalled = progress != 0 ? now - progress : held;
        if (LOCK_RESTART_MS > 0 && stalled >= pdMS_TO_TICKS(LOCK_RESTART_MS)) {
            ESP_LOGE(TAG, "%s lock held by '%s' for %lu s without progress; restarting the device",
                     eng_storage_medium_name((eng_storage_medium_t)m), name,
                     (unsigned long)(pdTICKS_TO_MS(stalled) / 1000));
            vTaskDelay(pdMS_TO_TICKS(500)); /* let the log line reach the console */
            esp_restart();
        }
        if (sm->last_hold_warning == 0 ||
            now - sm->last_hold_warning >= pdMS_TO_TICKS(LOCK_WARN_MS)) {
            sm->last_hold_warning = now;
            ESP_LOGW(TAG, "%s lock held by '%s' for %lu s (last progress %lu s ago)",
                     eng_storage_medium_name((eng_storage_medium_t)m), name,
                     (unsigned long)(pdTICKS_TO_MS(held) / 1000),
                     (unsigned long)(pdTICKS_TO_MS(stalled) / 1000));
        }
    }
}

esp_err_t eng_storage_path(eng_storage_medium_t medium, const char *rel, char *out, size_t len)
{
    if (medium >= ENG_STORAGE_MEDIUM_COUNT || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    char norm[256];
    if (!eng_storage_path_normalize(rel ? rel : "", norm, sizeof(norm))) {
        return ESP_ERR_INVALID_ARG;
    }
    return eng_storage_path_join(eng_storage_root(medium), norm, out, len) ? ESP_OK
                                                                            : ESP_ERR_INVALID_SIZE;
}

esp_err_t eng_storage_find(const char *rel, char *out, size_t len, eng_storage_medium_t *found)
{
    static const eng_storage_medium_t order[] = {ENG_STORAGE_SD, ENG_STORAGE_FLASH};
    for (size_t k = 0; k < 2; ++k) {
        const eng_storage_medium_t m = order[k];
        esp_err_t err = eng_storage_path(m, rel, out, len);
        if (err != ESP_OK) {
            return err;
        }
        if (eng_storage_acquire(m, pdMS_TO_TICKS(200)) != ESP_OK) {
            continue;
        }
        struct stat st;
        const bool exists = stat(out, &st) == 0 && S_ISREG(st.st_mode);
        eng_storage_release(m);
        if (exists) {
            if (found) {
                *found = m;
            }
            return ESP_OK;
        }
    }
    out[0] = '\0';
    return ESP_ERR_NOT_FOUND;
}

void eng_storage_notify_changed(eng_storage_medium_t medium)
{
    if (medium < ENG_STORAGE_MEDIUM_COUNT) {
        storage_media[medium].usage_dirty = true;
    }
}

bool eng_storage_format_allowed(void)
{
#if CONFIG_ENG_STORAGE_FORMAT
    return true;
#else
    return false;
#endif
}

/* ---- internal flash ------------------------------------------------------- */

static bool flash_ok;

static void flash_refresh_usage(void)
{
    size_t total = 0, used = 0;
    if (flash_ok && esp_littlefs_info(CONFIG_ENG_STORAGE_FLASH_PARTITION, &total, &used) == ESP_OK) {
        storage_set_usage(ENG_STORAGE_FLASH, true, total, used);
    }
}

static void flash_mount(void)
{
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY,
                                                           CONFIG_ENG_STORAGE_FLASH_PARTITION);
    if (part == NULL) {
        ESP_LOGW(TAG, "No partition '%s' in the partition table; internal storage unavailable",
                 CONFIG_ENG_STORAGE_FLASH_PARTITION);
        storage_set_state(ENG_STORAGE_FLASH, false, false, false, false,
                          "No storage partition in the partition table.");
        return;
    }
    const esp_vfs_littlefs_conf_t conf = {
        .base_path = CONFIG_ENG_STORAGE_FLASH_MOUNT,
        .partition_label = CONFIG_ENG_STORAGE_FLASH_PARTITION,
        /* Internal storage of a new device is empty; it must be formatted once. */
        .format_if_mount_failed = true,
        .dont_mount = false,
    };
    const esp_err_t err = esp_vfs_littlefs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Cannot mount internal storage: %s", esp_err_to_name(err));
        storage_set_state(ENG_STORAGE_FLASH, true, true, false, false, "Internal storage cannot be mounted.");
        return;
    }
    flash_ok = true;
    storage_set_state(ENG_STORAGE_FLASH, true, true, true, false, "Ready.");
    flash_refresh_usage();
    ESP_LOGI(TAG, "Internal storage mounted at %s (%u KiB)", CONFIG_ENG_STORAGE_FLASH_MOUNT,
             (unsigned)(part->size / 1024));
    storage_post(ENG_STORAGE_EVENT_MOUNTED, ENG_STORAGE_FLASH);
}

esp_err_t eng_storage_format(eng_storage_medium_t medium)
{
    if (!eng_storage_format_allowed()) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (medium == ENG_STORAGE_SD) {
        return storage_sd_format();
    }
    if (medium != ENG_STORAGE_FLASH || !flash_ok) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTakeRecursive(storage_media[ENG_STORAGE_FLASH].lock, portMAX_DELAY);
    ESP_LOGW(TAG, "Formatting internal storage");
    const esp_err_t err = esp_littlefs_format(CONFIG_ENG_STORAGE_FLASH_PARTITION);
    xSemaphoreGiveRecursive(storage_media[ENG_STORAGE_FLASH].lock);
    if (err == ESP_OK) {
        flash_refresh_usage();
        storage_post(ENG_STORAGE_EVENT_FORMATTED, ENG_STORAGE_FLASH);
    } else {
        ESP_LOGE(TAG, "Formatting internal storage failed: %s", esp_err_to_name(err));
    }
    return err;
}

/* ---- task ----------------------------------------------------------------- */

static void storage_task(void *arg)
{
    (void)arg;
    TickType_t last_usage = xTaskGetTickCount();
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(TASK_PERIOD_MS));
        check_lock_holders();
        storage_sd_poll();
        const bool periodic = xTaskGetTickCount() - last_usage >= pdMS_TO_TICKS(USAGE_REFRESH_MS);
        if (periodic || storage_media[ENG_STORAGE_FLASH].usage_dirty) {
            storage_media[ENG_STORAGE_FLASH].usage_dirty = false;
            flash_refresh_usage();
        }
        if (periodic || storage_media[ENG_STORAGE_SD].usage_dirty) {
            storage_media[ENG_STORAGE_SD].usage_dirty = false;
            storage_sd_refresh_usage();
        }
        if (periodic) {
            last_usage = xTaskGetTickCount();
        }
    }
}

/* ---- module ----------------------------------------------------------------- */

static esp_err_t storage_init(void)
{
    for (size_t i = 0; i < ENG_STORAGE_MEDIUM_COUNT; ++i) {
        storage_media[i].lock = xSemaphoreCreateRecursiveMutex();
        if (storage_media[i].lock == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }
    storage_set_state(ENG_STORAGE_SD, false, false, false, false, "SD card support is disabled.");
    return storage_sd_register_settings();
}

static esp_err_t storage_start(void)
{
    flash_mount();
    esp_err_t err = storage_sd_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SD card support unavailable: %s", esp_err_to_name(err));
    }
    if (eng_task_create(storage_task, "eng_storage", 4096, NULL, 3, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

static void add_medium_status(eng_status_t *st, const char *label, eng_storage_medium_t m)
{
    eng_storage_info_t i;
    eng_storage_get_info(m, &i);
    if (i.mounted && i.size_known) {
        eng_status_add(st, label, "%lu / %lu KiB", (unsigned long)(i.used_bytes / 1024),
                       (unsigned long)(i.total_bytes / 1024));
    } else {
        eng_status_add(st, label, "%s", i.message);
    }
}

static void storage_describe(eng_status_t *st)
{
    add_medium_status(st, "Internal storage", ENG_STORAGE_FLASH);
#if CONFIG_ENG_STORAGE_SD
    add_medium_status(st, "SD card", ENG_STORAGE_SD);
#endif
    eng_status_add(st, "Formatting", "%s", eng_storage_format_allowed() ? "allowed" : "disabled");
    const TickType_t since = storage_media[ENG_STORAGE_SD].held_since;
    TaskHandle_t holder = storage_media[ENG_STORAGE_SD].holder;
    if (since != 0 && xTaskGetTickCount() - since >= pdMS_TO_TICKS(2000)) {
        eng_status_add(st, "SD lock", "held by %s for %lu s", holder ? pcTaskGetName(holder) : "?",
                       (unsigned long)(pdTICKS_TO_MS(xTaskGetTickCount() - since) / 1000));
    }
}

/* Internal storage uses no GPIO; the SD card only when the hardware is
 * active (storage_sd_init), so the module itself is not `hardware`. */
static eng_module_t storage_module = {
    .name = ENG_STORAGE_MODULE,
    .title = "Storage",
    .init = storage_init,
    .start = storage_start,
    .describe = storage_describe,
    .can_disable = true,
    .pins = storage_sd_pins,
};
ENG_MODULE_REGISTER(storage_module);
