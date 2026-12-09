/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Glue component between eng_ota and eng_web: the update page
 * ("Administration -> Update") and its API.
 */

#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "eng_core.h"
#include "eng_ota.h"
#include "eng_web.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "sdkconfig.h"

static const char *TAG = "eng_ota_web";

extern const uint8_t update_html_start[] asm("_binary_update_html_start");
extern const uint8_t update_html_end[] asm("_binary_update_html_end");
extern const uint8_t update_js_start[] asm("_binary_update_js_start");
extern const uint8_t update_js_end[] asm("_binary_update_js_end");

#define CHUNK 4096
#define MAX_TIMEOUTS 5

static const char *phase_name(eng_ota_phase_t phase)
{
    switch (phase) {
    case ENG_OTA_CHECKING: return "checking";
    case ENG_OTA_DOWNLOADING: return "downloading";
    case ENG_OTA_RECEIVING: return "receiving";
    case ENG_OTA_RESTARTING: return "restarting";
    case ENG_OTA_FAILED: return "failed";
    default: return "idle";
    }
}

static esp_err_t send_cjson(httpd_req_t *req, cJSON *root)
{
    char *body = root ? cJSON_PrintUnformatted(root) : NULL;
    cJSON_Delete(root);
    if (body == NULL) {
        return eng_web_send_error(req, "500 Internal Server Error", "Out of memory.");
    }
    const esp_err_t err = eng_web_send_json(req, "200 OK", body);
    cJSON_free(body);
    return err;
}

/* Error response with the message of the last operation. */
static esp_err_t send_ota_error(httpd_req_t *req, const char *status)
{
    eng_ota_status_t o;
    eng_ota_get_status(&o);
    return eng_web_send_error(req, status, o.message[0] ? o.message : "Another operation is running.");
}

/* ---- GET /api/ota ---------------------------------------------------------------- */

static esp_err_t status_get(httpd_req_t *req)
{
    eng_ota_status_t o;
    eng_ota_get_status(&o);
    const esp_app_desc_t *app = esp_app_get_description();
    const esp_partition_t *running = esp_ota_get_running_partition();
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "phase", phase_name(o.phase));
    cJSON_AddStringToObject(root, "message", o.message);
    cJSON_AddStringToObject(root, "version", app->version);
    cJSON_AddStringToObject(root, "project", app->project_name);
    char built[40];
    snprintf(built, sizeof(built), "%.16s %.16s", app->date, app->time);
    cJSON_AddStringToObject(root, "built", built);
    cJSON_AddStringToObject(root, "slot", running ? running->label : "");
    cJSON_AddNumberToObject(root, "slotSize", (double)eng_ota_slot_size());
    cJSON_AddBoolToObject(root, "rollback", o.rollback);
    cJSON_AddBoolToObject(root, "pendingVerify", o.pending_verify);
    cJSON_AddStringToObject(root, "rejected", o.rejected_version);
    cJSON_AddBoolToObject(root, "configured", o.configured);
    cJSON_AddNumberToObject(root, "lastCheck", o.last_check_age_s);
    cJSON_AddBoolToObject(root, "available", o.available);
    cJSON_AddStringToObject(root, "latest", o.latest_version);
    cJSON_AddStringToObject(root, "notes", o.notes);
    cJSON_AddNumberToObject(root, "size", o.latest_size);
    cJSON_AddNumberToObject(root, "done", o.done);
    cJSON_AddNumberToObject(root, "total", o.total);
    cJSON_AddNumberToObject(root, "generation", o.generation);
    cJSON_AddBoolToObject(root, "usbOnly", o.usb_only);
    cJSON_AddStringToObject(root, "usbVersion", o.usb_version);
    cJSON_AddStringToObject(root, "installUrl", o.install_url);
#if CONFIG_ENG_OTA_WEB_UPLOAD
    cJSON_AddBoolToObject(root, "upload", true);
#else
    cJSON_AddBoolToObject(root, "upload", false);
#endif
    return send_cjson(req, root);
}

/* ---- POST /api/ota/check, /api/ota/install ------------------------------------------- */

static esp_err_t check_post(httpd_req_t *req)
{
    eng_ota_status_t o;
    eng_ota_get_status(&o);
    if (!o.configured) {
        return eng_web_send_error(req, "409 Conflict", "No update server set.");
    }
    if (eng_ota_check() != ESP_OK) {
        return eng_web_send_error(req, "409 Conflict", "Another operation is running.");
    }
    return eng_web_send_json(req, "202 Accepted", "{\"ok\":true}");
}

