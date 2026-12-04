/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_web_internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "eng_core.h"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_system.h"
#include "sdkconfig.h"

#define SETTINGS_BODY_MAX 8192

static esp_err_t send_cjson_status(httpd_req_t *req, const char *status, cJSON *root)
{
    char *body = root ? cJSON_PrintUnformatted(root) : NULL;
    cJSON_Delete(root);
    if (body == NULL) {
        return eng_web_send_error(req, "500 Internal Server Error", "Out of memory.");
    }
    const esp_err_t err = eng_web_send_json(req, status, body);
    cJSON_free(body);
    return err;
}

static esp_err_t send_cjson(httpd_req_t *req, cJSON *root)
{
    return send_cjson_status(req, "200 OK", root);
}

static const char *chip_name(void)
{
    return CONFIG_IDF_TARGET;
}

/* GET /api/status */
static esp_err_t status_get(httpd_req_t *req)
{
    const esp_app_desc_t *app = esp_app_get_description();
    char name[33];
    char id[13];
    eng_device_name(name, sizeof(name));
    eng_device_id(id);
    esp_chip_info_t chip;
    esp_chip_info(&chip);

    cJSON *root = cJSON_CreateObject();
    cJSON *device = cJSON_AddObjectToObject(root, "device");
    cJSON_AddStringToObject(device, "name", name);
    cJSON_AddStringToObject(device, "id", id);
    cJSON_AddStringToObject(device, "project", app->project_name);
    cJSON_AddStringToObject(device, "version", app->version);
    cJSON_AddStringToObject(device, "idf", esp_get_idf_version());
    cJSON_AddStringToObject(device, "engine", eng_version());
    cJSON_AddStringToObject(device, "engineGit", eng_version_git());
    cJSON_AddStringToObject(device, "chip", chip_name());
    cJSON_AddNumberToObject(device, "revision", chip.revision);
    cJSON_AddNumberToObject(device, "uptime", eng_uptime_s());
    cJSON_AddNumberToObject(device, "heapFree", (double)esp_get_free_heap_size());
    cJSON_AddNumberToObject(device, "heapMin", (double)esp_get_minimum_free_heap_size());
    cJSON_AddBoolToObject(device, "stable", eng_system_is_stable());

    cJSON *modules = cJSON_AddArrayToObject(root, "modules");
    eng_status_t *st = malloc(sizeof(*st));
    for (size_t i = 0; i < eng_module_count(); ++i) {
        const eng_module_t *m = eng_module_at(i);
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "name", m->name);
        cJSON_AddStringToObject(item, "title", m->title ? m->title : m->name);
        cJSON_AddStringToObject(item, "state", eng_module_state_name(m->state));
        if (m->error != ESP_OK) {
            cJSON_AddStringToObject(item, "error", esp_err_to_name(m->error));
        }
        cJSON *items = cJSON_AddArrayToObject(item, "items");
        if (st && m->describe && m->state == ENG_MODULE_RUNNING) {
            memset(st, 0, sizeof(*st));
            m->describe(st);
            for (size_t k = 0; k < st->count; ++k) {
                cJSON *entry = cJSON_CreateObject();
                cJSON_AddStringToObject(entry, "label", st->items[k].label);
                cJSON_AddStringToObject(entry, "value", st->items[k].value);
                cJSON_AddItemToArray(items, entry);
            }
        }
        cJSON_AddItemToArray(modules, item);
    }
    free(st);
    return send_cjson(req, root);
}

static const char *type_name(eng_setting_type_t type)
{
    switch (type) {
    case ENG_SETTING_TYPE_BOOL: return "bool";
    case ENG_SETTING_TYPE_INT: return "int";
    case ENG_SETTING_TYPE_STRING: return "string";
    case ENG_SETTING_TYPE_ENUM: return "enum";
    }
    return "string";
}

static const char *group_title(const char *module)
{
    return eng_settings_group_title(module);
}

static cJSON *find_group(cJSON *groups, const char *module)
{
    cJSON *g;
    cJSON_ArrayForEach(g, groups) {
        const cJSON *name = cJSON_GetObjectItemCaseSensitive(g, "module");
        if (cJSON_IsString(name) && strcmp(name->valuestring, module) == 0) {
            return g;
        }
    }
    return NULL;
}

