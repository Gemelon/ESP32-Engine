/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "eng_core.h"
#include "eng_storage.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define ENG_STORAGE_MODULE "storage"

typedef struct {
    SemaphoreHandle_t lock;      /* recursive; held during file access */
    eng_storage_info_t info;     /* guarded by storage_mux */
    volatile bool usage_dirty;   /* free space must be recomputed */
    /* Lock watchdog: set by eng_storage_acquire()/release() of the holder. */
    uint32_t hold_depth;                 /* only changed by the holding task */
    volatile TickType_t held_since;      /* 0 = not held via eng_storage_acquire */
    TaskHandle_t volatile holder;
    volatile TickType_t last_progress;   /* eng_storage_keepalive() */
    TickType_t last_hold_warning;
} storage_medium_t;

extern storage_medium_t storage_media[ENG_STORAGE_MEDIUM_COUNT];
extern portMUX_TYPE storage_mux;

/* Thread-safe state updates (eng_storage.c). */
void storage_set_state(eng_storage_medium_t m, bool configured, bool present, bool mounted,
                       bool needs_format, const char *message);
void storage_set_usage(eng_storage_medium_t m, bool known, uint64_t total, uint64_t used);
void storage_post(eng_storage_event_id_t id, eng_storage_medium_t m);

/* SD card (eng_storage_sd.c). All run in the storage task unless noted. */
esp_err_t storage_sd_register_settings(void); /* module init */
void storage_sd_pins(eng_pins_t *pins);         /* maker mode check */
esp_err_t storage_sd_init(void);
void storage_sd_poll(void);
void storage_sd_refresh_usage(void);
/* Called from any task; takes the SD lock itself. */
esp_err_t storage_sd_format(void);
