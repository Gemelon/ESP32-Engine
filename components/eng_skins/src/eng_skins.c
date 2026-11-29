/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_skins.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "eng_core.h"
#include "eng_web.h"
#include "esp_log.h"
#include "sdkconfig.h"

static const char *TAG = "eng_skins";
static const char *MODULE = "skins";

extern const char dark_css_start[] asm("_binary_dark_css_start");
extern const char dark_css_end[] asm("_binary_dark_css_end");
extern const uint8_t skin_html_start[] asm("_binary_skin_settings_html_start");
extern const uint8_t skin_html_end[] asm("_binary_skin_settings_html_end");
extern const uint8_t skin_js_start[] asm("_binary_skin_settings_js_start");
extern const uint8_t skin_js_end[] asm("_binary_skin_settings_js_end");

#define MAX_BUILTIN 8
#define CHUNK 2048
#define REL_MAX 128

typedef struct {
    char name[ENG_SKINS_NAME_MAX + 1];
    const char *title;
    const char *css;
    size_t len;
} builtin_t;

static builtin_t builtins[MAX_BUILTIN];
static size_t builtin_count;
static const eng_skins_file_source_t *file_source;

/* ---- names and paths ----------------------------------------------------- */

bool eng_skins_name_valid(const char *name)
{
    if (name == NULL || name[0] == '\0' || strlen(name) > ENG_SKINS_NAME_MAX) {
        return false;
    }
    for (const char *c = name; *c; ++c) {
        if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '-' || *c == '_')) {
            return false;
        }
    }
    return true;
}

/* Relative asset path inside a skin: no "..", ".", empty segments, control
 * characters or backslashes. */
static bool rel_valid(const char *rel)
{
    if (rel == NULL || rel[0] == '\0' || rel[0] == '/' || strlen(rel) > REL_MAX) {
        return false;
    }
    const char *seg = rel;
    for (const char *c = rel;; ++c) {
        if (*c == '/' || *c == '\0') {
            const size_t len = (size_t)(c - seg);
            if (len == 0 || (len == 1 && seg[0] == '.') || (len == 2 && seg[0] == '.' && seg[1] == '.')) {
                return false;
            }
            if (*c == '\0') {
                return true;
            }
            seg = c + 1;
        } else if ((unsigned char)*c < 0x20 || *c == '\\' || *c == ':') {
            return false;
        }
    }
}

static const char *content_type(const char *rel)
{
    static const struct {
        const char *ext;
        const char *type;
    } types[] = {
        {".css", "text/css; charset=utf-8"}, {".png", "image/png"}, {".jpg", "image/jpeg"},
        {".jpeg", "image/jpeg"}, {".gif", "image/gif"}, {".svg", "image/svg+xml"},
        {".webp", "image/webp"}, {".ico", "image/x-icon"}, {".woff2", "font/woff2"},
        {".woff", "font/woff"}, {".json", "application/json"},
    };
    const char *dot = strrchr(rel, '.');
    for (size_t i = 0; dot && i < ENG_ARRAY_SIZE(types); ++i) {
        if (strcasecmp(dot, types[i].ext) == 0) {
            return types[i].type;
        }
    }
    return "application/octet-stream";
}

/* ---- skins ---------------------------------------------------------------- */