/* Hardware settings are only on the Hardware page (maker mode). */
static bool listed(const eng_setting_def_t *d, bool hardware)
{
    if (d->flags & ENG_SETTING_F_HIDDEN) {
        return false;
    }
    return ((d->flags & ENG_SETTING_F_HARDWARE) != 0) == hardware;
}

/* Fills `groups` with the settings of the settings page or the Hardware page. */
static bool add_settings(cJSON *groups, bool hardware)
{
    char *text = malloc(ENG_SETTING_STRING_LIMIT + 1);
    if (text == NULL) {
        return false;
    }
    eng_setting_ref_t ref;
    for (size_t i = 0; eng_settings_at(i, &ref); ++i) {
        const eng_setting_def_t *d = ref.def;
        if (!listed(d, hardware)) {
            continue;
        }
        cJSON *group = find_group(groups, ref.module);
        if (group == NULL) {
            group = cJSON_CreateObject();
            cJSON_AddStringToObject(group, "module", ref.module);
            cJSON_AddStringToObject(group, "title", group_title(ref.module));
            cJSON_AddArrayToObject(group, "settings");
            cJSON_AddItemToArray(groups, group);
        }
        cJSON *s = cJSON_CreateObject();
        cJSON_AddStringToObject(s, "key", d->key);
        cJSON_AddStringToObject(s, "label", d->label);
        if (d->help) {
            cJSON_AddStringToObject(s, "help", d->help);
        }
        cJSON_AddStringToObject(s, "type", type_name(d->type));
        const bool secret = (d->flags & ENG_SETTING_F_SECRET) != 0;
        if (secret) {
            cJSON_AddBoolToObject(s, "secret", true);
            eng_settings_get_str(ref.module, d->key, text, ENG_SETTING_STRING_LIMIT + 1);
            cJSON_AddBoolToObject(s, "isSet", text[0] != '\0');
            memset(text, 0, ENG_SETTING_STRING_LIMIT + 1);
        }
        if (d->flags & ENG_SETTING_F_REBOOT) cJSON_AddBoolToObject(s, "reboot", true);
        if (d->flags & ENG_SETTING_F_ADVANCED) cJSON_AddBoolToObject(s, "advanced", true);
        if (d->flags & ENG_SETTING_F_READ_ONLY) cJSON_AddBoolToObject(s, "readOnly", true);
        if ((d->flags & ENG_SETTING_F_GPIO) == ENG_SETTING_F_GPIO) cJSON_AddBoolToObject(s, "gpio", true);
        switch (d->type) {
        case ENG_SETTING_TYPE_BOOL:
            cJSON_AddBoolToObject(s, "value", eng_settings_get_bool(ref.module, d->key));
            break;
        case ENG_SETTING_TYPE_INT:
            cJSON_AddNumberToObject(s, "value", eng_settings_get_int(ref.module, d->key));
            cJSON_AddNumberToObject(s, "min", d->min);
            cJSON_AddNumberToObject(s, "max", d->max);
            break;
        case ENG_SETTING_TYPE_STRING:
            if (!secret) {
                eng_settings_get_str(ref.module, d->key, text, ENG_SETTING_STRING_LIMIT + 1);
                cJSON_AddStringToObject(s, "value", text);
            }
            cJSON_AddNumberToObject(s, "minLength", d->min);
            cJSON_AddNumberToObject(s, "maxLength", d->max);
            break;
        case ENG_SETTING_TYPE_ENUM: {
            eng_settings_get_str(ref.module, d->key, text, ENG_SETTING_STRING_LIMIT + 1);
            cJSON_AddStringToObject(s, "value", text);
            cJSON *opts = cJSON_AddArrayToObject(s, "options");
            for (const char *const *o = d->options; o && *o; ++o) {
                cJSON_AddItemToArray(opts, cJSON_CreateString(*o));
            }
            break;
        }
        }
        cJSON_AddItemToArray(cJSON_GetObjectItemCaseSensitive(group, "settings"), s);
    }
    free(text);
    return true;
}

/* GET /api/settings */
static esp_err_t settings_get(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    if (!add_settings(cJSON_AddArrayToObject(root, "groups"), false)) {
        cJSON_Delete(root);
        return eng_web_send_error(req, "500 Internal Server Error", "Out of memory.");
    }
    return send_cjson(req, root);
}

