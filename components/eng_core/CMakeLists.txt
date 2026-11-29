# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0

idf_component_register(
    SRCS "src/eng_core.c" "src/eng_settings.c" "src/eng_setting_validate.c"
         "src/eng_order.c" "src/eng_system.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src"
    REQUIRES esp_event
    PRIV_REQUIRES nvs_flash esp_timer esp_hw_support esp_system
)
