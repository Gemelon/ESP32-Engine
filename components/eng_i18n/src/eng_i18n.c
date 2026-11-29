/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_i18n.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "eng_core.h"
#include "eng_web.h"
#include "esp_log.h"
#include "sdkconfig.h"

static const char *TAG = "eng_i18n";
static const char *MODULE = "i18n";

extern const char de_json_start[] asm("_binary_engine_de_json_start");
extern const char de_json_end[] asm("_binary_engine_de_json_end");
extern const uint8_t lang_html_start[] asm("_binary_language_settings_html_start");
extern const uint8_t lang_html_end[] asm("_binary_language_settings_html_end");
extern const uint8_t lang_js_start[] asm("_binary_language_settings_js_start");
extern const uint8_t lang_js_end[] asm("_binary_language_settings_js_end");

#define MAX_FILE_BYTES (CONFIG_ENG_I18N_MAX_FILE_KB * 1024)

typedef struct {
    char lang[ENG_I18N_CODE_MAX + 1];
    char name[32];
    const char *json;
    size_t len;
} catalog_t;

static catalog_t catalogs[CONFIG_ENG_I18N_MAX_CATALOGS];
static size_t catalog_count;
static const eng_i18n_file_source_t *file_source;

/* ---- settings ------------------------------------------------------------ */

static bool code_or_empty(const char *v)
{
    return eng_i18n_code_valid(v);
}

static const eng_setting_def_t settings[] = {
    {
        /* Changed through the language card (not a plain text field). */
        .key = "language", .label = "Default language",
        .type = ENG_SETTING_TYPE_STRING, .flags = ENG_SETTING_F_HIDDEN,
        .def_str = CONFIG_ENG_I18N_DEFAULT_LANGUAGE, .min = 2, .max = ENG_I18N_CODE_MAX,
        .validate = code_or_empty,
    },
};

esp_err_t eng_i18n_default_language(char *buf, size_t len)
{
    return eng_settings_get_str(MODULE, "language", buf, len);
}

/* ---- catalogs -------------------------------------------------------------- */

esp_err_t eng_i18n_add_catalog(const char *lang, const char *json, size_t len)
{
    if (!eng_i18n_code_valid(lang) || json == NULL || len == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    /* EMBED_TXTFILES adds a terminating NUL that is not part of the JSON. */
    while (len > 0 && json[len - 1] == '\0') {
        --len;
    }
    if (catalog_count >= CONFIG_ENG_I18N_MAX_CATALOGS) {
        ESP_LOGE(TAG, "Too many catalogs; raise CONFIG_ENG_I18N_MAX_CATALOGS");
        return ESP_ERR_NO_MEM;
    }
    cJSON *root = cJSON_ParseWithLength(json, len);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        ESP_LOGE(TAG, "Catalog for '%s' is not a JSON object", lang);
        return ESP_ERR_INVALID_ARG;
    }
    catalog_t *c = &catalogs[catalog_count];
    strlcpy(c->lang, lang, sizeof(c->lang));
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(root, "_language");
    strlcpy(c->name, cJSON_IsString(name) ? name->valuestring : "", sizeof(c->name));
    cJSON_Delete(root);
    c->json = json;
    c->len = len;
    ++catalog_count;
    return ESP_OK;
}

void eng_i18n_set_file_source(const eng_i18n_file_source_t *source)
{
    file_source = source;
}

static const char *builtin_name(const char *code)
{
    for (size_t i = 0; i < catalog_count; ++i) {
        if (strcmp(catalogs[i].lang, code) == 0 && catalogs[i].name[0]) {
            return catalogs[i].name;
        }
    }
    return strcmp(code, "en") == 0 ? "English" : NULL;
}

/* ---- API --------------------------------------------------------------------- */

typedef struct {
    cJSON *list;
} list_ctx_t;

static bool list_has(cJSON *list, const char *code)
{
    cJSON *item;
    cJSON_ArrayForEach(item, list) {
        if (strcmp(cJSON_GetObjectItemCaseSensitive(item, "code")->valuestring, code) == 0) {
            return true;
        }
    }
    return false;
}

