# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0

idf_component_register(
    SRCS "src/eng_web.c" "src/eng_web_auth.c" "src/eng_web_api.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src"
    REQUIRES esp_http_server
    PRIV_REQUIRES eng_core esp_netif esp_timer esp_app_format esp_system espressif__cjson
    EMBED_FILES "web/index.html" "web/app.js" "web/app.css"
    WHOLE_ARCHIVE
)