esp_err_t eng_skins_add_builtin(const char *name, const char *title, const char *css, size_t len)
{
    if (!eng_skins_name_valid(name) || css == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    while (len > 0 && css[len - 1] == '\0') {
        --len; /* EMBED_TXTFILES terminator */
    }
    for (size_t i = 0; i < builtin_count; ++i) {
        if (strcmp(builtins[i].name, name) == 0) {
            return ESP_ERR_INVALID_STATE;
        }
    }
    if (builtin_count >= MAX_BUILTIN) {
        return ESP_ERR_NO_MEM;
    }
    builtin_t *b = &builtins[builtin_count++];
    strlcpy(b->name, name, sizeof(b->name));
    b->title = title ? title : name;
    b->css = css;
    b->len = len;
    return ESP_OK;
}

void eng_skins_set_file_source(const eng_skins_file_source_t *source)
{
    file_source = source;
}

static const builtin_t *find_builtin(const char *name)
{
    for (size_t i = 0; i < builtin_count; ++i) {
        if (strcmp(builtins[i].name, name) == 0) {
            return &builtins[i];
        }
    }
    return NULL;
}

static bool file_exists(const char *name, const char *rel)
{
    if (file_source == NULL) {
        return false;
    }
    size_t size;
    void *h = file_source->open(name, rel, &size);
    if (h) {
        file_source->close(h);
        return true;
    }
    return false;
}

typedef struct {
    char title[48];
    int api_version;
} manifest_t;

static void read_manifest(const char *name, manifest_t *m)
{
    strlcpy(m->title, name, sizeof(m->title));
    m->api_version = 1;
    if (file_source == NULL) {
        return;
    }
    size_t size = 0;
    void *h = file_source->open(name, "manifest.json", &size);
    if (h == NULL) {
        return;
    }
    char buf[512];
    const int n = size < sizeof(buf) ? file_source->read(h, buf, sizeof(buf) - 1) : -1;
    file_source->close(h);
    if (n <= 0) {
        return;
    }
    buf[n] = '\0';
    cJSON *root = cJSON_Parse(buf);
    const cJSON *title = cJSON_GetObjectItemCaseSensitive(root, "title");
    const cJSON *api = cJSON_GetObjectItemCaseSensitive(root, "apiVersion");
    if (cJSON_IsString(title) && title->valuestring[0]) {
        strlcpy(m->title, title->valuestring, sizeof(m->title));
    }
    if (cJSON_IsNumber(api)) {
        m->api_version = api->valueint;
    }
    cJSON_Delete(root);
}

/* Usable skin: built-in, or a file skin with theme.css and a supported API. */
static bool skin_usable(const char *name)
{
    if (find_builtin(name)) {
        return true;
    }
    if (!eng_skins_name_valid(name) || !file_exists(name, "theme.css")) {
        return false;
    }
    manifest_t m;
    read_manifest(name, &m);
    return m.api_version <= ENG_SKINS_API_VERSION;
}

/* The chosen skin. Its files are not checked here (this runs on every page
 * load): activation checks them, and a skin that disappears later simply
 * loads nothing, which shows the default design. */
static void chosen_skin(char *out, size_t len)
{
    eng_settings_get_str(MODULE, "skin", out, len);
}

/* ---- settings --------------------------------------------------------------- */

static bool name_ok(const char *v)
{
    return eng_skins_name_valid(v);
}

static const eng_setting_def_t settings[] = {
    {
        /* Changed through the design card. */
        .key = "skin", .label = "Skin", .type = ENG_SETTING_TYPE_STRING, .flags = ENG_SETTING_F_HIDDEN,
        .def_str = CONFIG_ENG_SKINS_DEFAULT, .min = 1, .max = ENG_SKINS_NAME_MAX, .validate = name_ok,
    },
};

/* ---- HTTP ----------------------------------------------------------------------- */

/* GET /skin.css: imports the active skin so its relative URLs resolve
 * inside /skins/<name>/. */
static esp_err_t skin_css_get(httpd_req_t *req)
{
    char name[ENG_SKINS_NAME_MAX + 1];
    chosen_skin(name, sizeof(name));
    char body[96];
    if (strcmp(name, "default") == 0) {
        strlcpy(body, "/* default skin */\n", sizeof(body));
    } else {
        snprintf(body, sizeof(body), "@import url(\"/skins/%s/theme.css\");\n", name);
    }
    httpd_resp_set_type(req, "text/css; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    return httpd_resp_sendstr(req, body);
}

/* GET /skins/<name>/<file> */
static esp_err_t skin_file_get(httpd_req_t *req)
{
    char path[ENG_SKINS_NAME_MAX + REL_MAX + 4];
    const char *p = req->uri + strlen("/skins/");
    const size_t plen = strcspn(p, "?#");
    if (plen >= sizeof(path)) {
        return httpd_resp_send_404(req);
    }
    memcpy(path, p, plen);
    path[plen] = '\0';
    char *slash = strchr(path, '/');
    if (slash == NULL) {
        return httpd_resp_send_404(req);
    }
    *slash = '\0';
    const char *name = path;
    const char *rel = slash + 1;
    if (!eng_skins_name_valid(name) || !rel_valid(rel)) {
        return httpd_resp_send_404(req);
    }
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    const builtin_t *b = find_builtin(name);
    if (b) {
        httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
        if (strcmp(rel, "theme.css") != 0) {
            return httpd_resp_send_404(req);
        }
        httpd_resp_set_type(req, "text/css; charset=utf-8");
        return httpd_resp_send(req, b->css, (ssize_t)b->len);
    }
    size_t size = 0;
    void *h = file_source ? file_source->open(name, rel, &size) : NULL;
    if (h == NULL) {
        return httpd_resp_send_404(req);
    }
    /* Skin files rarely change; a minute of caching saves storage reads. */
    httpd_resp_set_hdr(req, "Cache-Control", "max-age=60");
    char *buf = malloc(CHUNK);
    if (buf == NULL) {
        file_source->close(h);
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, content_type(rel));
    esp_err_t err = ESP_OK;
    int n;
    while ((n = file_source->read(h, buf, CHUNK)) > 0) {
        if ((err = httpd_resp_send_chunk(req, buf, n)) != ESP_OK) {
            break;
        }
    }
    file_source->close(h);
    free(buf);
    if (err != ESP_OK || n < 0) {
        httpd_resp_send_chunk(req, NULL, 0);
        return ESP_FAIL;
    }
    return httpd_resp_send_chunk(req, NULL, 0);
}

typedef struct {
    cJSON *list;
} list_ctx_t;

static void add_file_skin(const char *name, void *arg)
{
    list_ctx_t *ctx = arg;
    if (!eng_skins_name_valid(name) || find_builtin(name)) {
        return; /* built-in names cannot be replaced */
    }
    cJSON *item;
    cJSON_ArrayForEach(item, ctx->list) {
        if (strcmp(cJSON_GetObjectItemCaseSensitive(item, "name")->valuestring, name) == 0) {
            return; /* SD card and internal memory have the same skin */
        }
    }
    manifest_t m;
    read_manifest(name, &m);
    item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "name", name);
    cJSON_AddStringToObject(item, "title", m.title);
    cJSON_AddBoolToObject(item, "builtin", false);
    cJSON_AddBoolToObject(item, "complete", file_exists(name, "theme.css"));
    cJSON_AddBoolToObject(item, "compatible", m.api_version <= ENG_SKINS_API_VERSION);
    cJSON_AddItemToArray(ctx->list, item);
}

/* GET /api/skins */
static esp_err_t skins_get(httpd_req_t *req)
{
    char active[ENG_SKINS_NAME_MAX + 1], chosen[ENG_SKINS_NAME_MAX + 1];
    chosen_skin(chosen, sizeof(chosen));
    strlcpy(active, chosen, sizeof(active));
    if (!skin_usable(active)) {
        strlcpy(active, "default", sizeof(active));
    }
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "active", active);
    cJSON_AddStringToObject(root, "chosen", chosen);
    cJSON_AddNumberToObject(root, "apiVersion", ENG_SKINS_API_VERSION);
    cJSON_AddBoolToObject(root, "files", file_source != NULL);
    cJSON *list = cJSON_AddArrayToObject(root, "skins");
    for (size_t i = 0; i < builtin_count; ++i) {
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "name", builtins[i].name);
        cJSON_AddStringToObject(item, "title", builtins[i].title);
        cJSON_AddBoolToObject(item, "builtin", true);
        cJSON_AddBoolToObject(item, "complete", true);
        cJSON_AddBoolToObject(item, "compatible", true);
        cJSON_AddItemToArray(list, item);
    }
    if (file_source && file_source->list) {
        list_ctx_t ctx = {.list = list};
        file_source->list(add_file_skin, &ctx);
    }
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (body == NULL) {
        return eng_web_send_error(req, "500 Internal Server Error", "Out of memory.");
    }
    const esp_err_t err = eng_web_send_json(req, "200 OK", body);
    cJSON_free(body);
    return err;
}

