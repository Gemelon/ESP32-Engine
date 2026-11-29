# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0

# Glue between eng_ota and eng_web: "Administration -> Update" page and API.
idf_component_register(
    SRCS "src/eng_ota_web.c"
    PRIV_REQUIRES eng_core eng_ota eng_web esp_http_server app_update espressif__cjson
    EMBED_FILES "web/update.html" "web/update.js"
    WHOLE_ARCHIVE
)

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/Kconfig")
