/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_network.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "eng_core.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "sdkconfig.h"

static const char *TAG = "eng_network";
static const char *MODULE = "network";

ESP_EVENT_DEFINE_BASE(ENG_NETWORK_EVENT);
/* Private events: timer callbacks hand work to the event loop task, so all
 * Wi-Fi state changes run in one task. */
ESP_EVENT_DEFINE_BASE(ENG_NETWORK_INTERNAL);
enum { INTERNAL_RETRY, INTERNAL_FALLBACK, INTERNAL_AP_OFF, INTERNAL_AP_STOP, INTERNAL_RECONFIGURE };

#define RETRY_MAX_S 30
#define AP_IP "192.168.4.1"

/* ---- settings ---------------------------------------------------------- */

static bool wpa_password_or_empty(const char *v)
{
    const size_t len = strlen(v);
    return len == 0 || len >= 8;
}

static const char *const ap_modes[] = {"fallback", "always", NULL};

static const eng_setting_def_t settings[] = {
    {
        .key = "ssid", .label = "Wi-Fi network (SSID)",
        .help = "Network to join. Leave empty to use only the setup access point.",
        .type = ENG_SETTING_TYPE_STRING, .def_str = "", .min = 0, .max = 32,
    },
    {
        .key = "password", .label = "Wi-Fi password",
        .help = "Empty for open networks, otherwise 8-64 characters.",
        .type = ENG_SETTING_TYPE_STRING, .flags = ENG_SETTING_F_SECRET, .def_str = "",
        .min = 0, .max = 64, .validate = wpa_password_or_empty,
    },
    {
        .key = "ap_mode", .label = "Setup access point",
        .help = "fallback: only while no Wi-Fi connection exists. always: keep it on.",
        .type = ENG_SETTING_TYPE_ENUM, .def_str = "fallback", .options = ap_modes,
        .flags = ENG_SETTING_F_ADVANCED,
    },
    {
        .key = "ap_password", .label = "Access point password",
        .help = "8-63 characters. Without one, the firmware default is used; if the "
                "firmware has none, a random password is generated. The password in "
                "use is printed on the serial console when the access point starts.",
        .type = ENG_SETTING_TYPE_STRING, .flags = ENG_SETTING_F_SECRET | ENG_SETTING_F_ADVANCED,
        .def_str = CONFIG_ENG_NETWORK_AP_PASSWORD, .min = 0, .max = 63,
        .validate = wpa_password_or_empty,
    },
    {
        /* Fallback when neither the user nor the firmware set a password.
         * Kept separate so that a password added to sdkconfig later wins. */
        .key = "ap_pass_gen", .label = "Generated access point password",
        .type = ENG_SETTING_TYPE_STRING, .flags = ENG_SETTING_F_SECRET | ENG_SETTING_F_HIDDEN,
        .def_str = "", .min = 0, .max = 63, .validate = wpa_password_or_empty,
    },
    {
        .key = "sntp", .label = "Time server",
        .help = "NTP server for the system clock. Leave empty to disable time synchronization.",
        .type = ENG_SETTING_TYPE_STRING, .flags = ENG_SETTING_F_ADVANCED,
        .def_str = CONFIG_ENG_NETWORK_SNTP_SERVER, .min = 0, .max = 64,
    },
};

/* ---- state -------------------------------------------------------------- */

static portMUX_TYPE status_lock = portMUX_INITIALIZER_UNLOCKED;
static eng_network_status_t status; /* guarded by status_lock */
static esp_netif_t *sta_netif;
static esp_netif_t *ap_netif;
static esp_timer_handle_t retry_timer, fallback_timer, ap_off_timer, ap_stop_timer, reconfigure_timer;
static uint32_t retry_delay_s = 1;
static bool sntp_initialized;
static bool sntp_started;
static bool always_ap;

