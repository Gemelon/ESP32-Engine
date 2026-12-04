/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_core_internal.h"

#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"

static const char *TAG = "eng_settings";

typedef union {
    int32_t i;
    char *s;
} value_t;

typedef struct group {
    char module[ENG_NAME_MAX + 1];
    const eng_setting_def_t *defs;
    size_t count;
    value_t *values;
    struct group *next;
} group_t;

static group_t *groups;
static group_t *groups_tail;
static size_t total;
static SemaphoreHandle_t lock;
static StaticSemaphore_t lock_buffer;

/* Hardware settings keep their default outside the maker mode. */
static bool fixed(const eng_setting_def_t *def)
{
    return (def->flags & ENG_SETTING_F_HARDWARE) && eng_hw_use_defaults();
}

static bool is_string_type(const eng_setting_def_t *def)
{
    return def->type == ENG_SETTING_TYPE_STRING || def->type == ENG_SETTING_TYPE_ENUM;
}

static const char *default_str(const eng_setting_def_t *def)
{
    return def->def_str ? def->def_str : "";
}

esp_err_t eng_settings_init(void)
{
    if (lock == NULL) {
        lock = xSemaphoreCreateMutexStatic(&lock_buffer);
    }
    return lock ? ESP_OK : ESP_ERR_NO_MEM;
}

/* Caller holds the lock. */
static bool lookup(const char *module, const char *key, group_t **group, size_t *index)
{
    if (module == NULL || key == NULL) {
        return false;
    }
    for (group_t *g = groups; g; g = g->next) {
        if (strcmp(g->module, module) != 0) {
            continue;
        }
        for (size_t i = 0; i < g->count; ++i) {
            if (strcmp(g->defs[i].key, key) == 0) {
                *group = g;
                *index = i;
                return true;
            }
        }
    }
    return false;
}

static void load_value(nvs_handle_t nvs, const eng_setting_def_t *def, value_t *value)
{
    if (is_string_type(def)) {
        const char *fallback = default_str(def);
        char *stored = NULL;
        size_t len = 0;
        if (nvs && nvs_get_str(nvs, def->key, NULL, &len) == ESP_OK &&
            len <= ENG_SETTING_STRING_LIMIT + 1 && (stored = malloc(len)) != NULL &&
            nvs_get_str(nvs, def->key, stored, &len) == ESP_OK &&
            eng_setting_str_valid(def, stored)) {
            value->s = stored;
            return;
        }
        free(stored);
        value->s = strdup(fallback);
        return;
    }
    int32_t stored = 0;
    if (nvs && nvs_get_i32(nvs, def->key, &stored) == ESP_OK && eng_setting_int_valid(def, stored)) {
        value->i = stored;
    } else {
        value->i = def->def_int;
    }
}

esp_err_t eng_settings_register(const char *module, const eng_setting_def_t *defs, size_t count)
{
    if (lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (module == NULL || strlen(module) == 0 || strlen(module) > ENG_NAME_MAX ||
        (defs == NULL && count > 0)) {
        return ESP_ERR_INVALID_ARG;
    }
    for (size_t i = 0; i < count; ++i) {
        if (!eng_setting_def_valid(&defs[i])) {
            ESP_LOGE(TAG, "%s: invalid definition for '%s'", module,
                     defs[i].key ? defs[i].key : "(null)");
            return ESP_ERR_INVALID_ARG;
        }
        for (size_t k = 0; k < i; ++k) {
            if (strcmp(defs[k].key, defs[i].key) == 0) {
                ESP_LOGE(TAG, "%s: duplicate key '%s'", module, defs[i].key);
                return ESP_ERR_INVALID_ARG;
            }
        }
    }

    group_t *group = calloc(1, sizeof(*group));
    value_t *values = calloc(count ? count : 1, sizeof(*values));
    if (group == NULL || values == NULL) {
        free(group);
        free(values);
        return ESP_ERR_NO_MEM;
    }
    strlcpy(group->module, module, sizeof(group->module));
    group->defs = defs;
    group->count = count;
    group->values = values;

    nvs_handle_t nvs = 0;
    if (nvs_open(module, NVS_READONLY, &nvs) != ESP_OK) {
        nvs = 0; /* namespace does not exist yet: defaults only */
    }
    for (size_t i = 0; i < count; ++i) {
        load_value(nvs, &defs[i], &values[i]);
    }
    if (nvs) {
        nvs_close(nvs);
    }
    for (size_t i = 0; i < count; ++i) {
        if (is_string_type(&defs[i]) && values[i].s == NULL) {
            for (size_t k = 0; k < count; ++k) {
                if (is_string_type(&defs[k])) {
                    free(values[k].s);
                }
            }
            free(values);
            free(group);
            return ESP_ERR_NO_MEM;
        }
    }

    xSemaphoreTake(lock, portMAX_DELAY);
    for (size_t i = 0; i < count; ++i) {
        group_t *g;
        size_t idx;
        if (lookup(module, defs[i].key, &g, &idx)) {
            xSemaphoreGive(lock);
            ESP_LOGE(TAG, "%s: key '%s' already registered", module, defs[i].key);
            for (size_t k = 0; k < count; ++k) {
                if (is_string_type(&defs[k])) {
                    free(values[k].s);
                }
            }
            free(values);
            free(group);
            return ESP_ERR_INVALID_STATE;
        }
    }
    if (groups_tail) {
        groups_tail->next = group;
    } else {
        groups = group;
    }
    groups_tail = group;
    total += count;
    xSemaphoreGive(lock);
    return ESP_OK;
}

static void post_changed(const char *module, const char *key)
{
    eng_event_setting_t event = {0};
    strlcpy(event.module, module, sizeof(event.module));
    strlcpy(event.key, key, sizeof(event.key));
    const esp_err_t err = esp_event_post(ENG_EVENT, ENG_EVENT_SETTING_CHANGED, &event,
                                         sizeof(event), pdMS_TO_TICKS(20));
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Cannot post change of %s.%s: %s", module, key, esp_err_to_name(err));
    }
}

