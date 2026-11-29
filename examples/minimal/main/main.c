/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_core.h"
#include "esp_err.h"

void app_main(void)
{
    /* Starts every module selected in main/CMakeLists.txt in dependency order. */
    ESP_ERROR_CHECK(eng_start());
}