static void update_status(void (*fn)(eng_network_status_t *s, const void *arg), const void *arg)
{
    taskENTER_CRITICAL(&status_lock);
    fn(&status, arg);
    taskEXIT_CRITICAL(&status_lock);
}

static void set_connected(eng_network_status_t *s, const void *arg)
{
    const esp_netif_ip_info_t *ip = arg;
    s->connected = ip != NULL;
    if (ip) {
        snprintf(s->ip, sizeof(s->ip), IPSTR, IP2STR(&ip->ip));
    } else {
        s->ip[0] = '\0';
    }
}

static void set_ap(eng_network_status_t *s, const void *arg)
{
    s->ap_active = *(const bool *)arg;
}

/* A new attempt with new credentials: earlier failures no longer count. */
static void set_new_attempt(eng_network_status_t *s, const void *arg)
{
    (void)arg;
    s->attempt += 1;
    s->fail = ENG_NETWORK_FAIL_NONE;
    s->failures = 0;
}

static void set_failure(eng_network_status_t *s, const void *arg)
{
    s->fail = *(const eng_network_fail_t *)arg;
    if (s->failures < UINT8_MAX) {
        s->failures += 1;
    }
}

static void set_time(eng_network_status_t *s, const void *arg)
{
    (void)arg;
    s->time_synced = true;
}

void eng_network_get_status(eng_network_status_t *out)
{
    if (out == NULL) {
        return;
    }
    taskENTER_CRITICAL(&status_lock);
    *out = status;
    taskEXIT_CRITICAL(&status_lock);
    out->connecting = out->configured && !out->connected;
    out->rssi = 0;
    if (out->connected) {
        wifi_ap_record_t info;
        if (esp_wifi_sta_get_ap_info(&info) == ESP_OK) {
            out->rssi = info.rssi;
        }
    }
}

static bool is_connected(void)
{
    taskENTER_CRITICAL(&status_lock);
    const bool c = status.connected;
    taskEXIT_CRITICAL(&status_lock);
    return c;
}

static bool is_ap_active(void)
{
    taskENTER_CRITICAL(&status_lock);
    const bool a = status.ap_active;
    taskEXIT_CRITICAL(&status_lock);
    return a;
}

/* ---- helpers ------------------------------------------------------------ */

static void make_hostname(char *out, size_t len)
{
    char name[33];
    eng_device_name(name, sizeof(name));
    size_t n = 0;
    bool dash = false;
    for (const char *c = name; *c && n + 1 < len; ++c) {
        if (isalnum((unsigned char)*c)) {
            out[n++] = (char)tolower((unsigned char)*c);
            dash = false;
        } else if (!dash && n > 0) {
            out[n++] = '-';
            dash = true;
        }
    }
    while (n > 0 && out[n - 1] == '-') {
        --n;
    }
    out[n] = '\0';
    if (n == 0) {
        strlcpy(out, "esp32-engine", len);
    }
}

static void make_ap_ssid(char out[33])
{
    char name[28]; /* 27 characters leave room for "-XXXX" */
    char id[13];
    eng_device_name(name, sizeof(name)); /* truncation is fine here */
    eng_device_id(id);
    snprintf(out, 33, "%s-%.4s", name, id + 8);
}

/* Password in use: set by the user, else the sdkconfig default
 * (both via the ap_password setting), else a generated one. */
static void effective_ap_password(char *out, size_t len)
{
    eng_settings_get_str(MODULE, "ap_password", out, len);
    if (out[0] != '\0') {
        return;
    }
    eng_settings_get_str(MODULE, "ap_pass_gen", out, len);
    if (out[0] != '\0') {
        return;
    }
    static const char alphabet[] = "abcdefghjkmnpqrstuvwxyzACDEFGHJKLMNPQRSTUVWXYZ23456789";
    char generated[11];
    for (size_t i = 0; i < sizeof(generated) - 1; ++i) {
        generated[i] = alphabet[esp_random() % (sizeof(alphabet) - 1)];
    }
    generated[sizeof(generated) - 1] = '\0';
    if (eng_settings_set_str(MODULE, "ap_pass_gen", generated) == ESP_OK) {
        ESP_LOGI(TAG, "No access point password configured; generated one");
    }
    strlcpy(out, generated, len);
}

