/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * ESP32 Engine languages. Translations map the English text to the target
 * language ("Save" -> "Speichern"); missing entries stay English. The web
 * interface translates everything it shows this way, including setting
 * labels, module titles and status labels, so modules need no changes.
 *
 * Sources, later ones override earlier ones:
 *   1. built-in catalogs (German ships with the engine, projects add theirs)
 *   2. a language file "languages/<code>.json" from a file source
 *      (eng_i18n_storage: SD card first, then internal memory)
 *
 * Catalog format: a JSON object of strings. "_language" holds the language's
 * own name ("Deutsch"). Placeholders are written {name}.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Longest language code, e.g. "de", "fil", "pt-br", "en-custom". */
#define ENG_I18N_CODE_MAX 15

/**
 * Adds a built-in catalog for `lang`. `json` must stay valid for the
 * program's lifetime (normally embedded with EMBED_TXTFILES). Several
 * catalogs per language are allowed; later ones win. Call from a module's
 * init() that lists "i18n" in its depends.
 */
esp_err_t eng_i18n_add_catalog(const char *lang, const char *json, size_t len);

/** True for codes like "de", "fil", "pt-br", "en-custom". */
bool eng_i18n_code_valid(const char *code);

/** Device default language (setting i18n.language). */
esp_err_t eng_i18n_default_language(char *buf, size_t len);

/* ---- file source (implemented by eng_i18n_storage) ---- */

typedef void (*eng_i18n_lang_cb_t)(const char *code, void *ctx);

typedef struct {
    /** Calls `cb` for every language file found. */
    void (*list)(eng_i18n_lang_cb_t cb, void *ctx);
    /**
     * Reads the file of `code` into a new buffer (free() it). Returns
     * ESP_ERR_NOT_FOUND when there is none, ESP_ERR_INVALID_SIZE when it is
     * larger than `max_len`.
     */
    esp_err_t (*read)(const char *code, size_t max_len, char **out, size_t *out_len);
} eng_i18n_file_source_t;

/** Sets the file source. The descriptor must outlive the program. */
void eng_i18n_set_file_source(const eng_i18n_file_source_t *source);

#ifdef __cplusplus
}
#endif
