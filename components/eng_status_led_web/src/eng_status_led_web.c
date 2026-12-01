/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Glue component between eng_status_led and eng_web: the LED list in the
 * Status LED card of the settings page and its API.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "eng_core.h"
#include "eng_status_led.h"
#include "eng_web.h"

extern const uint8_t roles_html_start[] asm("_binary_led_roles_html_start");
extern const uint8_t roles_html_end[] asm("_binary_led_roles_html_end");
extern const uint8_t roles_js_start[] asm("_binary_led_roles_js_start");
extern const uint8_t roles_js_end[] asm("_binary_led_roles_js_end");

static const char *LED = "led";

/* Role words: "off", "system" or an added function id. */
static bool role_known(const char *word)
{
    if (strcmp(word, "off") == 0 || strcmp(word, "system") == 0) {
        return true;
    }
    for (size_t i = 0; eng_status_led_function_id(i) != NULL; ++i) {
        if (strcmp(word, eng_status_led_function_id(i)) == 0) {
            return true;
        }
    }
    return false;
}

/* Role of every LED as a word, from the pixel masks the LED module uses. */
static const char *role_word(unsigned pixel)
{
    const uint32_t bit = 1u << pixel;
    if (eng_status_led_pixels("system") & bit) {
        return "system";
    }
    for (size_t i = 0; eng_status_led_function_id(i) != NULL; ++i) {
        if (eng_status_led_pixels(eng_status_led_function_id(i)) & bit) {
            return eng_status_led_function_id(i);
        }
    }
    return "off";
}

static esp_err_t send_state(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    const size_t count = eng_status_led_count();
    cJSON_AddNumberToObject(root, "count", (double)count);
    cJSON_AddNumberToObject(root, "max", (double)eng_status_led_max_count());
    cJSON *roles = cJSON_AddArrayToObject(root, "roles");
    for (unsigned i = 0; i < count; ++i) {
        cJSON_AddItemToArray(roles, cJSON_CreateString(role_word(i)));
    }
    cJSON *functions = cJSON_AddArrayToObject(root, "functions");
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "id", "system");
    cJSON_AddStringToObject(item, "title", "System");
    cJSON_AddItemToArray(functions, item);
    for (size_t i = 0; eng_status_led_function_id(i) != NULL; ++i) {
        item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "id", eng_status_led_function_id(i));
        cJSON_AddStringToObject(item, "title", eng_status_led_function_title(i));
        cJSON_AddItemToArray(functions, item);
    }
    item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "id", "off");
    cJSON_AddStringToObject(item, "title", "Off");
    cJSON_AddItemToArray(functions, item);

    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (body == NULL) {
        return eng_web_send_error(req, "500 Internal Server Error", "Out of memory.");
    }
    const esp_err_t err = eng_web_send_json(req, "200 OK", body);
    cJSON_free(body);
    return err;
}

/* GET /api/led/roles */
static esp_err_t roles_get(httpd_req_t *req)
{
    return send_state(req);
}

/* POST /api/led/roles {"count":3,"roles":["system","tester","off"]} */
static esp_err_t roles_post(httpd_req_t *req)
{
    char *body = NULL;
    if (eng_web_read_body(req, 1024, &body) != ESP_OK) {
        return eng_web_send_error(req, "400 Bad Request", "Invalid request.");
    }
    cJSON *root = cJSON_Parse(body);
    free(body);
    const cJSON *count = cJSON_GetObjectItemCaseSensitive(root, "count");
    const cJSON *roles = cJSON_GetObjectItemCaseSensitive(root, "roles");
    const int n = cJSON_IsNumber(count) ? count->valueint : 0;
    bool ok = n >= 1 && n <= (int)eng_status_led_max_count() && cJSON_IsArray(roles) && cJSON_GetArraySize(roles) == n;
    char text[ENG_SETTING_STRING_LIMIT + 1] = "";
    size_t used = 0;
    for (int i = 0; ok && i < n; ++i) {
        const cJSON *word = cJSON_GetArrayItem(roles, i);
        ok = cJSON_IsString(word) && role_known(word->valuestring);
        if (ok) {
            const int w = snprintf(text + used, sizeof(text) - used, "%s%s", i ? "," : "", word->valuestring);
            ok = w > 0 && (size_t)w < sizeof(text) - used;
            used += ok ? (size_t)w : 0;
        }
    }
    cJSON_Delete(root);
    if (!ok) {
        return eng_web_send_error(req, "400 Bad Request", "Invalid LED list.");
    }
    /* Roles first: a longer list then never shows unsaved defaults. */
    esp_err_t err = eng_settings_set_str(LED, "roles", text);
    if (err == ESP_OK) {
        err = eng_settings_set_int(LED, "count", n);
    }
    if (err != ESP_OK) {
        return eng_web_send_error(req, "500 Internal Server Error", "Cannot save the settings.");
    }
    return send_state(req);
}

static const eng_web_route_t routes[] = {
    {.uri = "/api/led/roles", .method = HTTP_GET, .handler = roles_get, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/led/roles", .method = HTTP_POST, .handler = roles_post, .access = ENG_WEB_ACCESS_PROTECTED},
};

static eng_web_page_t page = {
    .id = "led-roles",
    .title = "LEDs",
    .placement = ENG_WEB_PLACEMENT_SETTINGS,
    .settings_group = "led",
};

static esp_err_t led_web_init(void)
{
    page.html = roles_html_start;
    page.html_len = (size_t)(roles_html_end - roles_html_start);
    page.js = roles_js_start;
    page.js_len = (size_t)(roles_js_end - roles_js_start);
    esp_err_t err = eng_web_register_page(&page);
    for (size_t i = 0; err == ESP_OK && i < ENG_ARRAY_SIZE(routes); ++i) {
        err = eng_web_register_route(&routes[i]);
    }
    return err;
}

static const char *const deps[] = {"led", "web", NULL};

static eng_module_t led_web_module = {
    .name = "led_web",
    .title = "LED list",
    .depends = deps,
    .init = led_web_init,
};
ENG_MODULE_REGISTER(led_web_module);