/* Converts a JSON value to the text form eng_settings understands. */
static bool value_text(const cJSON *value, char *out, size_t len)
{
    if (cJSON_IsBool(value)) {
        strlcpy(out, cJSON_IsTrue(value) ? "1" : "0", len);
        return true;
    }
    if (cJSON_IsNumber(value)) {
        const double v = value->valuedouble;
        if (v != floor(v) || v < -2147483648.0 || v > 2147483647.0) {
            return false;
        }
        snprintf(out, len, "%ld", (long)v);
        return true;
    }
    if (cJSON_IsString(value) && value->valuestring) {
        return strlcpy(out, value->valuestring, len) < len;
    }
    return false;
}

/* True when storing `text` (already validated) would change the value. */
static bool setting_differs(const char *module, const eng_setting_def_t *def, const char *text)
{
    if (def->type == ENG_SETTING_TYPE_STRING || def->type == ENG_SETTING_TYPE_ENUM) {
        char *current = malloc(ENG_SETTING_STRING_LIMIT + 1);
        if (current == NULL) {
            return true;
        }
        eng_settings_get_str(module, def->key, current, ENG_SETTING_STRING_LIMIT + 1);
        const bool differs = strcmp(current, text) != 0;
        memset(current, 0, ENG_SETTING_STRING_LIMIT + 1);
        free(current);
        return differs;
    }
    int32_t next;
    return !eng_setting_parse_int(def, text, &next) || next != eng_settings_get_int(module, def->key);
}

static void add_error(cJSON *errors, const char *module, const char *key, const char *message)
{
    cJSON *e = cJSON_CreateObject();
    cJSON_AddStringToObject(e, "module", module ? module : "");
    cJSON_AddStringToObject(e, "key", key ? key : "");
    cJSON_AddStringToObject(e, "message", message);
    cJSON_AddItemToArray(errors, e);
}

/* Validates all changes, then stores them; nothing is stored when one is
 * invalid. Returns false when out of memory. */
static bool apply_changes(const cJSON *changes, bool hardware, cJSON *errors, bool *reboot_out)
{
    char *text = malloc(ENG_SETTING_STRING_LIMIT + 2);
    if (text == NULL) {
        return false;
    }
    bool reboot = false;
    for (int pass = 0; pass < 2; ++pass) {
        const cJSON *c;
        cJSON_ArrayForEach(c, changes) {
            const cJSON *m = cJSON_GetObjectItemCaseSensitive(c, "module");
            const cJSON *k = cJSON_GetObjectItemCaseSensitive(c, "key");
            const cJSON *v = cJSON_GetObjectItemCaseSensitive(c, "value");
            const char *module = cJSON_IsString(m) ? m->valuestring : NULL;
            const char *key = cJSON_IsString(k) ? k->valuestring : NULL;
            const eng_setting_def_t *def = eng_settings_find(module, key);
            if (pass == 0) {
                if (def == NULL || !listed(def, hardware) || (def->flags & ENG_SETTING_F_READ_ONLY)) {
                    add_error(errors, module, key, "Unknown or read-only setting.");
                } else if (!value_text(v, text, ENG_SETTING_STRING_LIMIT + 2) ||
                           eng_settings_check_string(module, key, text) != ESP_OK) {
                    add_error(errors, module, key, "Invalid value.");
                }
                continue;
            }
            value_text(v, text, ENG_SETTING_STRING_LIMIT + 2);
            const bool differs = setting_differs(module, def, text);
            if (eng_settings_set_from_string(module, key, text) != ESP_OK) {
                add_error(errors, module, key, "Could not be stored.");
            } else if (differs && (def->flags & ENG_SETTING_F_REBOOT)) {
                reboot = true;
            }
        }
        if (pass == 0 && cJSON_GetArraySize(errors) > 0) {
            break;
        }
    }
    free(text);
    *reboot_out = reboot;
    return true;
}

/* POST /api/settings {"changes":[{"module":"network","key":"ssid","value":"x"}]}
 * All changes are validated first; nothing is stored when one is invalid. */
