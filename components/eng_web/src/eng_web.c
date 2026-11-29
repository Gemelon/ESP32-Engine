/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_web_internal.h"

#include <stdlib.h>
#include <string.h>

#include "eng_core.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "sdkconfig.h"

static const char *TAG = "eng_web";

extern const uint8_t index_html_start[] asm("_binary_index_html_start");
extern const uint8_t index_html_end[] asm("_binary_index_html_end");
extern const uint8_t app_js_start[] asm("_binary_app_js_start");
extern const uint8_t app_js_end[] asm("_binary_app_js_end");
extern const uint8_t app_css_start[] asm("_binary_app_css_start");
extern const uint8_t app_css_end[] asm("_binary_app_css_end");

static httpd_handle_t server;
static const eng_web_route_t *routes[CONFIG_ENG_WEB_MAX_ROUTES];
static size_t route_count;
static const eng_web_page_t *pages[CONFIG_ENG_WEB_MAX_PAGES];
static size_t page_count;
static const eng_web_section_t *sections[CONFIG_ENG_WEB_MAX_SECTIONS];
static size_t section_count;

static const eng_web_section_t admin_section = {
    .id = ENG_WEB_SECTION_ADMIN, .title = "Administration", .order = 1000,
};

/* ---- settings ------------------------------------------------------------ */

static const eng_setting_def_t settings[] = {
    ENG_SETTING_BOOL("login", "Require login",
                     "When off, everyone on the network can use and configure the device.", true, 0),
    ENG_SETTING_STRING("password", "Admin password", "8-63 characters.", CONFIG_ENG_WEB_PASSWORD,
                       8, 63, ENG_SETTING_F_SECRET),
    ENG_SETTING_INT("session_hours", "Stay logged in (hours)", NULL, 168, 1, 8760,
                    ENG_SETTING_F_ADVANCED),
};

/* ---- helpers ------------------------------------------------------------- */

static void common_headers(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
}

esp_err_t eng_web_send_json(httpd_req_t *req, const char *status, const char *json)
{
    httpd_resp_set_status(req, status ? status : "200 OK");
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    common_headers(req);
    return httpd_resp_sendstr(req, json ? json : "{}");
}

esp_err_t eng_web_send_error(httpd_req_t *req, const char *status, const char *message)
{
    /* Messages are fixed English strings from the firmware; escape quotes anyway. */
    char body[192];
    size_t n = strlcpy(body, "{\"error\":\"", sizeof(body));
    for (const char *c = message ? message : "Error"; *c && n + 3 < sizeof(body); ++c) {
        if (*c == '"' || *c == '\\') {
            body[n++] = '\\';
        }
        body[n++] = (*c >= 0x20) ? *c : ' ';
    }
    body[n] = '\0';
    strlcat(body, "\"}", sizeof(body));
    return eng_web_send_json(req, status, body);
}

esp_err_t eng_web_read_body(httpd_req_t *req, size_t max_len, char **out)
{
    *out = NULL;
    if (req->content_len > max_len) {
        return ESP_ERR_INVALID_SIZE;
    }
    char *buf = malloc(req->content_len + 1);
    if (buf == NULL) {
        return ESP_ERR_NO_MEM;
    }
    size_t received = 0;
    while (received < req->content_len) {
        const int r = httpd_req_recv(req, buf + received, req->content_len - received);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (r <= 0) {
            free(buf);
            return ESP_FAIL;
        }
        received += (size_t)r;
    }
    buf[received] = '\0';
    *out = buf;
    return ESP_OK;
}

/* ---- routing --------------------------------------------------------------- */

static bool csrf_ok(httpd_req_t *req)
{
    char value[16];
    return httpd_req_get_hdr_value_str(req, ENG_WEB_CSRF_HEADER, value, sizeof(value)) == ESP_OK &&
           strcmp(value, ENG_WEB_CSRF_VALUE) == 0;
}

static esp_err_t dispatch(httpd_req_t *req)
{
    const eng_web_route_t *route = req->user_ctx;
    if (req->method != HTTP_GET && req->method != HTTP_HEAD && !csrf_ok(req)) {
        return eng_web_send_error(req, "403 Forbidden", "Missing request header.");
    }
    if (route->access == ENG_WEB_ACCESS_PROTECTED && !eng_web_auth_check(req)) {
        return eng_web_send_error(req, "401 Unauthorized", "Login required.");
    }
    req->user_ctx = route->user_ctx;
    return route->handler(req);
}

static esp_err_t attach(const eng_web_route_t *route)
{
    const httpd_uri_t uri = {
        .uri = route->uri,
        .method = route->method,
        .handler = dispatch,
        .user_ctx = (void *)route,
    };
    const esp_err_t err = httpd_register_uri_handler(server, &uri);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Cannot register %s: %s (raise ENG_WEB_MAX_ROUTES?)", route->uri,
                 esp_err_to_name(err));
    }
    return err;
}