/* Groups the disconnect reasons a user can act on. */
static eng_network_fail_t fail_from_reason(uint8_t reason)
{
    switch (reason) {
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_MIC_FAILURE:
        return ENG_NETWORK_FAIL_WRONG_PASSWORD;
    case WIFI_REASON_NO_AP_FOUND:
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
    case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
        return ENG_NETWORK_FAIL_NOT_FOUND;
    default:
        return ENG_NETWORK_FAIL_OTHER;
    }
}

static void post_internal(void *arg)
{
    esp_event_post(ENG_NETWORK_INTERNAL, (int32_t)(intptr_t)arg, NULL, 0, 0);
}

static void restart_timer_ms(esp_timer_handle_t timer, uint32_t ms)
{
    esp_timer_stop(timer);
    esp_timer_start_once(timer, (uint64_t)ms * 1000ULL);
}

static void restart_timer(esp_timer_handle_t timer, uint32_t seconds)
{
    esp_timer_stop(timer);
    esp_timer_start_once(timer, (uint64_t)seconds * 1000000ULL);
}

/* ---- Wi-Fi configuration --------------------------------------------- */

/* Wi-Fi uses no GPIO, so the station also runs in the maker mode before the
 * hardware configuration is active: the user must be able to set up the
 * network and see the address of the device first. */
static bool station_configured(void)
{
    char ssid[33];
    eng_settings_get_str(MODULE, "ssid", ssid, sizeof(ssid));
    return ssid[0] != '\0';
}

static esp_err_t apply_ap_config(void)
{
    wifi_config_t ap = {0};
    char ssid[33];
    make_ap_ssid(ssid);
    strlcpy((char *)ap.ap.ssid, ssid, sizeof(ap.ap.ssid));
    ap.ap.ssid_len = (uint8_t)strlen(ssid);
    effective_ap_password((char *)ap.ap.password, sizeof(ap.ap.password));
    ap.ap.channel = CONFIG_ENG_NETWORK_AP_CHANNEL;
    ap.ap.max_connection = 4;
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
    ap.ap.pmf_cfg.capable = true; /* as in ota-suite; better client compatibility */
    ap.ap.pmf_cfg.required = false;
    taskENTER_CRITICAL(&status_lock);
    strlcpy(status.ap_ssid, ssid, sizeof(status.ap_ssid));
    strlcpy(status.ap_ip, AP_IP, sizeof(status.ap_ip));
    taskEXIT_CRITICAL(&status_lock);
    return esp_wifi_set_config(WIFI_IF_AP, &ap);
}

static esp_err_t apply_sta_config(void)
{
    wifi_config_t sta = {0};
    eng_settings_get_str(MODULE, "ssid", (char *)sta.sta.ssid, sizeof(sta.sta.ssid));
    eng_settings_get_str(MODULE, "password", (char *)sta.sta.password, sizeof(sta.sta.password));
    sta.sta.threshold.authmode = sta.sta.password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    sta.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    sta.sta.pmf_cfg.capable = true;
    taskENTER_CRITICAL(&status_lock);
    strlcpy(status.ssid, (const char *)sta.sta.ssid, sizeof(status.ssid));
    status.configured = sta.sta.ssid[0] != '\0';
    taskEXIT_CRITICAL(&status_lock);
    return esp_wifi_set_config(WIFI_IF_STA, &sta);
}

/* Sets the Wi-Fi mode from `configured` and `ap_wanted`. The station
 * configuration is only rewritten when `update_sta` is true, so switching the
 * access point on or off does not interrupt an existing connection.
 *
 * While the setup access point runs, the mode is always APSTA (as in v2), and
 * the mode and the access point configuration are only set when they change:
 * esp_wifi_set_mode() or esp_wifi_set_config(WIFI_IF_AP) on a running access
 * point restarts it, and the phone that has just saved the credentials loses
 * the setup Wi-Fi before it can see the new address. */
