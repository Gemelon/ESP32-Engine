# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0

idf_component_register(
    SRCS "src/eng_rtc.c" "src/eng_rtc_codec.c" "src/eng_rtc_ds3231.c" "src/eng_rtc_pcf8563.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src"
    REQUIRES esp_driver_i2c
    PRIV_REQUIRES eng_core eng_i2c esp_event
    WHOLE_ARCHIVE
)

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/Kconfig")
