/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Platform-independent setting schema types. This header has no ESP-IDF
 * dependencies so that validation logic can be tested on the host.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Maximum length of a module name or setting key (NVS limit). */
#define ENG_NAME_MAX 15

typedef enum {
    ENG_SETTING_TYPE_BOOL,
    ENG_SETTING_TYPE_INT,
    ENG_SETTING_TYPE_STRING,
    /** String restricted to one of `options`. */
    ENG_SETTING_TYPE_ENUM,
} eng_setting_type_t;

/** Never returned to a user interface; only "is set" is reported. */
#define ENG_SETTING_F_SECRET    (1u << 0)
/** Takes effect after a restart. */
#define ENG_SETTING_F_REBOOT    (1u << 1)
/** Shown only when the user asks for advanced settings. */
#define ENG_SETTING_F_ADVANCED  (1u << 2)
/** Never shown in a user interface. */
#define ENG_SETTING_F_HIDDEN    (1u << 3)
/** Shown, but user interfaces must not change it. */
#define ENG_SETTING_F_READ_ONLY (1u << 4)
/**
 * Hardware setting (bus, chip type, baud rate, ...). Changeable only in the
 * maker mode, on the Hardware page; otherwise it always has its default (the
 * board values from sdkconfig). Takes effect after a restart.
 */
#define ENG_SETTING_F_HARDWARE  (1u << 5)
/** Hardware setting that is a GPIO number (-1: not used); checked for conflicts. */
#define ENG_SETTING_F_GPIO      ((1u << 6) | ENG_SETTING_F_HARDWARE)

typedef struct {
    /** Unique within the module, at most ENG_NAME_MAX characters. */
    const char *key;
    /** English label shown in user interfaces. */
    const char *label;
    /** Optional English help text, may be NULL. */
    const char *help;
    eng_setting_type_t type;
    uint32_t flags;
    /** Default for bool (0/1) and int. */
    int32_t def_int;
    /** Default for string and enum. NULL means "". */
    const char *def_str;
    /** Int: value range. String: length range in bytes. */
    int32_t min;
    int32_t max;
    /** Enum: NULL-terminated list of allowed values. */
    const char *const *options;
    /** Optional extra check for strings and enums. Must not block. */
    bool (*validate)(const char *value);
} eng_setting_def_t;

#define ENG_SETTING_BOOL(k, lbl, hlp, def, fl) \
    { .key = (k), .label = (lbl), .help = (hlp), .type = ENG_SETTING_TYPE_BOOL, \
      .flags = (fl), .def_int = (def) ? 1 : 0, .min = 0, .max = 1 }

#define ENG_SETTING_INT(k, lbl, hlp, def, lo, hi, fl) \
    { .key = (k), .label = (lbl), .help = (hlp), .type = ENG_SETTING_TYPE_INT, \
      .flags = (fl), .def_int = (def), .min = (lo), .max = (hi) }

#define ENG_SETTING_STRING(k, lbl, hlp, def, minlen, maxlen, fl) \
    { .key = (k), .label = (lbl), .help = (hlp), .type = ENG_SETTING_TYPE_STRING, \
      .flags = (fl), .def_str = (def), .min = (minlen), .max = (maxlen) }

#define ENG_SETTING_ENUM(k, lbl, hlp, opts, def, fl) \
    { .key = (k), .label = (lbl), .help = (hlp), .type = ENG_SETTING_TYPE_ENUM, \
      .flags = (fl), .def_str = (def), .options = (opts) }

/** GPIO number of a hardware pin, -1 = not used. `def` usually comes from sdkconfig. */
#define ENG_SETTING_GPIO(k, lbl, hlp, def) \
    ENG_SETTING_INT(k, lbl, hlp, def, -1, 63, ENG_SETTING_F_GPIO)

/** Largest string value the settings service stores (bytes, without NUL). */
#define ENG_SETTING_STRING_LIMIT 255

/** Checks the definition itself. Returns false for an unusable schema entry. */
bool eng_setting_def_valid(const eng_setting_def_t *def);
/** Checks an integer (or bool) value against the definition. */
bool eng_setting_int_valid(const eng_setting_def_t *def, int32_t value);
/** Checks a string (or enum) value against the definition. */
bool eng_setting_str_valid(const eng_setting_def_t *def, const char *value);
/** Parses text for bool/int settings: "1/0/true/false/on/off" or a decimal number. */
bool eng_setting_parse_int(const eng_setting_def_t *def, const char *text, int32_t *value);

#ifdef __cplusplus
}
#endif