static esp_err_t apply_mode(bool configured, bool ap_wanted, bool update_sta)
{
    static bool ap_config_set;
    const wifi_mode_t mode = (ap_wanted || !configured) ? WIFI_MODE_APSTA : WIFI_MODE_STA;
    wifi_mode_t current = WIFI_MODE_NULL;
    esp_err_t err = ESP_OK;
    if (esp_wifi_get_mode(&current) != ESP_OK || current != mode) {
        err = esp_wifi_set_mode(mode);
        if (err != ESP_OK) {
            return err;
        }
    }
    if (mode == WIFI_MODE_STA) {
        ap_config_set = false;
    } else if (!ap_config_set) {
        err = apply_ap_config();
        if (err != ESP_OK) {
            return err;
        }
        ap_config_set = true;
    }
    if (configured && update_sta) {
        err = apply_sta_config();
    } else if (!configured) {
        taskENTER_CRITICAL(&status_lock);
        status.configured = false;
        status.ssid[0] = '\0';
        taskEXIT_CRITICAL(&status_lock);
    }
    return err;
}

static void connect_now(void)
{
    const esp_err_t err = esp_wifi_connect();
    if (err != ESP_OK) {
        ESP_LOGD(TAG, "Connect request ignored: %s", esp_err_to_name(err));
    }
}

static void reconfigure_station(void)
{
    const bool configured = station_configured();
    esp_timer_stop(retry_timer);
    esp_timer_stop(ap_off_timer);
    retry_delay_s = 1;
    if (is_connected()) {
        /* Not connected from now on: a setup page must not take the old
         * address for the result of the new attempt. */
        update_status(set_connected, NULL);
        esp_event_post(ENG_NETWORK_EVENT, ENG_NETWORK_EVENT_DISCONNECTED, NULL, 0, 0);
    }
    /* Always, as in v2: this also stops a running connection attempt.
     * Without it esp_wifi_set_config() fails with "sta is connecting". */
    esp_wifi_disconnect();
    const esp_err_t err = apply_mode(configured, !configured || always_ap || is_ap_active(), true);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Cannot apply Wi-Fi settings: %s", esp_err_to_name(err));
        return;
    }
    if (configured) {
        update_status(set_new_attempt, NULL);
        ESP_LOGI(TAG, "Connecting to '%s'", status.ssid);
        connect_now();
        if (!always_ap) {
            restart_timer(fallback_timer, CONFIG_ENG_NETWORK_FALLBACK_DELAY_S);
        }
    }
}

static void sntp_setup(void)
{
    char server[65];
    eng_settings_get_str(MODULE, "sntp", server, sizeof(server));
    if (sntp_initialized) {
        esp_netif_sntp_deinit();
        sntp_initialized = false;
        sntp_started = false;
    }
    if (server[0] == '\0') {
        return;
    }
    static char server_copy[65]; /* SNTP keeps the pointer */
    strlcpy(server_copy, server, sizeof(server_copy));
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(server_copy);
    cfg.start = false;
    cfg.sync_cb = NULL;
    const esp_err_t err = esp_netif_sntp_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "SNTP unavailable: %s", esp_err_to_name(err));
        return;
    }
    sntp_initialized = true;
    if (is_connected()) {
        sntp_started = esp_netif_sntp_start() == ESP_OK;
    }
}

static void time_sync_poll(void *arg);
static esp_timer_handle_t time_timer;

