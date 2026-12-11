/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Glue component between eng_network and eng_web: shows in the Wi-Fi card of
 * the settings page whether the device is connected and under which address
 * it can be reached. After new credentials are saved, a dialog follows the
 * connection attempt and shows the new address while the browser is still on
 * the setup access point.
 */

#include <string.h>

#include "cJSON.h"
#include "eng_core.h"
#include "eng_network.h"
#include "eng_web.h"

extern const uint8_t setup_html_start[] asm("_binary_network_setup_html_start");
extern const uint8_t setup_html_end[] asm("_binary_network_setup_html_end");
extern const uint8_t setup_js_start[] asm("_binary_network_setup_js_start");
extern const uint8_t setup_js_end[] asm("_binary_network_setup_js_end");

static const char *fail_word(eng_network_fail_t fail)
{
    switch (fail) {
    case ENG_NETWORK_FAIL_WRONG_PASSWORD: return "password";
    case ENG_NETWORK_FAIL_NOT_FOUND: return "not_found";
    case ENG_NETWORK_FAIL_OTHER: return "other";
    default: return "";
    }
}

/* <host>.local only works when a module announces it. By convention that
 * module is called "mdns" (for example the one of EBCTester). */
static bool mdns_running(void)
{
    for (size_t i = 0; i < eng_module_count(); ++i) {
        const eng_module_t *m = eng_module_at(i);
        if (strcmp(m->name, "mdns") == 0) {
            return m->state == ENG_MODULE_RUNNING;
        }
    }
    return false;
}

/* GET /api/network */
static esp_err_t network_get(httpd_req_t *req)
{
    eng_network_status_t s;
    eng_network_get_status(&s);
    char ssid[33];
    eng_settings_get_str("network", "ssid", ssid, sizeof(ssid));

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ssidSet", ssid[0] != '\0');
    /* false in the maker mode until the hardware configuration is active */
    cJSON_AddBoolToObject(root, "stationAllowed", eng_hw_active());
    cJSON_AddBoolToObject(root, "configured", s.configured);
    cJSON_AddBoolToObject(root, "connected", s.connected);
    cJSON_AddBoolToObject(root, "connecting", s.connecting);
    cJSON_AddNumberToObject(root, "attempt", (double)s.attempt);
    cJSON_AddStringToObject(root, "fail", fail_word(s.fail));
    cJSON_AddNumberToObject(root, "failures", s.failures);
    cJSON_AddStringToObject(root, "ssid", s.configured ? s.ssid : ssid);
    cJSON_AddStringToObject(root, "ip", s.ip);
    cJSON_AddNumberToObject(root, "rssi", s.rssi);
    cJSON_AddStringToObject(root, "hostname", s.hostname);
    cJSON_AddBoolToObject(root, "mdns", mdns_running());
    cJSON_AddBoolToObject(root, "apActive", s.ap_active);
    cJSON_AddStringToObject(root, "apSsid", s.ap_ssid);
    cJSON_AddStringToObject(root, "apIp", s.ap_ip);

    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (body == NULL) {
        return eng_web_send_error(req, "500 Internal Server Error", "Out of memory.");
    }
    const esp_err_t err = eng_web_send_json(req, "200 OK", body);
    cJSON_free(body);
    return err;
}

/* POST /api/network/ap-off: the user has noted the new address. */
static esp_err_t ap_off_post(httpd_req_t *req)
{
    if (eng_network_stop_setup_ap() != ESP_OK) {
        return eng_web_send_error(req, "409 Conflict", "The setup access point cannot be switched off now.");
    }
    return eng_web_send_json(req, "200 OK", "{\"ok\":true}");
}

static const eng_web_route_t routes[] = {
    {.uri = "/api/network", .method = HTTP_GET, .handler = network_get, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/network/ap-off", .method = HTTP_POST, .handler = ap_off_post, .access = ENG_WEB_ACCESS_PROTECTED},
};

static eng_web_page_t page = {
    .id = "network-setup",
    .title = "Wi-Fi connection",
    .placement = ENG_WEB_PLACEMENT_SETTINGS,
    .settings_group = "network",
};

static esp_err_t network_web_init(void)
{
    page.html = setup_html_start;
    page.html_len = (size_t)(setup_html_end - setup_html_start);
    page.js = setup_js_start;
    page.js_len = (size_t)(setup_js_end - setup_js_start);
    esp_err_t err = eng_web_register_page(&page);
    for (size_t i = 0; err == ESP_OK && i < ENG_ARRAY_SIZE(routes); ++i) {
        err = eng_web_register_route(&routes[i]);
    }
    return err;
}

static const char *const deps[] = {"network", "web", NULL};

static eng_module_t network_web_module = {
    .name = "network_web",
    .title = "Wi-Fi connection page",
    .depends = deps,
    .init = network_web_init,
};
ENG_MODULE_REGISTER(network_web_module);
