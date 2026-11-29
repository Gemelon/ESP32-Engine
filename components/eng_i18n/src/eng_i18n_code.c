/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_i18n.h"

#include <string.h>

bool eng_i18n_code_valid(const char *code)
{
    if (code == NULL) {
        return false;
    }
    const size_t len = strlen(code);
    if (len < 2 || len > ENG_I18N_CODE_MAX || code[0] < 'a' || code[0] > 'z' || code[len - 1] == '-') {
        return false;
    }
    for (size_t i = 0; i < len; ++i) {
        const char c = code[i];
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
        if (!ok || (c == '-' && code[i + 1] == '-')) {
            return false;
        }
    }
    return true;
}