/* ---- event handling ----------------------------------------------------- */

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT) {
        if (id == WIFI_EVENT_STA_START) {
            if (station_configured()) {
                connect_now();
            }
        } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
            const bool was_connected = is_connected();
            update_status(set_connected, NULL);
            const wifi_event_sta_disconnected_t *d = data;
            /* ASSOC_LEAVE is our own esp_wifi_disconnect() in
             * reconfigure_station(): not a failure, and the new attempt is
             * already running, so no retry either. */
            const bool own_leave = !was_connected && d != NULL && d->reason == WIFI_REASON_ASSOC_LEAVE;
            if (!was_connected && d != NULL && !own_leave) {
                const eng_network_fail_t fail = fail_from_reason(d->reason);
                update_status(set_failure, &fail);
                ESP_LOGD(TAG, "Connection attempt failed, reason %u", d->reason);
            }
            if (was_connected) {
                ESP_LOGW(TAG, "Wi-Fi connection lost");
                esp_event_post(ENG_NETWORK_EVENT, ENG_NETWORK_EVENT_DISCONNECTED, NULL, 0, 0);
                if (!always_ap && !is_ap_active()) {
                    restart_timer(fallback_timer, CONFIG_ENG_NETWORK_FALLBACK_DELAY_S);
                }
            }
            if (station_configured() && !own_leave) {
                restart_timer(retry_timer, retry_delay_s);
                retry_delay_s = retry_delay_s * 2 > RETRY_MAX_S ? RETRY_MAX_S : retry_delay_s * 2;
            }
        } else if (id == WIFI_EVENT_AP_START) {
            const bool on = true;
            update_status(set_ap, &on);
            /* The serial console needs physical access, so showing the
             * password here is how a user recovers a forgotten one. */
            char pass[64];
            effective_ap_password(pass, sizeof(pass));
            ESP_LOGW(TAG, "Setup access point '%s' active at http://" AP_IP ", Wi-Fi password: %s",
                     status.ap_ssid, pass);
            memset(pass, 0, sizeof(pass));
            esp_event_post(ENG_NETWORK_EVENT, ENG_NETWORK_EVENT_AP_STARTED, NULL, 0, 0);
        } else if (id == WIFI_EVENT_AP_STOP) {
            const bool off = false;
            update_status(set_ap, &off);
            ESP_LOGI(TAG, "Setup access point off");
            esp_event_post(ENG_NETWORK_EVENT, ENG_NETWORK_EVENT_AP_STOPPED, NULL, 0, 0);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *got = data;
        update_status(set_connected, &got->ip_info);
        retry_delay_s = 1;
        esp_timer_stop(fallback_timer);
        ESP_LOGI(TAG, "Connected, IP " IPSTR, IP2STR(&got->ip_info.ip));
        esp_event_post(ENG_NETWORK_EVENT, ENG_NETWORK_EVENT_CONNECTED, NULL, 0, 0);
        if (sntp_initialized && !sntp_started) {
            sntp_started = esp_netif_sntp_start() == ESP_OK;
        }
        if (is_ap_active() && !always_ap) {
            restart_timer(ap_off_timer, CONFIG_ENG_NETWORK_AP_KEEP_S);
        }
    } else if (base == ENG_NETWORK_INTERNAL) {
        if (id == INTERNAL_RETRY) {
            if (station_configured() && !is_connected()) {
                connect_now();
            }
        } else if (id == INTERNAL_FALLBACK) {
            if (!is_connected() && !is_ap_active()) {
                ESP_LOGW(TAG, "No Wi-Fi connection; switching setup access point on");
                if (apply_mode(true, true, false) != ESP_OK) {
                    ESP_LOGE(TAG, "Cannot switch setup access point on");
                }
            }
        } else if (id == INTERNAL_AP_OFF) {
            wifi_sta_list_t clients;
            if (esp_wifi_ap_get_sta_list(&clients) == ESP_OK && clients.num > 0) {
                restart_timer(ap_off_timer, 60); /* someone is still using it */
            } else if (is_connected() && !always_ap) {
                apply_mode(true, false, false);
            }
        } else if (id == INTERNAL_RECONFIGURE) {
            reconfigure_station();
        } else if (id == INTERNAL_AP_STOP) {
            if (is_connected() && !always_ap && is_ap_active()) {
                esp_timer_stop(ap_off_timer);
                ESP_LOGI(TAG, "Setup access point switched off by the user");
                apply_mode(true, false, false);
            }
        }
    } else if (base == ENG_EVENT && id == ENG_EVENT_SETTING_CHANGED) {
        const eng_event_setting_t *changed = data;
        if (strcmp(changed->module, MODULE) == 0) {
            if (strcmp(changed->key, "ssid") == 0 || strcmp(changed->key, "password") == 0) {
                /* SSID and password arrive as two changes; one attempt for both. */
                restart_timer_ms(reconfigure_timer, 300);
            } else if (strcmp(changed->key, "ap_password") == 0) {
                if (is_ap_active() && apply_ap_config() != ESP_OK) {
                    ESP_LOGE(TAG, "Cannot apply access point password");
                }
            } else if (strcmp(changed->key, "ap_mode") == 0) {
                char mode[16];
                eng_settings_get_str(MODULE, "ap_mode", mode, sizeof(mode));
                always_ap = strcmp(mode, "always") == 0;
                const bool configured = station_configured();
                apply_mode(configured, !configured || always_ap || !is_connected(), false);
            } else if (strcmp(changed->key, "sntp") == 0) {
                sntp_setup();
            }
        } else if (strcmp(changed->module, "system") == 0 && strcmp(changed->key, "name") == 0) {
            char host[33];
            make_hostname(host, sizeof(host));
            esp_netif_set_hostname(sta_netif, host);
            char ap_ssid[33];
            make_ap_ssid(ap_ssid);
            taskENTER_CRITICAL(&status_lock);
            strlcpy(status.hostname, host, sizeof(status.hostname));
            strlcpy(status.ap_ssid, ap_ssid, sizeof(status.ap_ssid));
            taskEXIT_CRITICAL(&status_lock);
            if (is_ap_active()) {
                apply_ap_config();
            }
        }
    }
}

