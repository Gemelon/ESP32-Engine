# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0

idf_component_register(
    SRCS "src/eng_log.c" "src/eng_log_web.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES eng_core eng_web esp_http_server espressif__cjson log heap
    EMBED_FILES "web/debug.html" "web/debug.js"
    WHOLE_ARCHIVE
)

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/Kconfig")
