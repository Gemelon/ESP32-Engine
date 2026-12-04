# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0

# Not a module: a shared bus that I2C chip components use.
idf_component_register(
    SRCS "src/eng_i2c.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_i2c eng_core
)

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/Kconfig")