/* "_language" of a language file, for files that add a new language. */
static void file_language_name(const char *code, char *out, size_t len)
{
    char *data = NULL;
    size_t data_len = 0;
    if (file_source == NULL || file_source->read == NULL ||
        file_source->read(code, MAX_FILE_BYTES, &data, &data_len) != ESP_OK) {
        return;
    }
    cJSON *root = cJSON_ParseWithLength(data, data_len);
    free(data);
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(root, "_language");
    if (cJSON_IsString(name)) {
        strlcpy(out, name->valuestring, len);
    }
    cJSON_Delete(root);
}

static void add_language(cJSON *list, const char *code, bool builtin, bool file)
{
    cJSON *item;
    cJSON_ArrayForEach(item, list) {
        if (strcmp(cJSON_GetObjectItemCaseSensitive(item, "code")->valuestring, code) == 0) {
            if (file) {
                cJSON_ReplaceItemInObject(item, "file", cJSON_CreateTrue());
            }
            return;
        }
    }
    item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "code", code);
    const char *name = builtin_name(code);
    char file_name[32] = "";
    if (name == NULL && file) {
        file_language_name(code, file_name, sizeof(file_name));
        name = file_name[0] ? file_name : NULL;
    }
    cJSON_AddStringToObject(item, "name", name ? name : code);
    cJSON_AddBoolToObject(item, "builtin", builtin);
    cJSON_AddBoolToObject(item, "file", file);
    cJSON_AddItemToArray(list, item);
}

static void on_file_language(const char *code, void *ctx)
{
    if (eng_i18n_code_valid(code)) {
        add_language(((list_ctx_t *)ctx)->list, code, false, true);
    }
}

/* GET /api/i18n/languages (public: the login page is translated too) */
static esp_err_t languages_get(httpd_req_t *req)
{
    char def[ENG_I18N_CODE_MAX + 1];
    eng_i18n_default_language(def, sizeof(def));
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "default", def);
    cJSON *list = cJSON_AddArrayToObject(root, "languages");
    add_language(list, "en", true, false);
    for (size_t i = 0; i < catalog_count; ++i) {
        add_language(list, catalogs[i].lang, true, false);
    }
    if (file_source && file_source->list) {
        list_ctx_t ctx = {.list = list};
        file_source->list(on_file_language, &ctx);
    }
    if (!list_has(list, def)) {
        add_language(list, def, false, false); /* configured but missing: falls back to English */
    }
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (body == NULL) {
        return eng_web_send_error(req, "500 Internal Server Error", "Out of memory.");
    }
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    const esp_err_t err = eng_web_send_json(req, "200 OK", body);
    cJSON_free(body);
    return err;
}

/* GET /api/i18n/catalog?lang=de -> {"lang":"de","parts":[{...},{...}]}
 * Built-in catalogs and the language file are streamed as they are; the
 * browser merges them in order. */
static esp_err_t catalog_get(httpd_req_t *req)
{
    char query[64], lang[ENG_I18N_CODE_MAX + 1];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "lang", lang, sizeof(lang)) != ESP_OK || !eng_i18n_code_valid(lang)) {
        return eng_web_send_error(req, "400 Bad Request", "Unknown language.");
    }
    char *file = NULL;
    size_t file_len = 0;
    if (file_source && file_source->read) {
        const esp_err_t err = file_source->read(lang, MAX_FILE_BYTES, &file, &file_len);
        if (err == ESP_ERR_INVALID_SIZE) {
            ESP_LOGW(TAG, "Language file '%s' exceeds %d KiB; ignored", lang, CONFIG_ENG_I18N_MAX_FILE_KB);
        }
        if (err != ESP_OK) {
            file = NULL;
        }
    }
    if (file != NULL) {
        /* Files come from users: only valid JSON objects are passed on. */
        cJSON *parsed = cJSON_ParseWithLength(file, file_len);
        const bool ok = cJSON_IsObject(parsed);
        cJSON_Delete(parsed);
        if (!ok) {
            ESP_LOGW(TAG, "Language file '%s' is not a valid JSON object; ignored", lang);
            free(file);
            file = NULL;
        }
    }
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    char head[48];
    snprintf(head, sizeof(head), "{\"lang\":\"%s\",\"parts\":[", lang);
    esp_err_t err = httpd_resp_send_chunk(req, head, HTTPD_RESP_USE_STRLEN);
    bool first = true;
    for (size_t i = 0; err == ESP_OK && i < catalog_count; ++i) {
        if (strcmp(catalogs[i].lang, lang) != 0) {
            continue;
        }
        if (!first) {
            err = httpd_resp_send_chunk(req, ",", 1);
        }
        if (err == ESP_OK) {
            err = httpd_resp_send_chunk(req, catalogs[i].json, (ssize_t)catalogs[i].len);
        }
        first = false;
    }
    if (err == ESP_OK && file != NULL) {
        if (!first) {
            err = httpd_resp_send_chunk(req, ",", 1);
        }
        if (err == ESP_OK) {
            err = httpd_resp_send_chunk(req, file, (ssize_t)file_len);
        }
    }
    free(file);
    if (err == ESP_OK) {
        err = httpd_resp_send_chunk(req, "]}", 2);
    }
    if (err == ESP_OK) {
        err = httpd_resp_send_chunk(req, NULL, 0);
    }
    return err;
}

