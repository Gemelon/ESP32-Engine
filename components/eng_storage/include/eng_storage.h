/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * ESP32 Engine storage module: internal flash file system (LittleFS) and an
 * optional SD card (FAT, SDMMC or SPI), with a common lock and a resource
 * lookup "SD card first, then internal flash".
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_event.h"
#include "freertos/FreeRTOS.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ENG_STORAGE_FLASH = 0, /**< internal flash, LittleFS */
    ENG_STORAGE_SD = 1,    /**< SD card, FAT */
    ENG_STORAGE_MEDIUM_COUNT,
} eng_storage_medium_t;

typedef struct {
    bool configured;     /**< enabled in sdkconfig and hardware/partition present */
    bool present;        /**< SD: card detected (always true for flash when configured) */
    bool mounted;        /**< file system usable */
    bool needs_format;   /**< card/partition found but no readable file system */
    bool size_known;     /**< total/used are valid */
    uint64_t total_bytes;
    uint64_t used_bytes;
    char message[96];    /**< English state description */
} eng_storage_info_t;

ESP_EVENT_DECLARE_BASE(ENG_STORAGE_EVENT);

typedef enum {
    /** A medium was mounted. Payload: eng_storage_medium_t. */
    ENG_STORAGE_EVENT_MOUNTED,
    /** A medium was unmounted (card removed, I/O error). Payload: eng_storage_medium_t. */
    ENG_STORAGE_EVENT_UNMOUNTED,
    /** A medium was formatted. Payload: eng_storage_medium_t. */
    ENG_STORAGE_EVENT_FORMATTED,
} eng_storage_event_id_t;

/** "flash" or "sd". */
const char *eng_storage_medium_name(eng_storage_medium_t medium);
/** Parses "flash"/"sd". */
bool eng_storage_medium_from_name(const char *name, eng_storage_medium_t *medium);

/** Mount point of a medium ("/flash", "/sd"), also when not mounted. */
const char *eng_storage_root(eng_storage_medium_t medium);

/** Copies the current state. Never blocks on I/O. */
void eng_storage_get_info(eng_storage_medium_t medium, eng_storage_info_t *info);
/** True when the medium is mounted. */
bool eng_storage_is_mounted(eng_storage_medium_t medium);

/**
 * Locks a medium for file access. Succeeds only while it is mounted.
 * Close all files before eng_storage_release(); unmounting (card removal,
 * format) waits for the lock. Recursive for the calling task.
 */
esp_err_t eng_storage_acquire(eng_storage_medium_t medium, TickType_t timeout);
void eng_storage_release(eng_storage_medium_t medium);

/**
 * Tells the lock watchdog that the holder of `medium` is still making
 * progress (e.g. from a SQLite progress handler during a long query).
 * Only the restart is postponed; long holds are still logged. Cheap; does
 * nothing when the calling task does not hold the medium.
 */
void eng_storage_keepalive(eng_storage_medium_t medium);

/**
 * Builds the absolute path for `rel` on `medium` after validating it
 * (no "..", no control characters). `rel` may be "" for the root.
 */
esp_err_t eng_storage_path(eng_storage_medium_t medium, const char *rel, char *out, size_t len);

/**
 * Finds a resource file: first on the SD card, then in internal flash.
 * Writes the absolute path and, optionally, the medium. Returns
 * ESP_ERR_NOT_FOUND when neither has it; callers then use their built-in
 * fallback. Acquire the medium before opening the returned path.
 */
esp_err_t eng_storage_find(const char *rel, char *out, size_t len, eng_storage_medium_t *found);

/** Tells the module that files changed so the free space is updated. */
void eng_storage_notify_changed(eng_storage_medium_t medium);

/** True when formatting is enabled in sdkconfig (CONFIG_ENG_STORAGE_FORMAT). */
bool eng_storage_format_allowed(void);
/**
 * Formats a medium (all data is lost). Returns ESP_ERR_NOT_SUPPORTED when
 * formatting is disabled in sdkconfig. Blocks until done.
 */
esp_err_t eng_storage_format(eng_storage_medium_t medium);

#ifdef __cplusplus
}
#endif
