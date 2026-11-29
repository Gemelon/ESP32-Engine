/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_setting_types.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static bool valid_name(const char *name)
{
    if (name == NULL || name[0] == '\0' || strlen(name) > ENG_NAME_MAX) {
        return false;
    }
    for (const char *c = name; *c; ++c) {
        const bool ok = (*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_';
        if (!ok) {
            return false;
        }
    }
    return true;
}

bool eng_setting_def_valid(const eng_setting_def_t *def)
{
    if (def == NULL || !valid_name(def->key) || def->label == NULL) {
        return false;
    }
    switch (def->type) {
    case ENG_SETTING_TYPE_BOOL:
        return def->def_int == 0 || def->def_int == 1;
    case ENG_SETTING_TYPE_INT:
        return def->min <= def->max && def->def_int >= def->min && def->def_int <= def->max;
    case ENG_SETTING_TYPE_STRING:
        if (def->min < 0 || def->max < def->min || def->max > ENG_SETTING_STRING_LIMIT) {
            return false;
        }
        return eng_setting_str_valid(def, def->def_str ? def->def_str : "");
    case ENG_SETTING_TYPE_ENUM:
        if (def->options == NULL || def->options[0] == NULL) {
            return false;
        }
        return eng_setting_str_valid(def, def->def_str ? def->def_str : "");
    }
    return false;
}

bool eng_setting_int_valid(const eng_setting_def_t *def, int32_t value)
{
    if (def == NULL) {
        return false;
    }
    if (def->type == ENG_SETTING_TYPE_BOOL) {
        return value == 0 || value == 1;
    }
    if (def->type == ENG_SETTING_TYPE_INT) {
        return value >= def->min && value <= def->max;
    }
    return false;
}

static bool printable_utf8_text(const char *value)
{
    for (const unsigned char *c = (const unsigned char *)value; *c; ++c) {
        if (*c < 0x20 || *c == 0x7f) {
            return false; /* control characters are never valid setting text */
        }
    }
    return true;
}

bool eng_setting_str_valid(const eng_setting_def_t *def, const char *value)
{
    if (def == NULL || value == NULL || !printable_utf8_text(value)) {
        return false;
    }
    const size_t len = strlen(value);
    if (def->type == ENG_SETTING_TYPE_STRING) {
        if (len < (size_t)def->min || len > (size_t)def->max) {
            return false;
        }
    } else if (def->type == ENG_SETTING_TYPE_ENUM) {
        bool found = false;
        for (const char *const *opt = def->options; opt && *opt; ++opt) {
            if (strcmp(*opt, value) == 0) {
                found = true;
                break;
            }
        }
        if (!found) {
            return false;
        }
    } else {
        return false;
    }
    return def->validate == NULL || def->validate(value);
}

bool eng_setting_parse_int(const eng_setting_def_t *def, const char *text, int32_t *value)
{
    if (def == NULL || text == NULL || value == NULL) {
        return false;
    }
    int32_t parsed;
    if (def->type == ENG_SETTING_TYPE_BOOL) {
        if (strcmp(text, "1") == 0 || strcasecmp(text, "true") == 0 || strcasecmp(text, "on") == 0) {
            parsed = 1;
        } else if (strcmp(text, "0") == 0 || strcasecmp(text, "false") == 0 ||
                   strcasecmp(text, "off") == 0) {
            parsed = 0;
        } else {
            return false;
        }
    } else if (def->type == ENG_SETTING_TYPE_INT) {
        if (text[0] == '\0') {
            return false;
        }
        char *end = NULL;
        errno = 0;
        const long long v = strtoll(text, &end, 10);
        if (errno != 0 || end == text || *end != '\0' || v < INT32_MIN || v > INT32_MAX) {
            return false;
        }
        parsed = (int32_t)v;
    } else {
        return false;
    }
    if (!eng_setting_int_valid(def, parsed)) {
        return false;
    }
    *value = parsed;
    return true;
}
