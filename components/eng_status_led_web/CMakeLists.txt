# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0

# Glue between eng_status_led and eng_web: list of the LEDs with their role
# in the Status LED card of the settings page.
idf_component_register(
    SRCS "src/eng_status_led_web.c"
    PRIV_REQUIRES eng_core eng_status_led eng_web esp_http_server espressif__cjson
    EMBED_FILES "web/led_roles.html" "web/led_roles.js"
    WHOLE_ARCHIVE
)
