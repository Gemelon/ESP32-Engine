# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0

idf_component_register(
    SRCS "src/eng_skins.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES eng_core eng_web esp_http_server espressif__cjson
    EMBED_TXTFILES "skins/dark.css"
    EMBED_FILES "web/skin_settings.html" "web/skin_settings.js"
    WHOLE_ARCHIVE
)

# Re-run CMake when this Kconfig changes (ESP-IDF does not track it), so new
# options are available right after an engine update without "reconfigure".
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/Kconfig")