/* POST /api/i18n/default {"lang":"de"} */
static esp_err_t default_post(httpd_req_t *req)
{
    char *body = NULL;
    if (eng_web_read_body(req, 128, &body) != ESP_OK) {
        return eng_web_send_error(req, "400 Bad Request", "Invalid request.");
    }
    cJSON *root = cJSON_Parse(body);
    free(body);
    const cJSON *lang = cJSON_GetObjectItemCaseSensitive(root, "lang");
    esp_err_t err = ESP_ERR_INVALID_ARG;
    if (cJSON_IsString(lang) && eng_i18n_code_valid(lang->valuestring)) {
        err = eng_settings_set_str(MODULE, "language", lang->valuestring);
    }
    cJSON_Delete(root);
    if (err != ESP_OK) {
        return eng_web_send_error(req, "400 Bad Request", "Unknown language.");
    }
    return eng_web_send_json(req, "200 OK", "{\"ok\":true}");
}

static const eng_web_route_t routes[] = {
    {.uri = "/api/i18n/languages", .method = HTTP_GET, .handler = languages_get, .access = ENG_WEB_ACCESS_PUBLIC},
    {.uri = "/api/i18n/catalog", .method = HTTP_GET, .handler = catalog_get, .access = ENG_WEB_ACCESS_PUBLIC},
    {.uri = "/api/i18n/default", .method = HTTP_POST, .handler = default_post, .access = ENG_WEB_ACCESS_PROTECTED},
};

static eng_web_page_t settings_page = {
    .id = "language-settings",
    .title = "Language",
    .placement = ENG_WEB_PLACEMENT_SETTINGS,
    .settings_group = "i18n",
};

/* ---- module -------------------------------------------------------------- */

static esp_err_t i18n_init(void)
{
    esp_err_t err = eng_settings_register(MODULE, settings, ENG_ARRAY_SIZE(settings));
#if CONFIG_ENG_I18N_GERMAN
    if (err == ESP_OK) {
        err = eng_i18n_add_catalog("de", de_json_start, (size_t)(de_json_end - de_json_start));
    }
#endif
    settings_page.html = lang_html_start;
    settings_page.html_len = (size_t)(lang_html_end - lang_html_start);
    settings_page.js = lang_js_start;
    settings_page.js_len = (size_t)(lang_js_end - lang_js_start);
    if (err == ESP_OK) {
        err = eng_web_register_page(&settings_page);
    }
    for (size_t i = 0; err == ESP_OK && i < ENG_ARRAY_SIZE(routes); ++i) {
        err = eng_web_register_route(&routes[i]);
    }
    return err;
}

static void i18n_describe(eng_status_t *st)
{
    char def[ENG_I18N_CODE_MAX + 1];
    eng_i18n_default_language(def, sizeof(def));
    const char *name = builtin_name(def);
    eng_status_add(st, "Default language", "%s", name ? name : def);
    eng_status_add(st, "Built-in catalogs", "%u", (unsigned)catalog_count);
    eng_status_add(st, "Language files", "%s", file_source ? "supported" : "not available");
}

static const char *const deps[] = {"web", NULL};

static eng_module_t i18n_module = {
    .name = "i18n",
    .title = "Language",
    .depends = deps,
    .init = i18n_init,
    .describe = i18n_describe,
};
ENG_MODULE_REGISTER(i18n_module);
