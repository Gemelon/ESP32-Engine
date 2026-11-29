# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0

idf_component_register(
    SRCS "src/eng_ota.c" "src/eng_ota_policy.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src"
    REQUIRES esp_event
    PRIV_REQUIRES eng_core app_update bootloader_support esp_app_format esp_http_client
                  esp_timer mbedtls espressif__cjson
    WHOLE_ARCHIVE
)

# Re-run CMake when this Kconfig changes (ESP-IDF does not track it), so new
# options are available right after an engine update without "reconfigure".
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/Kconfig")
