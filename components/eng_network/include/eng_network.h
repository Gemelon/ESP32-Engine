/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * ESP32 Engine network module: Wi-Fi station, setup access point and SNTP.
 * Settings (module "network"): ssid, password, ap_mode, ap_password, sntp.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_event.h"

#ifdef __cplusplus
extern "C" {
#endif

ESP_EVENT_DECLARE_BASE(ENG_NETWORK_EVENT);

/* eng_status_led uses these values without including this header: only append. */

typedef enum {
    /** Station got an IP address. No payload. */
    ENG_NETWORK_EVENT_CONNECTED,
    /** Station lost its connection. No payload. */
    ENG_NETWORK_EVENT_DISCONNECTED,
    /** Setup access point switched on. No payload. */
    ENG_NETWORK_EVENT_AP_STARTED,
    /** Setup access point switched off. No payload. */
    ENG_NETWORK_EVENT_AP_STOPPED,
    /** System time was synchronized. Payload: int64_t UTC seconds. */
    ENG_NETWORK_EVENT_TIME_SYNCED,
} eng_network_event_id_t;

/** Why the last connection attempt failed. */
typedef enum {
    ENG_NETWORK_FAIL_NONE,           /**< no failure since the last attempt started */
    ENG_NETWORK_FAIL_WRONG_PASSWORD, /**< authentication or handshake failed */
    ENG_NETWORK_FAIL_NOT_FOUND,      /**< network not found (or 5 GHz only, or too weak) */
    ENG_NETWORK_FAIL_OTHER,          /**< any other reason */
} eng_network_fail_t;

typedef struct {
    bool configured;     /**< a station SSID is set */
    bool connected;      /**< station has an IP address */
    bool ap_active;      /**< setup access point is on */
    bool time_synced;    /**< SNTP synchronized at least once */
    int8_t rssi;         /**< station signal, 0 when not connected */
    char ssid[33];
    char ip[16];
    char ap_ssid[33];
    char ap_ip[16];
    char hostname[33];
    /* Connection attempts, for setup pages (added in 0.5.0). */
    bool connecting;          /**< configured, not connected yet, still trying */
    uint32_t attempt;         /**< counts attempts started by new credentials */
    eng_network_fail_t fail;  /**< reason of the last failed try of this attempt */
    uint8_t failures;         /**< failed tries since `attempt` changed (max. 255) */
} eng_network_status_t;

/** Copies the current state. Safe from any task. */
void eng_network_get_status(eng_network_status_t *status);

/**
 * Switches the setup access point off about 1.5 s after the call (time for a
 * web response), even while clients are connected. Used by setup pages once
 * the user has seen the new address. Fails with ESP_ERR_INVALID_STATE when
 * the station is not connected or `ap_mode` is "always".
 */
esp_err_t eng_network_stop_setup_ap(void);

#ifdef __cplusplus
}
#endif
