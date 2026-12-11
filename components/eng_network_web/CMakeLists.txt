# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0

# Glue between eng_network and eng_web: connection result and address of the
# device in the Wi-Fi card of the settings page.
idf_component_register(
    SRCS "src/eng_network_web.c"
    PRIV_REQUIRES eng_core eng_network eng_web esp_http_server espressif__cjson
    EMBED_FILES "web/network_setup.html" "web/network_setup.js"
    WHOLE_ARCHIVE
)