static esp_err_t install_post(httpd_req_t *req)
{
    char *body = NULL;
    if (eng_web_read_body(req, 256, &body) != ESP_OK) {
        return eng_web_send_error(req, "400 Bad Request", "Invalid request.");
    }
    cJSON *root = cJSON_Parse(body);
    free(body);
    const cJSON *version = cJSON_GetObjectItemCaseSensitive(root, "version");
    const esp_err_t err = cJSON_IsString(version) ? eng_ota_install(version->valuestring) : ESP_ERR_NOT_FOUND;
    cJSON_Delete(root);
    if (err == ESP_ERR_NOT_FOUND) {
        return eng_web_send_error(req, "409 Conflict", "No update available. Check again.");
    }
    if (err != ESP_OK) {
        return send_ota_error(req, "409 Conflict");
    }
    return eng_web_send_json(req, "202 Accepted", "{\"ok\":true}");
}

/* ---- POST /api/ota/upload (body: firmware image) ----------------------------------------- */

#if CONFIG_ENG_OTA_WEB_UPLOAD
static esp_err_t upload_post(httpd_req_t *req)
{
    const size_t size = req->content_len;
    if (size == 0) {
        return eng_web_send_error(req, "400 Bad Request", "This is not a firmware file.");
    }
    if (size > eng_ota_slot_size()) {
        return eng_web_send_error(req, "413 Content Too Large", "The firmware is too large for the update slot.");
    }
    if (eng_ota_write_begin(size) != ESP_OK) {
        return send_ota_error(req, "409 Conflict");
    }
    char *buf = malloc(CHUNK);
    size_t remaining = size;
    int timeouts = 0;
    esp_err_t err = buf ? ESP_OK : ESP_ERR_NO_MEM;
    while (err == ESP_OK && remaining > 0) {
        const int r = httpd_req_recv(req, buf, remaining < CHUNK ? remaining : CHUNK);
        if (r == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= MAX_TIMEOUTS) {
            continue;
        }
        if (r <= 0) {
            err = ESP_FAIL; /* connection lost */
            break;
        }
        timeouts = 0;
        err = eng_ota_write(buf, (size_t)r);
        remaining -= (size_t)r;
    }
    free(buf);
    if (err == ESP_FAIL || err == ESP_ERR_NO_MEM) {
        eng_ota_write_end(false);
        ESP_LOGW(TAG, "Firmware upload aborted");
        return err == ESP_FAIL ? ESP_FAIL
                               : eng_web_send_error(req, "500 Internal Server Error", "Out of memory.");
    }
    if (err != ESP_OK || eng_ota_write_end(true) != ESP_OK) {
        return send_ota_error(req, "422 Unprocessable Content");
    }
    return eng_web_send_json(req, "200 OK", "{\"ok\":true}");
}
#endif

/* ---- module ------------------------------------------------------------------------------- */

static const eng_web_route_t routes[] = {
    {.uri = "/api/ota", .method = HTTP_GET, .handler = status_get, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/ota/check", .method = HTTP_POST, .handler = check_post, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/ota/install", .method = HTTP_POST, .handler = install_post, .access = ENG_WEB_ACCESS_PROTECTED},
#if CONFIG_ENG_OTA_WEB_UPLOAD
    {.uri = "/api/ota/upload", .method = HTTP_POST, .handler = upload_post, .access = ENG_WEB_ACCESS_PROTECTED},
#endif
};

static eng_web_page_t page = {
    .id = "update",
    .title = "Update",
    .placement = ENG_WEB_PLACEMENT_TAB,
    .section = ENG_WEB_SECTION_ADMIN,
    .order = 170,
};

static esp_err_t ota_web_init(void)
{
    page.html = update_html_start;
    page.html_len = (size_t)(update_html_end - update_html_start);
    page.js = update_js_start;
    page.js_len = (size_t)(update_js_end - update_js_start);
    esp_err_t err = eng_web_register_page(&page);
    for (size_t i = 0; err == ESP_OK && i < ENG_ARRAY_SIZE(routes); ++i) {
        err = eng_web_register_route(&routes[i]);
    }
    return err;
}

static const char *const deps[] = {"ota", "web", NULL};

static eng_module_t ota_web_module = {
    .name = "ota_web",
    .title = "Update page",
    .depends = deps,
    .init = ota_web_init,
};
ENG_MODULE_REGISTER(ota_web_module);