static void time_sync_poll(void *arg)
{
    (void)arg;
    /* Polling avoids running code in the SNTP task. */
    if (sntp_started && esp_netif_sntp_sync_wait(0) == ESP_OK) {
        if (!status.time_synced) {
            update_status(set_time, NULL);
            int64_t now = (int64_t)time(NULL);
            ESP_LOGI(TAG, "Time synchronized");
            /* Announce the time so that other modules (RTC chip) can take it over. */
            eng_time_set(now, "ntp");
            esp_event_post(ENG_NETWORK_EVENT, ENG_NETWORK_EVENT_TIME_SYNCED, &now, sizeof(now), 0);
        }
    }
}

esp_err_t eng_network_stop_setup_ap(void)
{
    if (ap_stop_timer == NULL || always_ap || !is_connected()) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_timer_stop(ap_stop_timer);
    return esp_timer_start_once(ap_stop_timer, 1500 * 1000ULL);
}

/* ---- module ----------------------------------------------------------- */

static esp_err_t network_init(void)
{
    return eng_settings_register(MODULE, settings, ENG_ARRAY_SIZE(settings));
}

static esp_err_t create_timer(esp_timer_cb_t cb, void *arg, const char *name, esp_timer_handle_t *out)
{
    const esp_timer_create_args_t args = {.callback = cb, .arg = arg, .name = name};
    return esp_timer_create(&args, out);
}

