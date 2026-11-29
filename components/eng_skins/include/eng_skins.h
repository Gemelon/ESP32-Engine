/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * ESP32 Engine skins: the look of the web interface.
 *
 * A skin is a folder with a theme.css that is loaded after the base
 * stylesheet. It overrides the CSS variables of the base interface (see
 * README) and may add rules, images and fonts, referenced relative to
 * theme.css. An optional manifest.json gives a title and the API version:
 *
 *     {"title": "Ocean", "apiVersion": 1}
 *
 * Sources: built-in skins ("default", "dark", and skins a project adds with
 * eng_skins_add_builtin) and skin folders "skins/<name>/" from a file source
 * (eng_skins_storage: SD card first, then internal memory).
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Skin API version of this firmware (the set of CSS variables). */
#define ENG_SKINS_API_VERSION 1
/** Longest skin name: lowercase letters, digits, '-' and '_'. */
#define ENG_SKINS_NAME_MAX 24

/** True for valid skin names. */
bool eng_skins_name_valid(const char *name);

/**
 * Adds a built-in skin. `css` must stay valid for the program's lifetime
 * (normally embedded with EMBED_TXTFILES). Call from init() of a module that
 * lists "skins" in its depends.
 */
esp_err_t eng_skins_add_builtin(const char *name, const char *title, const char *css, size_t len);

/* ---- file source (implemented by eng_skins_storage) ---- */

typedef void (*eng_skins_name_cb_t)(const char *name, void *ctx);

typedef struct {
    /** Calls `cb` for every skin folder found. */
    void (*list)(eng_skins_name_cb_t cb, void *ctx);
    /**
     * Opens file `rel` (already validated, e.g. "theme.css", "img/logo.png")
     * of skin `name`. Returns NULL when it does not exist. The handle may hold
     * a storage lock until close().
     */
    void *(*open)(const char *name, const char *rel, size_t *size);
    /** Reads up to `len` bytes; returns the count, 0 at the end, -1 on error. */
    int (*read)(void *handle, char *buf, size_t len);
    void (*close)(void *handle);
} eng_skins_file_source_t;

/** Sets the file source. The descriptor must outlive the program. */
void eng_skins_set_file_source(const eng_skins_file_source_t *source);

#ifdef __cplusplus
}
#endif