/* POST /api/skins/active {"name":"dark"} */
static esp_err_t active_post(httpd_req_t *req)
{
    char *body = NULL;
    if (eng_web_read_body(req, 128, &body) != ESP_OK) {
        return eng_web_send_error(req, "400 Bad Request", "Invalid request.");
    }
    cJSON *root = cJSON_Parse(body);
    free(body);
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(root, "name");
    esp_err_t err = ESP_ERR_INVALID_ARG;
    if (cJSON_IsString(name) && skin_usable(name->valuestring)) {
        err = eng_settings_set_str(MODULE, "skin", name->valuestring);
    }
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Skin '%s' activated", name->valuestring);
    }
    cJSON_Delete(root);
    if (err != ESP_OK) {
        return eng_web_send_error(req, "400 Bad Request", "Skin not available.");
    }
    return eng_web_send_json(req, "200 OK", "{\"ok\":true}");
}

static const eng_web_route_t routes[] = {
    {.uri = "/skin.css", .method = HTTP_GET, .handler = skin_css_get, .access = ENG_WEB_ACCESS_PUBLIC},
    {.uri = "/skins/*", .method = HTTP_GET, .handler = skin_file_get, .access = ENG_WEB_ACCESS_PUBLIC},
    {.uri = "/api/skins", .method = HTTP_GET, .handler = skins_get, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/skins/active", .method = HTTP_POST, .handler = active_post, .access = ENG_WEB_ACCESS_PROTECTED},
};

static eng_web_page_t settings_page = {
    .id = "skin-settings",
    .title = "Design",
    .placement = ENG_WEB_PLACEMENT_SETTINGS,
    .settings_group = "skins",
};

/* ---- module ------------------------------------------------------------------- */

static esp_err_t skins_init(void)
{
    esp_err_t err = eng_settings_register(MODULE, settings, ENG_ARRAY_SIZE(settings));
    static const char empty[] = "/* default skin */\n";
    if (err == ESP_OK) {
        err = eng_skins_add_builtin("default", "Default", empty, sizeof(empty) - 1);
    }
#if CONFIG_ENG_SKINS_DARK
    if (err == ESP_OK) {
        err = eng_skins_add_builtin("dark", "Dark", dark_css_start, (size_t)(dark_css_end - dark_css_start));
    }
#endif
    settings_page.html = skin_html_start;
    settings_page.html_len = (size_t)(skin_html_end - skin_html_start);
    settings_page.js = skin_js_start;
    settings_page.js_len = (size_t)(skin_js_end - skin_js_start);
    if (err == ESP_OK) {
        err = eng_web_register_page(&settings_page);
    }
    for (size_t i = 0; err == ESP_OK && i < ENG_ARRAY_SIZE(routes); ++i) {
        err = eng_web_register_route(&routes[i]);
    }
    return err;
}

static void skins_describe(eng_status_t *st)
{
    char name[ENG_SKINS_NAME_MAX + 1];
    chosen_skin(name, sizeof(name));
    eng_status_add(st, "Active skin", "%s", name);
    eng_status_add(st, "Skin files", "%s", file_source ? "supported" : "not available");
}

static const char *const deps[] = {"web", NULL};

static eng_module_t skins_module = {
    .name = "skins",
    .title = "Skins",
    .depends = deps,
    .init = skins_init,
    .describe = skins_describe,
};
ENG_MODULE_REGISTER(skins_module);
