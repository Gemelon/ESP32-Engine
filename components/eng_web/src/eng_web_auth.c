/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_web_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "eng_core.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "eng_web_auth";

#define COOKIE_NAME "eng_session"
#define TOKEN_LEN 32

typedef struct {
    char token[TOKEN_LEN + 1];
    int64_t expires_us;
} session_t;

static session_t sessions[CONFIG_ENG_WEB_MAX_SESSIONS];
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;

bool eng_web_auth_login_required(void)
{
    return eng_settings_get_bool(ENG_WEB_MODULE, "login");
}

void eng_web_auth_clear(void)
{
    taskENTER_CRITICAL(&lock);
    memset(sessions, 0, sizeof(sessions));
    taskEXIT_CRITICAL(&lock);
}

size_t eng_web_auth_session_count(void)
{
    const int64_t now = esp_timer_get_time();
    size_t n = 0;
    taskENTER_CRITICAL(&lock);
    for (size_t i = 0; i < CONFIG_ENG_WEB_MAX_SESSIONS; ++i) {
        if (sessions[i].token[0] && sessions[i].expires_us > now) {
            ++n;
        }
    }
    taskEXIT_CRITICAL(&lock);
    return n;
}

static bool equal_const_time(const char *a, const char *b, size_t len)
{
    unsigned char diff = 0;
    for (size_t i = 0; i < len; ++i) {
        diff |= (unsigned char)(a[i] ^ b[i]);
    }
    return diff == 0;
}

static bool session_valid(const char *token)
{
    if (strlen(token) != TOKEN_LEN) {
        return false;
    }
    const int64_t now = esp_timer_get_time();
    bool ok = false;
    taskENTER_CRITICAL(&lock);
    for (size_t i = 0; i < CONFIG_ENG_WEB_MAX_SESSIONS; ++i) {
        if (sessions[i].token[0] && sessions[i].expires_us > now &&
            equal_const_time(sessions[i].token, token, TOKEN_LEN)) {
            ok = true;
        }
    }
    taskEXIT_CRITICAL(&lock);
    return ok;
}

static bool read_cookie(httpd_req_t *req, char *token, size_t len)
{
    size_t size = len;
    return httpd_req_get_cookie_val(req, COOKIE_NAME, token, &size) == ESP_OK;
}

bool eng_web_auth_check(httpd_req_t *req)
{
    if (!eng_web_auth_login_required()) {
        return true;
    }
    char token[TOKEN_LEN + 1];
    return read_cookie(req, token, sizeof(token)) && session_valid(token);
}

static void new_session(char token[TOKEN_LEN + 1], int64_t lifetime_us)
{
    uint8_t random[TOKEN_LEN / 2];
    esp_fill_random(random, sizeof(random));
    for (size_t i = 0; i < sizeof(random); ++i) {
        snprintf(token + 2 * i, 3, "%02x", random[i]);
    }
    const int64_t now = esp_timer_get_time();
    taskENTER_CRITICAL(&lock);
    /* Reuse an expired slot, otherwise replace the one that expires first. */
    size_t slot = 0;
    for (size_t i = 0; i < CONFIG_ENG_WEB_MAX_SESSIONS; ++i) {
        if (sessions[i].token[0] == '\0' || sessions[i].expires_us <= now) {
            slot = i;
            break;
        }
        if (sessions[i].expires_us < sessions[slot].expires_us) {
            slot = i;
        }
    }
    memcpy(sessions[slot].token, token, TOKEN_LEN + 1);
    sessions[slot].expires_us = now + lifetime_us;
    taskEXIT_CRITICAL(&lock);
}

static void drop_session(const char *token)
{
    taskENTER_CRITICAL(&lock);
    for (size_t i = 0; i < CONFIG_ENG_WEB_MAX_SESSIONS; ++i) {
        if (strcmp(sessions[i].token, token) == 0) {
            memset(&sessions[i], 0, sizeof(sessions[i]));
        }
    }
    taskEXIT_CRITICAL(&lock);
}

/* GET /api/session */
static esp_err_t session_get(httpd_req_t *req)
{
    char name[33];
    eng_device_name(name, sizeof(name));
    const bool authenticated = eng_web_auth_check(req);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "loginRequired", eng_web_auth_login_required());
    cJSON_AddBoolToObject(root, "authenticated", authenticated);
    cJSON_AddStringToObject(root, "device", name);
    cJSON *footer = cJSON_AddObjectToObject(root, "footer");
    cJSON_AddStringToObject(footer, "copyright", CONFIG_ENG_WEB_FOOTER_COPYRIGHT);