static esp_err_t persist(const char *module, const eng_setting_def_t *def, const value_t *value)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(module, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    err = is_string_type(def) ? nvs_set_str(nvs, def->key, value->s)
                              : nvs_set_i32(nvs, def->key, value->i);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err;
}

static esp_err_t store_int(const char *module, const char *key, int32_t v)
{
    if (lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    group_t *g;
    size_t i;
    if (!lookup(module, key, &g, &i)) {
        xSemaphoreGive(lock);
        return ESP_ERR_NOT_FOUND;
    }
    const eng_setting_def_t *def = &g->defs[i];
    if (fixed(def)) {
        xSemaphoreGive(lock);
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (is_string_type(def)) {
        xSemaphoreGive(lock);
        return ESP_ERR_INVALID_ARG;
    }
    if (!eng_setting_int_valid(def, v)) {
        xSemaphoreGive(lock);
        return ESP_ERR_INVALID_ARG;
    }
    if (g->values[i].i == v) {
        xSemaphoreGive(lock);
        return ESP_OK;
    }
    const value_t next = {.i = v};
    esp_err_t err = persist(module, def, &next);
    if (err == ESP_OK) {
        g->values[i] = next;
    }
    xSemaphoreGive(lock);
    if (err == ESP_OK) {
        post_changed(module, key);
    } else {
        ESP_LOGE(TAG, "Cannot store %s.%s: %s", module, key, esp_err_to_name(err));
    }
    return err;
}

esp_err_t eng_settings_set_bool(const char *module, const char *key, bool value)
{
    return store_int(module, key, value ? 1 : 0);
}

esp_err_t eng_settings_set_int(const char *module, const char *key, int32_t value)
{
    return store_int(module, key, value);
}

esp_err_t eng_settings_set_str(const char *module, const char *key, const char *value)
{
    if (lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (value == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    group_t *g;
    size_t i;
    if (!lookup(module, key, &g, &i)) {
        xSemaphoreGive(lock);
        return ESP_ERR_NOT_FOUND;
    }
    const eng_setting_def_t *def = &g->defs[i];
    if (fixed(def)) {
        xSemaphoreGive(lock);
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (!is_string_type(def) || !eng_setting_str_valid(def, value)) {
        xSemaphoreGive(lock);
        return ESP_ERR_INVALID_ARG;
    }
    if (strcmp(g->values[i].s, value) == 0) {
        xSemaphoreGive(lock);
        return ESP_OK;
    }
    char *copy = strdup(value);
    if (copy == NULL) {
        xSemaphoreGive(lock);
        return ESP_ERR_NO_MEM;
    }
    const value_t next = {.s = copy};
    esp_err_t err = persist(module, def, &next);
    if (err == ESP_OK) {
        free(g->values[i].s);
        g->values[i] = next;
    } else {
        free(copy);
    }
    xSemaphoreGive(lock);
    if (err == ESP_OK) {
        post_changed(module, key);
    } else {
        ESP_LOGE(TAG, "Cannot store %s.%s: %s", module, key, esp_err_to_name(err));
    }
    return err;
}

static esp_err_t parse(const char *module, const char *key, const char *text, bool apply)
{
    if (lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (text == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    const eng_setting_def_t *def = eng_settings_find(module, key);
    if (def == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    if (is_string_type(def)) {
        if (!eng_setting_str_valid(def, text)) {
            return ESP_ERR_INVALID_ARG;
        }
        return apply ? eng_settings_set_str(module, key, text) : ESP_OK;
    }
    int32_t v;
    if (!eng_setting_parse_int(def, text, &v)) {
        return ESP_ERR_INVALID_ARG;
    }
    return apply ? store_int(module, key, v) : ESP_OK;
}

esp_err_t eng_settings_set_from_string(const char *module, const char *key, const char *text)
{
    return parse(module, key, text, true);
}

esp_err_t eng_settings_check_string(const char *module, const char *key, const char *text)
{
    return parse(module, key, text, false);
}

esp_err_t eng_settings_reset(const char *module, const char *key)
{
    const eng_setting_def_t *def = eng_settings_find(module, key);
    if (def == NULL) {
        return ESP_ERR_NOT_FOUND;
    }
    return is_string_type(def) ? eng_settings_set_str(module, key, default_str(def))
                               : store_int(module, key, def->def_int);
}

bool eng_settings_get_bool(const char *module, const char *key)
{
    return eng_settings_get_int(module, key) != 0;
}

int32_t eng_settings_get_int(const char *module, const char *key)
{
    if (lock == NULL) {
        return 0;
    }
    int32_t v = 0;
    xSemaphoreTake(lock, portMAX_DELAY);
    group_t *g;
    size_t i;
    const bool found = lookup(module, key, &g, &i) && !is_string_type(&g->defs[i]);
    if (found) {
        v = fixed(&g->defs[i]) ? g->defs[i].def_int : g->values[i].i;
    }
    xSemaphoreGive(lock);
    if (!found) {
        ESP_LOGW(TAG, "Unknown numeric setting %s.%s", module ? module : "?", key ? key : "?");
    }
    return v;
}

esp_err_t eng_settings_get_str(const char *module, const char *key, char *buf, size_t len)
{
    if (buf == NULL || len == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    buf[0] = '\0';
    if (lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    group_t *g;
    size_t i;
    esp_err_t err = ESP_ERR_NOT_FOUND;
    if (lookup(module, key, &g, &i)) {
        if (is_string_type(&g->defs[i])) {
            const char *value = fixed(&g->defs[i]) ? default_str(&g->defs[i]) : g->values[i].s;
            err = strlcpy(buf, value, len) < len ? ESP_OK : ESP_ERR_INVALID_SIZE;
        } else {
            err = ESP_ERR_INVALID_ARG;
        }
    }
    xSemaphoreGive(lock);
    return err;
}

size_t eng_settings_count(void)
{
    return total;
}

bool eng_settings_at(size_t index, eng_setting_ref_t *ref)
{
    if (lock == NULL || ref == NULL) {
        return false;
    }
    bool found = false;
    xSemaphoreTake(lock, portMAX_DELAY);
    for (group_t *g = groups; g; g = g->next) {
        if (index < g->count) {
            ref->module = g->module;
            ref->def = &g->defs[index];
            found = true;
            break;
        }
        index -= g->count;
    }
    xSemaphoreGive(lock);
    return found;
}

const eng_setting_def_t *eng_settings_find(const char *module, const char *key)
{
    if (lock == NULL) {
        return NULL;
    }
    const eng_setting_def_t *def = NULL;
    xSemaphoreTake(lock, portMAX_DELAY);
    group_t *g;
    size_t i;
    if (lookup(module, key, &g, &i)) {
        def = &g->defs[i];
    }
    xSemaphoreGive(lock);
    return def;
}

bool eng_settings_is_set(const char *module, const char *key)
{
    if (lock == NULL) {
        return false;
    }
    bool differs = false;
    xSemaphoreTake(lock, portMAX_DELAY);
    group_t *g;
    size_t i;
    if (lookup(module, key, &g, &i)) {
        const eng_setting_def_t *def = &g->defs[i];
        differs = !fixed(def) && (is_string_type(def) ? strcmp(g->values[i].s, default_str(def)) != 0
                                                      : g->values[i].i != def->def_int);
    }
    xSemaphoreGive(lock);
    return differs;
}

/* ---- titles of groups that are not modules ---------------------------------- */

#define GROUP_TITLES_MAX 8

static struct {
    char group[ENG_NAME_MAX + 1];
    const char *title;
} group_titles[GROUP_TITLES_MAX];

esp_err_t eng_settings_set_group_title(const char *group, const char *title)
{
    if (group == NULL || title == NULL || strlen(group) > ENG_NAME_MAX || lock == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = ESP_ERR_NO_MEM;
    xSemaphoreTake(lock, portMAX_DELAY);
    for (size_t i = 0; i < GROUP_TITLES_MAX; ++i) {
        if (group_titles[i].title == NULL || strcmp(group_titles[i].group, group) == 0) {
            strlcpy(group_titles[i].group, group, sizeof(group_titles[i].group));
            group_titles[i].title = title;
            err = ESP_OK;
            break;
        }
    }
    xSemaphoreGive(lock);
    return err;
}

const char *eng_settings_group_title(const char *group)
{
    if (group == NULL) {
        return "";
    }
    if (strcmp(group, "system") == 0) {
        return "System";
    }
    const eng_module_t *m = eng_module_find(group);
    if (m != NULL && m->title != NULL) {
        return m->title;
    }
    const char *title = group;
    if (lock != NULL) {
        xSemaphoreTake(lock, portMAX_DELAY);
        for (size_t i = 0; i < GROUP_TITLES_MAX && group_titles[i].title; ++i) {
            if (strcmp(group_titles[i].group, group) == 0) {
                title = group_titles[i].title;
            }
        }
        xSemaphoreGive(lock);
    }
    return title;
}
