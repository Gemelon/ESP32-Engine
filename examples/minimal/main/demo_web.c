/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Example of a project's own web section ("menu") with two pages and an API
 * route. Kept in a separate module so that demo_module.c works without the
 * web interface.
 */

#include <stdio.h>

#include "demo.h"
#include "eng_core.h"
#include "eng_i18n.h"
#include "eng_web.h"

extern const uint8_t live_html_start[] asm("_binary_demo_live_html_start");
extern const uint8_t live_html_end[] asm("_binary_demo_live_html_end");
extern const uint8_t live_js_start[] asm("_binary_demo_live_js_start");
extern const uint8_t live_js_end[] asm("_binary_demo_live_js_end");
extern const uint8_t about_html_start[] asm("_binary_demo_about_html_start");
extern const uint8_t about_html_end[] asm("_binary_demo_about_html_end");
/* German texts of this project; the engine's own texts come with eng_i18n. */
extern const char demo_de_start[] asm("_binary_demo_de_json_start");
extern const char demo_de_end[] asm("_binary_demo_de_json_end");

static const eng_web_section_t section = {
    .id = "demo", .title = "Demo", .order = 10, /* before Administration (1000) */
};

static eng_web_page_t live_page = {
    .id = "demo-live", .title = "Live", .section = "demo", .order = 0,
    .placement = ENG_WEB_PLACEMENT_TAB,
};

static eng_web_page_t about_page = {
    .id = "demo-about", .title = "About", .section = "demo", .order = 10,
    .placement = ENG_WEB_PLACEMENT_TAB,
};

/* GET /api/demo */
static esp_err_t demo_get(httpd_req_t *req)
{
    char greeting[41];
    char body[96];
    eng_settings_get_str("demo", "greeting", greeting, sizeof(greeting));
    /* The greeting is validated printable text; quotes and backslashes are rare
     * here, so the example keeps it simple and replaces them. */
    for (char *c = greeting; *c; ++c) {
        if (*c == '"' || *c == '\\') {
            *c = '\'';
        }
    }
    snprintf(body, sizeof(body), "{\"greeting\":\"%s\",\"ticks\":%lu}", greeting,
             (unsigned long)demo_ticks());
    return eng_web_send_json(req, "200 OK", body);
}

static const eng_web_route_t route = {
    .uri = "/api/demo", .method = HTTP_GET, .handler = demo_get,
    .access = ENG_WEB_ACCESS_PROTECTED,
};

static esp_err_t demo_web_init(void)
{
    live_page.html = live_html_start;
    live_page.html_len = (size_t)(live_html_end - live_html_start);
    live_page.js = live_js_start;
    live_page.js_len = (size_t)(live_js_end - live_js_start);
    about_page.html = about_html_start;
    about_page.html_len = (size_t)(about_html_end - about_html_start);

    esp_err_t err = eng_i18n_add_catalog("de", demo_de_start, (size_t)(demo_de_end - demo_de_start));
    if (err == ESP_OK) err = eng_web_register_section(&section);
    if (err == ESP_OK) err = eng_web_register_page(&live_page);
    if (err == ESP_OK) err = eng_web_register_page(&about_page);
    if (err == ESP_OK) err = eng_web_register_route(&route);
    return err;
}

static const char *const deps[] = {"web", "i18n", "demo", NULL};

static eng_module_t demo_web_module = {
    .name = "demo_web",
    .title = "Demo web pages",
    .depends = deps,
    .init = demo_web_init,
};
ENG_MODULE_REGISTER(demo_web_module);