esp_err_t eng_web_register_route(const eng_web_route_t *route)
{
    if (route == NULL || route->uri == NULL || route->handler == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (route_count >= CONFIG_ENG_WEB_MAX_ROUTES) {
        ESP_LOGE(TAG, "Too many routes; raise CONFIG_ENG_WEB_MAX_ROUTES");
        return ESP_ERR_NO_MEM;
    }
    routes[route_count++] = route;
    return server ? attach(route) : ESP_OK;
}

static bool valid_page_id(const char *id)
{
    if (id == NULL || id[0] == '\0' || strlen(id) > 24) {
        return false;
    }
    for (const char *c = id; *c; ++c) {
        if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '-')) {
            return false;
        }
    }
    return true;
}

esp_err_t eng_web_register_section(const eng_web_section_t *section)
{
    if (section == NULL || !valid_page_id(section->id) || section->title == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    for (size_t i = 0; i < section_count; ++i) {
        if (strcmp(sections[i]->id, section->id) == 0) {
            return ESP_ERR_INVALID_STATE;
        }
    }
    if (section_count >= CONFIG_ENG_WEB_MAX_SECTIONS) {
        ESP_LOGE(TAG, "Too many sections; raise CONFIG_ENG_WEB_MAX_SECTIONS");
        return ESP_ERR_NO_MEM;
    }
    sections[section_count++] = section;
    return ESP_OK;
}

size_t eng_web_section_count(void)
{
    return section_count;
}

const eng_web_section_t *eng_web_section_at(size_t index)
{
    return index < section_count ? sections[index] : NULL;
}

esp_err_t eng_web_register_page(const eng_web_page_t *page)
{
    if (page == NULL || !valid_page_id(page->id) || page->title == NULL ||
        (page->section != NULL && !valid_page_id(page->section))) {
        return ESP_ERR_INVALID_ARG;
    }
    static const char *const reserved[] = {"overview", "settings", "system"};
    for (size_t i = 0; i < ENG_ARRAY_SIZE(reserved); ++i) {
        if (strcmp(page->id, reserved[i]) == 0) {
            return ESP_ERR_INVALID_STATE; /* built-in page ids */
        }
    }
    for (size_t i = 0; i < page_count; ++i) {
        if (strcmp(pages[i]->id, page->id) == 0) {
            return ESP_ERR_INVALID_STATE;
        }
    }
    if (page_count >= CONFIG_ENG_WEB_MAX_PAGES) {
        ESP_LOGE(TAG, "Too many pages; raise CONFIG_ENG_WEB_MAX_PAGES");
        return ESP_ERR_NO_MEM;
    }
    pages[page_count++] = page;
    return ESP_OK;
}

size_t eng_web_page_count(void)
{
    return page_count;
}

const eng_web_page_t *eng_web_page_at(size_t index)
{
    return index < page_count ? pages[index] : NULL;
}

bool eng_web_is_running(void)
{
    return server != NULL;
}

/* ---- static assets ------------------------------------------------------- */

typedef struct {
    const uint8_t *start;
    const uint8_t *end;
    const char *type;
} asset_t;

static esp_err_t send_asset(httpd_req_t *req)
{
    const asset_t *asset = req->user_ctx;
    httpd_resp_set_type(req, asset->type);
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    size_t len = (size_t)(asset->end - asset->start);
    /* EMBED_TXTFILES adds a terminating NUL that must not be sent. */
    if (len > 0 && asset->end[-1] == '\0') {
        --len;
    }
    return httpd_resp_send(req, (const char *)asset->start, (ssize_t)len);
}

static asset_t index_asset, js_asset, css_asset;

static esp_err_t no_favicon(httpd_req_t *req)
{
    httpd_resp_set_status(req, "204 No Content");
    httpd_resp_set_hdr(req, "Cache-Control", "max-age=86400");
    return httpd_resp_send(req, NULL, 0);
}

static const eng_web_route_t asset_routes[] = {
    {.uri = "/", .method = HTTP_GET, .handler = send_asset, .access = ENG_WEB_ACCESS_PUBLIC, .user_ctx = &index_asset},
    {.uri = "/app.js", .method = HTTP_GET, .handler = send_asset, .access = ENG_WEB_ACCESS_PUBLIC, .user_ctx = &js_asset},
    {.uri = "/app.css", .method = HTTP_GET, .handler = send_asset, .access = ENG_WEB_ACCESS_PUBLIC, .user_ctx = &css_asset},
    {.uri = "/favicon.ico", .method = HTTP_GET, .handler = no_favicon, .access = ENG_WEB_ACCESS_PUBLIC},
};

/* GET /ext/<id>.html and /ext/<id>.js */
static esp_err_t send_page_asset(httpd_req_t *req)
{
    const char *name = req->uri + strlen("/ext/");
    const char *dot = strrchr(name, '.');
    if (dot == NULL) {
        return httpd_resp_send_404(req);
    }
    const size_t id_len = (size_t)(dot - name);
    for (size_t i = 0; i < page_count; ++i) {
        const eng_web_page_t *p = pages[i];
        if (strlen(p->id) != id_len || strncmp(p->id, name, id_len) != 0) {
            continue;
        }
        const bool html = strcmp(dot, ".html") == 0;
        const bool js = strcmp(dot, ".js") == 0;
        const uint8_t *data = html ? p->html : js ? p->js : NULL;
        size_t len = html ? p->html_len : js ? p->js_len : 0;
        if (data == NULL) {
            break;
        }
        if (len > 0 && data[len - 1] == '\0') {
            --len;
        }
        httpd_resp_set_type(req, html ? "text/html; charset=utf-8" : "text/javascript; charset=utf-8");
        httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
        httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
        return httpd_resp_send(req, (const char *)data, (ssize_t)len);
    }
    return httpd_resp_send_404(req);
}

/* Empty skin stylesheet when no skin module provides /skin.css. */
static esp_err_t no_skin(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/css; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    return httpd_resp_sendstr(req, "/* no skin module */\n");
}

static const eng_web_route_t no_skin_route = {
    .uri = "/skin.css", .method = HTTP_GET, .handler = no_skin, .access = ENG_WEB_ACCESS_PUBLIC,
};

static const eng_web_route_t ext_route = {
    .uri = "/ext/*", .method = HTTP_GET, .handler = send_page_asset, .access = ENG_WEB_ACCESS_PUBLIC,
};

/* ---- module ---------------------------------------------------------------- */

static esp_err_t web_init(void)
{
    index_asset = (asset_t){index_html_start, index_html_end, "text/html; charset=utf-8"};
    js_asset = (asset_t){app_js_start, app_js_end, "text/javascript; charset=utf-8"};
    css_asset = (asset_t){app_css_start, app_css_end, "text/css; charset=utf-8"};

    esp_err_t err = eng_settings_register(ENG_WEB_MODULE, settings, ENG_ARRAY_SIZE(settings));
    if (err != ESP_OK) {
        return err;
    }
    err = eng_web_register_section(&admin_section);
    if (err != ESP_OK) {
        return err;
    }
    err = eng_web_auth_init();
    if (err != ESP_OK) {
        return err;
    }
    for (size_t i = 0; i < ENG_ARRAY_SIZE(asset_routes); ++i) {
        if ((err = eng_web_register_route(&asset_routes[i])) != ESP_OK) {
            return err;
        }
    }
    if ((err = eng_web_register_route(&ext_route)) != ESP_OK) {
        return err;
    }
    if ((err = eng_web_auth_register_routes()) != ESP_OK) {
        return err;
    }
    return eng_web_api_register_routes();
}

static esp_err_t web_start(void)
{
    esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }
    bool skin_route = false;
    for (size_t i = 0; i < route_count; ++i) {
        skin_route = skin_route || strcmp(routes[i]->uri, "/skin.css") == 0;
    }
    if (!skin_route && (err = eng_web_register_route(&no_skin_route)) != ESP_OK) {
        return err;
    }
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = CONFIG_ENG_WEB_PORT;
    config.max_uri_handlers = CONFIG_ENG_WEB_MAX_ROUTES;
    config.stack_size = CONFIG_ENG_WEB_STACK_SIZE;
    config.core_id = eng_task_core();
    config.lru_purge_enable = true;
    config.uri_match_fn = httpd_uri_match_wildcard;
    err = httpd_start(&server, &config);
    if (err != ESP_OK) {
        server = NULL;
        return err;
    }
    for (size_t i = 0; i < route_count; ++i) {
        if ((err = attach(routes[i])) != ESP_OK) {
            httpd_stop(server);
            server = NULL;
            return err;
        }
    }
    ESP_LOGI(TAG, "Web interface on port %d (%u routes, %u sections, %u pages)", CONFIG_ENG_WEB_PORT,
             (unsigned)route_count, (unsigned)section_count, (unsigned)page_count);
    return ESP_OK;
}

static void web_stop(void)
{
    if (server) {
        httpd_stop(server);
        server = NULL;
    }
}

static void web_describe(eng_status_t *st)
{
    eng_status_add(st, "Port", "%d", CONFIG_ENG_WEB_PORT);
    eng_status_add(st, "Login", "%s", eng_web_auth_login_required() ? "required" : "off");
    eng_status_add(st, "Active sessions", "%u", (unsigned)eng_web_auth_session_count());
    eng_status_add(st, "Extensions", "%u", (unsigned)page_count);
}

static eng_module_t web_module = {
    .name = "web",
    .title = "Web interface",
    .init = web_init,
    .start = web_start,
    .stop = web_stop,
    .describe = web_describe,
    .can_disable = false,
};
ENG_MODULE_REGISTER(web_module);