static esp_err_t settings_post(httpd_req_t *req)
{
    char *body = NULL;
    if (eng_web_read_body(req, SETTINGS_BODY_MAX, &body) != ESP_OK) {
        return eng_web_send_error(req, "400 Bad Request", "Invalid or too large request.");
    }
    cJSON *root = cJSON_Parse(body);
    free(body);
    const cJSON *changes = cJSON_GetObjectItemCaseSensitive(root, "changes");
    if (!cJSON_IsArray(changes)) {
        cJSON_Delete(root);
        return eng_web_send_error(req, "400 Bad Request", "Expected a list of changes.");
    }
    cJSON *result = cJSON_CreateObject();
    cJSON *errors = cJSON_CreateArray();
    bool reboot = false;
    if (result == NULL || errors == NULL || !apply_changes(changes, false, errors, &reboot)) {
        cJSON_Delete(root);
        cJSON_Delete(result);
        cJSON_Delete(errors);
        return eng_web_send_error(req, "500 Internal Server Error", "Out of memory.");
    }
    cJSON_Delete(root);

    const bool ok = cJSON_GetArraySize(errors) == 0;
    cJSON_AddBoolToObject(result, "ok", ok);
    cJSON_AddBoolToObject(result, "reboot", reboot);
    cJSON_AddItemToObject(result, "errors", errors);
    char *out = cJSON_PrintUnformatted(result);
    cJSON_Delete(result);
    if (out == NULL) {
        return eng_web_send_error(req, "500 Internal Server Error", "Out of memory.");
    }
    const esp_err_t err = eng_web_send_json(req, ok ? "200 OK" : "400 Bad Request", out);
    cJSON_free(out);
    return err;
}

/* ---- Hardware page (maker mode) ------------------------------------------- */

static const char *hw_mode_name(void)
{
    switch (eng_hw_mode()) {
    case ENG_HW_FACTORY: return "factory";
    case ENG_HW_MAKER: return "maker";
    default: return "fixed";
    }
}

static void add_pin(cJSON *item, const char *prefix, const eng_pin_t *pin)
{
    char key[16];
    snprintf(key, sizeof(key), "%sModule", prefix);
    cJSON_AddStringToObject(item, key, pin->module);
    snprintf(key, sizeof(key), "%sLabel", prefix);
    cJSON_AddStringToObject(item, key, pin->label);
}

/* GPIO problems as [{"kind":"conflict","gpio":6,"module":..,"label":..,"otherModule":..,"otherLabel":..}] */
static cJSON *hw_problems(void)
{
    enum { MAX_PROBLEMS = 16 };
    eng_pin_problem_t *problems = calloc(MAX_PROBLEMS, sizeof(*problems));
    cJSON *list = cJSON_CreateArray();
    if (problems == NULL || list == NULL) {
        free(problems);
        return list;
    }
    static const char *const kinds[] = {"missing", "invalid", "reserved", "conflict"};
    size_t n = eng_hw_check(problems, MAX_PROBLEMS);
    if (n > MAX_PROBLEMS) {
        n = MAX_PROBLEMS;
    }
    for (size_t i = 0; i < n; ++i) {
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "kind", kinds[problems[i].kind]);
        cJSON_AddNumberToObject(item, "gpio", problems[i].pin.gpio);
        cJSON_AddStringToObject(item, "module", problems[i].pin.module);
        cJSON_AddStringToObject(item, "label", problems[i].pin.label);
        if (problems[i].kind == ENG_PIN_CONFLICT) {
            add_pin(item, "other", &problems[i].other);
        }
        cJSON_AddItemToArray(list, item);
    }
    free(problems);
    return list;
}

/* GET /api/hardware */
static esp_err_t hardware_get(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "mode", hw_mode_name());
    cJSON_AddBoolToObject(root, "active", eng_hw_active_saved());
    cJSON_AddBoolToObject(root, "running", eng_hw_active());
    if (!add_settings(cJSON_AddArrayToObject(root, "groups"), true)) {
        cJSON_Delete(root);
        return eng_web_send_error(req, "500 Internal Server Error", "Out of memory.");
    }
    cJSON_AddItemToObject(root, "problems", hw_problems());
    return send_cjson(req, root);
}

/* POST /api/hardware {"changes":[...], "active":true}: stores the hardware
 * settings and "Configuration active", then restarts. Activating needs a
 * GPIO list without problems. */
