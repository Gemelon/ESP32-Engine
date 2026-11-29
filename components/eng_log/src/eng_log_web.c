/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Module "log": the Debug page and its API.
 */

#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "eng_core.h"
#include "eng_log.h"
#include "eng_web.h"
#include "sdkconfig.h"

void eng_log_stop(void);

extern const uint8_t debug_html_start[] asm("_binary_debug_html_start");
extern const uint8_t debug_html_end[] asm("_binary_debug_html_end");
extern const uint8_t debug_js_start[] asm("_binary_debug_js_start");
extern const uint8_t debug_js_end[] asm("_binary_debug_js_end");

#define MAX_LINES_PER_RESPONSE 100

/* GET /api/log?after=<seq> */
static esp_err_t log_get(httpd_req_t *req)
{
    uint32_t after = 0;
    char query[32], value[12];
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
        httpd_query_key_value(query, "after", value, sizeof(value)) == ESP_OK) {
        after = (uint32_t)strtoul(value, NULL, 10);
    }
    uint32_t first, next;
    eng_log_cursor(&first, &next);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "first", first);
    cJSON_AddNumberToObject(root, "dropped", eng_log_dropped());
    cJSON_AddNumberToObject(root, "capacity", CONFIG_ENG_LOG_LINES);
    cJSON *lines = cJSON_AddArrayToObject(root, "lines");
    char text[ENG_LOG_LINE_MAX + 1];
    uint32_t seq = 0, wanted = after + 1;
    for (int n = 0; n < MAX_LINES_PER_RESPONSE && eng_log_read(wanted, &seq, text, sizeof(text)); ++n) {
        cJSON *line = cJSON_CreateObject();
        cJSON_AddNumberToObject(line, "s", seq);
        cJSON_AddStringToObject(line, "t", text);
        cJSON_AddItemToArray(lines, line);
        wanted = seq + 1;
    }
    /* "next": where the browser continues; more lines may be waiting. */
    cJSON_AddNumberToObject(root, "next", wanted - 1);
    cJSON_AddBoolToObject(root, "more", wanted < next);
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (body == NULL) {
        return eng_web_send_error(req, "500 Internal Server Error", "Out of memory.");
    }
    const esp_err_t err = eng_web_send_json(req, "200 OK", body);
    cJSON_free(body);
    return err;
}

/* POST /api/log/clear */
static esp_err_t clear_post(httpd_req_t *req)
{
    eng_log_clear();
    return eng_web_send_json(req, "200 OK", "{\"ok\":true}");
}

static const eng_web_route_t routes[] = {
    {.uri = "/api/log", .method = HTTP_GET, .handler = log_get, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/log/clear", .method = HTTP_POST, .handler = clear_post, .access = ENG_WEB_ACCESS_PROTECTED},
};

static eng_web_page_t page = {
    .id = "debug",
    .title = "Debug",
    .placement = ENG_WEB_PLACEMENT_TAB,
    .section = ENG_WEB_SECTION_ADMIN,
    .order = 190,
};

static esp_err_t log_init(void)
{
    /* The page only exists while the module is switched on. */
    if (!eng_settings_get_bool("log", "enabled") || !eng_log_capturing()) {
        eng_log_stop();
        return ESP_OK;
    }
    page.html = debug_html_start;
    page.html_len = (size_t)(debug_html_end - debug_html_start);
    page.js = debug_js_start;
    page.js_len = (size_t)(debug_js_end - debug_js_start);
    esp_err_t err = eng_web_register_page(&page);
    for (size_t i = 0; err == ESP_OK && i < ENG_ARRAY_SIZE(routes); ++i) {
        err = eng_web_register_route(&routes[i]);
    }
    return err;
}

static void log_describe(eng_status_t *st)
{
    uint32_t first, next;
    eng_log_cursor(&first, &next);
    eng_status_add(st, "Buffered lines", "%u / %d", (unsigned)(next - first), CONFIG_ENG_LOG_LINES);
}

static const char *const deps[] = {"web", NULL};

static eng_module_t log_module = {
    .name = "log",
    .title = "Debug log",
    .depends = deps,
    .init = log_init,
    .describe = log_describe,
    .can_disable = true,
    .off_by_default = true,
};
ENG_MODULE_REGISTER(log_module);