#if CONFIG_ENG_WEB_FOOTER_CONNECTION
    cJSON_AddBoolToObject(footer, "connection", true);
#else
    cJSON_AddBoolToObject(footer, "connection", false);
#endif
#if CONFIG_ENG_WEB_FOOTER_VERSION
    /* The version helps attackers pick exploits, so only show it to users. */
    if (authenticated) {
        cJSON_AddStringToObject(footer, "version", esp_app_get_description()->version);
    }
#endif
#if CONFIG_ENG_WEB_HEADER_CLOCK
    /* Device time for the header clock; 0 while unknown. Polled every 5 s. */
    cJSON_AddNumberToObject(root, "utc", eng_time_valid() ? (double)time(NULL) : 0);
#endif
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (body == NULL) {
        return eng_web_send_error(req, "500 Internal Server Error", "Out of memory.");
    }
    const esp_err_t err = eng_web_send_json(req, "200 OK", body);
    cJSON_free(body);
    return err;
}

/* POST /api/login {"password": "..."} */
static esp_err_t login_post(httpd_req_t *req)
{
    char *body = NULL;
    if (eng_web_read_body(req, 256, &body) != ESP_OK) {
        return eng_web_send_error(req, "400 Bad Request", "Invalid request.");
    }
    cJSON *root = cJSON_Parse(body);
    free(body);
    const cJSON *pw = cJSON_GetObjectItemCaseSensitive(root, "password");
    char expected[64];
    eng_settings_get_str(ENG_WEB_MODULE, "password", expected, sizeof(expected));
    bool ok = false;
    if (cJSON_IsString(pw) && pw->valuestring != NULL) {
        const size_t len = strlen(pw->valuestring);
        ok = len == strlen(expected) && equal_const_time(pw->valuestring, expected, len);
    }
    cJSON_Delete(root);
    memset(expected, 0, sizeof(expected));
    if (!ok) {
        ESP_LOGW(TAG, "Failed login attempt");
        vTaskDelay(pdMS_TO_TICKS(1000)); /* slows down guessing */
        return eng_web_send_error(req, "401 Unauthorized", "Wrong password.");
    }
    const int32_t hours = eng_settings_get_int(ENG_WEB_MODULE, "session_hours");
    char token[TOKEN_LEN + 1];
    new_session(token, (int64_t)hours * 3600LL * 1000000LL);
    char cookie[128];
    snprintf(cookie, sizeof(cookie), COOKIE_NAME "=%s; Path=/; HttpOnly; SameSite=Strict; Max-Age=%ld",
             token, (long)hours * 3600L);
    httpd_resp_set_hdr(req, "Set-Cookie", cookie);
    return eng_web_send_json(req, "200 OK", "{\"ok\":true}");
}

/* POST /api/logout */
static esp_err_t logout_post(httpd_req_t *req)
{
    char token[TOKEN_LEN + 1];
    if (read_cookie(req, token, sizeof(token))) {
        drop_session(token);
    }
    httpd_resp_set_hdr(req, "Set-Cookie", COOKIE_NAME "=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0");
    return eng_web_send_json(req, "200 OK", "{\"ok\":true}");
}

static const eng_web_route_t auth_routes[] = {
    {.uri = "/api/session", .method = HTTP_GET, .handler = session_get, .access = ENG_WEB_ACCESS_PUBLIC},
    {.uri = "/api/login", .method = HTTP_POST, .handler = login_post, .access = ENG_WEB_ACCESS_PUBLIC},
    {.uri = "/api/logout", .method = HTTP_POST, .handler = logout_post, .access = ENG_WEB_ACCESS_PUBLIC},
};

static void on_setting(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    const eng_event_setting_t *changed = data;
    if (strcmp(changed->module, ENG_WEB_MODULE) == 0 && strcmp(changed->key, "password") == 0) {
        ESP_LOGI(TAG, "Password changed; all sessions ended");
        eng_web_auth_clear();
    }
}

esp_err_t eng_web_auth_init(void)
{
    return esp_event_handler_register(ENG_EVENT, ENG_EVENT_SETTING_CHANGED, on_setting, NULL);
}

esp_err_t eng_web_auth_register_routes(void)
{
    for (size_t i = 0; i < ENG_ARRAY_SIZE(auth_routes); ++i) {
        const esp_err_t err = eng_web_register_route(&auth_routes[i]);
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}