static esp_err_t network_start(void)
{
    esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }
    sta_netif = esp_netif_create_default_wifi_sta();
    ap_netif = esp_netif_create_default_wifi_ap();
    if (sta_netif == NULL || ap_netif == NULL) {
        return ESP_FAIL;
    }
    char host[33];
    make_hostname(host, sizeof(host));
    esp_netif_set_hostname(sta_netif, host);
    strlcpy(status.hostname, host, sizeof(status.hostname));
    /* Known before the access point runs, so pages can name it. */
    make_ap_ssid(status.ap_ssid);
    strlcpy(status.ap_ip, AP_IP, sizeof(status.ap_ip));

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&init);
    if (err != ESP_OK) {
        return err;
    }
    /* The settings service is the only place credentials are stored. */
    err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (err != ESP_OK) {
        return err;
    }

    if ((err = create_timer(post_internal, (void *)(intptr_t)INTERNAL_RETRY, "net_retry", &retry_timer)) != ESP_OK ||
        (err = create_timer(post_internal, (void *)(intptr_t)INTERNAL_FALLBACK, "net_fallback", &fallback_timer)) != ESP_OK ||
        (err = create_timer(post_internal, (void *)(intptr_t)INTERNAL_AP_OFF, "net_ap_off", &ap_off_timer)) != ESP_OK ||
        (err = create_timer(post_internal, (void *)(intptr_t)INTERNAL_AP_STOP, "net_ap_stop", &ap_stop_timer)) != ESP_OK ||
        (err = create_timer(post_internal, (void *)(intptr_t)INTERNAL_RECONFIGURE, "net_reconf", &reconfigure_timer)) != ESP_OK ||
        (err = create_timer(time_sync_poll, NULL, "net_time", &time_timer)) != ESP_OK) {
        return err;
    }

    if ((err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL)) != ESP_OK ||
        (err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL)) != ESP_OK ||
        (err = esp_event_handler_register(ENG_NETWORK_INTERNAL, ESP_EVENT_ANY_ID, on_event, NULL)) != ESP_OK ||
        (err = esp_event_handler_register(ENG_EVENT, ENG_EVENT_SETTING_CHANGED, on_event, NULL)) != ESP_OK) {
        return err;
    }

    char mode[16];
    eng_settings_get_str(MODULE, "ap_mode", mode, sizeof(mode));
    always_ap = strcmp(mode, "always") == 0;
    const bool configured = station_configured();

    err = apply_mode(configured, !configured || always_ap, true);
    if (err != ESP_OK) {
        return err;
    }
    err = esp_wifi_start();
    if (err != ESP_OK) {
        return err;
    }
    if (configured && !always_ap) {
        restart_timer(fallback_timer, CONFIG_ENG_NETWORK_FALLBACK_DELAY_S);
    }
    if (!configured) {
        ESP_LOGI(TAG, "No Wi-Fi network configured; use the setup access point");
    }
    sntp_setup();
    esp_timer_start_periodic(time_timer, 2 * 1000000ULL);
    return ESP_OK;
}

static void network_describe(eng_status_t *st)
{
    eng_network_status_t s;
    eng_network_get_status(&s);
    /* Words and values in separate items so the web interface can translate them. */
    if (s.configured) {
        eng_status_add(st, "Wi-Fi", "%s", s.connected ? "connected" : "not connected");
        eng_status_add(st, "Wi-Fi network", "%s", s.ssid);
    } else {
        eng_status_add(st, "Wi-Fi", "not configured");
    }
    if (s.connected) {
        eng_status_add(st, "IP address", "%s", s.ip);
        eng_status_add(st, "Signal", "%d dBm", s.rssi);
    }
    eng_status_add(st, "Host name", "%s", s.hostname);
    eng_status_add(st, "Setup access point", "%s", s.ap_active ? "on" : "off");
    if (s.ap_active) {
        eng_status_add(st, "Access point name", "%s", s.ap_ssid);
        eng_status_add(st, "Access point address", "%s", s.ap_ip);
    }
    eng_status_add(st, "Time", "%s", s.time_synced ? "synchronized" : "not synchronized");
}

static eng_module_t network_module = {
    .name = "network",
    .title = "Network",
    .init = network_init,
    .start = network_start,
    .describe = network_describe,
    .can_disable = false,
};
ENG_MODULE_REGISTER(network_module);
