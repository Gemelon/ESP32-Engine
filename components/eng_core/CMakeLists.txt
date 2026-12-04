# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0

idf_component_register(
    SRCS "src/eng_core.c" "src/eng_settings.c" "src/eng_setting_validate.c"
         "src/eng_order.c" "src/eng_system.c" "src/eng_hw.c" "src/eng_pins.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src"
    REQUIRES esp_event
    PRIV_REQUIRES nvs_flash esp_timer esp_hw_support esp_system esp_driver_gpio esp_rom
)

# Engine origin for the overview (tag, commits since, uncommitted changes).
# Read when the project is configured; "" when Git is not available.
find_package(Git QUIET)
set(eng_git "")
if(GIT_FOUND)
    execute_process(COMMAND "${GIT_EXECUTABLE}" describe --tags --always --dirty
                    WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"
                    OUTPUT_VARIABLE eng_git OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
endif()
target_compile_definitions(${COMPONENT_LIB} PRIVATE ENG_GIT_DESCRIBE="${eng_git}")
