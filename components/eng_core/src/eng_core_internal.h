/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "eng_core.h"

esp_err_t eng_settings_init(void);

/* eng_hw.c */
esp_err_t eng_hw_init(void);
/** Hardware settings use their defaults (not the maker mode). */
bool eng_hw_use_defaults(void);