static esp_err_t hardware_post(httpd_req_t *req)
{
    if (eng_hw_mode() != ENG_HW_MAKER) {
        return eng_web_send_error(req, "409 Conflict", "The hardware can only be changed in the maker mode.");
    }
    char *body = NULL;
    if (eng_web_read_body(req, SETTINGS_BODY_MAX, &body) != ESP_OK) {
        return eng_web_send_error(req, "400 Bad Request", "Invalid or too large request.");
    }
    cJSON *root = cJSON_Parse(body);
    free(body);
    const cJSON *changes = cJSON_GetObjectItemCaseSensitive(root, "changes");
    const cJSON *active = cJSON_GetObjectItemCaseSensitive(root, "active");
    if (!cJSON_IsArray(changes) || !cJSON_IsBool(active)) {
        cJSON_Delete(root);
        return eng_web_send_error(req, "400 Bad Request", "Expected changes and active.");
    }
    const bool activate = cJSON_IsTrue(active);
    cJSON *result = cJSON_CreateObject();
    cJSON *errors = cJSON_CreateArray();
    bool reboot = false;
    if (result == NULL || errors == NULL || !apply_changes(changes, true, errors, &reboot)) {
        cJSON_Delete(root);
        cJSON_Delete(result);
        cJSON_Delete(errors);
        return eng_web_send_error(req, "500 Internal Server Error", "Out of memory.");
    }
    cJSON_Delete(root);
    bool ok = cJSON_GetArraySize(errors) == 0;
    cJSON_AddItemToObject(result, "errors", errors);
    if (ok) {
        const esp_err_t err = eng_hw_set_active(activate);
        if (err == ESP_ERR_INVALID_STATE) {
            /* The settings are saved; the configuration stays inactive. */
            eng_hw_set_active(false);
            cJSON_AddItemToObject(result, "problems", hw_problems());
            ok = false;
        } else if (err != ESP_OK) {
            cJSON_Delete(result);
            return eng_web_send_error(req, "500 Internal Server Error", "Cannot save the settings.");
        }
    }
    cJSON_AddBoolToObject(result, "ok", ok);
    cJSON_AddBoolToObject(result, "restart", ok);
    if (ok) {
        eng_system_restart(1500);
    }
    return send_cjson_status(req, ok ? "200 OK" : "400 Bad Request", result);
}

/* GET /api/ui */
static esp_err_t ui_get(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
#if CONFIG_ENG_WEB_NAV_MENUS
    cJSON_AddStringToObject(root, "navStyle", "menus");
#else
    cJSON_AddStringToObject(root, "navStyle", "tabs");
#endif
    cJSON_AddStringToObject(root, "startPage", CONFIG_ENG_WEB_START_PAGE);
    cJSON_AddBoolToObject(root, "identify", eng_identify_available());
    cJSON *hw = cJSON_AddObjectToObject(root, "hardware");
    cJSON_AddStringToObject(hw, "mode", hw_mode_name());
    cJSON_AddBoolToObject(hw, "active", eng_hw_active());
    cJSON *secs = cJSON_AddArrayToObject(root, "sections");
    for (size_t i = 0; i < eng_web_section_count(); ++i) {
        const eng_web_section_t *sec = eng_web_section_at(i);
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "id", sec->id);
        cJSON_AddStringToObject(item, "title", sec->title);
        cJSON_AddNumberToObject(item, "order", sec->order);
        cJSON_AddItemToArray(secs, item);
    }
    cJSON *list = cJSON_AddArrayToObject(root, "pages");
    for (size_t i = 0; i < eng_web_page_count(); ++i) {
        const eng_web_page_t *p = eng_web_page_at(i);
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "id", p->id);
        cJSON_AddStringToObject(item, "title", p->title);
        cJSON_AddStringToObject(item, "placement",
                                p->placement == ENG_WEB_PLACEMENT_SETTINGS ? "settings"
                                : p->placement == ENG_WEB_PLACEMENT_HEADER ? "header"
                                                                            : "tab");
        cJSON_AddNumberToObject(item, "order", p->order);
        cJSON_AddStringToObject(item, "section", p->section ? p->section : ENG_WEB_SECTION_ADMIN);
        if (p->settings_group) {
            cJSON_AddStringToObject(item, "group", p->settings_group);
        }
        if (p->advanced) {
            cJSON_AddBoolToObject(item, "advanced", true);
        }
        cJSON_AddBoolToObject(item, "html", p->html != NULL);
        cJSON_AddBoolToObject(item, "js", p->js != NULL);
        cJSON_AddItemToArray(list, item);
    }
    return send_cjson(req, root);
}

