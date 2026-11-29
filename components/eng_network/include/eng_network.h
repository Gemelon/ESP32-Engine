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
} eng_network_status_t;

/** Copies the current state. Safe from any task. */
void eng_network_get_status(eng_network_status_t *status);

#ifdef __cplusplus
}
#endif
