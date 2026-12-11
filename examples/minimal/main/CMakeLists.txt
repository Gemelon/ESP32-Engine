# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0

# Module selection: every eng_* component listed here is built and started.
# Remove eng_network to build a device without Wi-Fi, and so on.
idf_component_register(
    SRCS "main.c" "demo_module.c" "demo_web.c"
    INCLUDE_DIRS "."
    REQUIRES eng_core eng_network eng_network_web eng_web eng_storage eng_storage_web
             eng_i18n eng_i18n_storage eng_skins eng_skins_storage
             eng_ota eng_ota_web eng_status_led eng_status_led_web eng_rtc eng_log
    PRIV_REQUIRES esp_timer
    EMBED_FILES "web/demo_live.html" "web/demo_live.js" "web/demo_about.html"
    EMBED_TXTFILES "i18n/demo_de.json"
    WHOLE_ARCHIVE
)