/* POST /api/system/restart */
static esp_err_t restart_post(httpd_req_t *req)
{
    const esp_err_t err = eng_system_restart(1000);
    if (err != ESP_OK) {
        return eng_web_send_error(req, "409 Conflict", "A restart is already pending.");
    }
    return eng_web_send_json(req, "200 OK", "{\"ok\":true}");
}

/* GET /api/time */
static esp_err_t time_get(httpd_req_t *req)
{
    char source[ENG_NAME_MAX + 1];
    eng_time_source(source, sizeof(source));
    char body[96];
    snprintf(body, sizeof(body), "{\"utc\":%lld,\"valid\":%s,\"source\":\"%s\"}",
             eng_time_valid() ? (long long)time(NULL) : 0LL, eng_time_valid() ? "true" : "false", source);
    return eng_web_send_json(req, "200 OK", body);
}

/* POST /api/time {"utc": seconds} - set from the browser's clock */
static esp_err_t time_post(httpd_req_t *req)
{
    char *body = NULL;
    if (eng_web_read_body(req, 128, &body) != ESP_OK) {
        return eng_web_send_error(req, "400 Bad Request", "Invalid request.");
    }
    cJSON *root = cJSON_Parse(body);
    free(body);
    const cJSON *utc = cJSON_GetObjectItemCaseSensitive(root, "utc");
    const esp_err_t err = cJSON_IsNumber(utc) ? eng_time_set((int64_t)utc->valuedouble, "browser") : ESP_ERR_INVALID_ARG;
    cJSON_Delete(root);
    if (err != ESP_OK) {
        return eng_web_send_error(req, "400 Bad Request", "Invalid time.");
    }
    return eng_web_send_json(req, "200 OK", "{\"ok\":true}");
}

/* POST /api/system/identify */
static esp_err_t identify_post(httpd_req_t *req)
{
    if (eng_identify(10000) != ESP_OK) {
        return eng_web_send_error(req, "409 Conflict", "This device cannot identify itself.");
    }
    return eng_web_send_json(req, "200 OK", "{\"ok\":true}");
}

/* POST /api/system/factory-reset {"confirm": true} */
static esp_err_t factory_reset_post(httpd_req_t *req)
{
    char *body = NULL;
    if (eng_web_read_body(req, 64, &body) != ESP_OK) {
        return eng_web_send_error(req, "400 Bad Request", "Invalid request.");
    }
    cJSON *root = cJSON_Parse(body);
    free(body);
    const bool confirmed = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "confirm"));
    cJSON_Delete(root);
    if (!confirmed) {
        return eng_web_send_error(req, "400 Bad Request", "Confirmation missing.");
    }
    const esp_err_t err = eng_system_factory_reset(1000);
    if (err != ESP_OK) {
        return eng_web_send_error(req, "409 Conflict", "A restart is already pending.");
    }
    return eng_web_send_json(req, "200 OK", "{\"ok\":true}");
}

static const eng_web_route_t api_routes[] = {
    {.uri = "/api/status", .method = HTTP_GET, .handler = status_get, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/settings", .method = HTTP_GET, .handler = settings_get, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/settings", .method = HTTP_POST, .handler = settings_post, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/ui", .method = HTTP_GET, .handler = ui_get, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/hardware", .method = HTTP_GET, .handler = hardware_get, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/hardware", .method = HTTP_POST, .handler = hardware_post, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/system/restart", .method = HTTP_POST, .handler = restart_post, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/system/factory-reset", .method = HTTP_POST, .handler = factory_reset_post, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/system/identify", .method = HTTP_POST, .handler = identify_post, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/time", .method = HTTP_GET, .handler = time_get, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/time", .method = HTTP_POST, .handler = time_post, .access = ENG_WEB_ACCESS_PROTECTED},
};

esp_err_t eng_web_api_register_routes(void)
{
    for (size_t i = 0; i < ENG_ARRAY_SIZE(api_routes); ++i) {
        const esp_err_t err = eng_web_register_route(&api_routes[i]);
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}
