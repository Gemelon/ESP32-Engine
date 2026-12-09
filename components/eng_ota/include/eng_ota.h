/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * eng_ota: firmware updates.
 *
 * - Checks an update server for a newer firmware (update file <project>.json),
 *   automatically or on request. A check never installs anything.
 * - Installs an update only on request, from the server or from any other
 *   source through the write API (browser upload, SD card, ...).
 * - Installs only firmware of the same update generation; a newer firmware
 *   of a later generation is announced for a complete installation over USB.
 * - Confirms a new firmware once the system is stable (ENG_EVENT_SYSTEM_STABLE);
 *   with bootloader rollback enabled, a firmware that does not get there is
 *   replaced by the previous one at the next start.
 *
 * Only one operation runs at a time. Messages in eng_ota_status_t are
 * English texts that user interfaces translate.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_event.h"

#ifdef __cplusplus
extern "C" {
#endif

/* eng_status_led uses these values without including this header: only append. */
typedef enum {
    ENG_OTA_IDLE,
    ENG_OTA_CHECKING,
    ENG_OTA_DOWNLOADING, /**< installing from the update server */
    ENG_OTA_RECEIVING,   /**< installing through the write API */
    ENG_OTA_RESTARTING,  /**< installed, restart pending */
    ENG_OTA_FAILED,      /**< last operation failed, see message */
} eng_ota_phase_t;

/**
 * Events on ENG_OTA_EVENT (default event loop), for example for a status LED.
 * ENG_OTA_EVENT_PHASE: payload eng_ota_phase_t, posted on every change.
 */
ESP_EVENT_DECLARE_BASE(ENG_OTA_EVENT);

typedef enum {
    ENG_OTA_EVENT_PHASE,
} eng_ota_event_id_t;

typedef struct {
    eng_ota_phase_t phase;
    /** Result of the last operation (English, translated by the UI), may be "". */
    char message[96];
    /** An update server is set. */
    bool configured;
    /** Bootloader rollback is enabled (CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE). */
    bool rollback;
    /** The running firmware is new and not confirmed yet. */
    bool pending_verify;
    /** Version of a firmware that was rejected by a rollback, or "". */
    char rejected_version[32];
    /** Last successful check: seconds since then, -1 = none yet. */
    int32_t last_check_age_s;
    /** A newer firmware is available on the server. */
    bool available;
    char latest_version[32];
    char notes[256];
    uint32_t latest_size;
    /** Progress of an installation in bytes. */
    uint32_t done;
    uint32_t total;
    /** Update generation of the running firmware (ENG_OTA_GENERATION). */
    uint32_t generation;
    /**
     * The server has a newer firmware of a later generation. It cannot be
     * installed by update, only completely over USB (install_url).
     */
    bool usb_only;
    char usb_version[32];
    /** Page for the complete installation from the update file, or "". */
    char install_url[256];
} eng_ota_status_t;

void eng_ota_get_status(eng_ota_status_t *out);

/** Starts a check in the background. ESP_ERR_INVALID_STATE: busy or no server. */
esp_err_t eng_ota_check(void);

/**
 * Starts installing the available update in the background and restarts
 * afterwards. `version` must match the version found by the last check, so
 * a user confirms exactly what is installed.
 */
esp_err_t eng_ota_install(const char *version);

/**
 * Write API for other sources. begin() reserves the update slot; `size` is
 * the image size in bytes (0 if unknown). end(true) checks the image (chip,
 * project, integrity), selects it for the next start and restarts;
 * end(false) discards it. Must be called from one task.
 * Errors: ESP_ERR_INVALID_STATE (busy or not allowed, see message),
 * ESP_ERR_INVALID_SIZE (too large), ESP_ERR_INVALID_ARG (not a fitting
 * firmware, see message).
 */
esp_err_t eng_ota_write_begin(size_t size);
esp_err_t eng_ota_write(const void *data, size_t len);
esp_err_t eng_ota_write_end(bool commit);

/** Size of the update slot in bytes (largest possible firmware). */
size_t eng_ota_slot_size(void);

/**
 * Update generation of the running firmware: ENG_OTA_GENERATION from the
 * project's CMakeLists.txt, 1 by default. Updates are only installed
 * within one generation; see README "Update generations".
 */
uint32_t eng_ota_generation(void);

/**
 * Optional guard: returns NULL when an installation may start now, or an
 * English reason ("A test is running.") that is shown to the user.
 * Called before every installation. Must not block.
 */
typedef const char *(*eng_ota_guard_t)(void);
void eng_ota_set_guard(eng_ota_guard_t guard);

/**
 * Optional health check for a new firmware, called once when the system is
 * stable. Returning false rejects the firmware: with rollback enabled the
 * device restarts into the previous firmware.
 */
typedef bool (*eng_ota_health_check_t)(void);
void eng_ota_set_health_check(eng_ota_health_check_t check);

#ifdef __cplusplus
}
#endif
