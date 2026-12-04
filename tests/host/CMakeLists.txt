# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.16)
project(eng_host_tests C)

set(CORE "${CMAKE_CURRENT_LIST_DIR}/../../components/eng_core")

add_executable(test_core_logic
    test_core_logic.c
    "${CORE}/src/eng_order.c"
    "${CORE}/src/eng_setting_validate.c")
target_include_directories(test_core_logic PRIVATE "${CORE}/include" "${CORE}/src")
set_property(TARGET test_core_logic PROPERTY C_STANDARD 11)
if(NOT MSVC)
    target_compile_definitions(test_core_logic PRIVATE _DEFAULT_SOURCE)
    target_compile_options(test_core_logic PRIVATE -Wall -Wextra -Werror)
endif()

set(STORAGE "${CMAKE_CURRENT_LIST_DIR}/../../components/eng_storage")
add_executable(test_storage_path test_storage_path.c "${STORAGE}/src/eng_storage_path.c")
target_include_directories(test_storage_path PRIVATE "${STORAGE}/include")
set_property(TARGET test_storage_path PROPERTY C_STANDARD 11)
if(NOT MSVC)
    target_compile_options(test_storage_path PRIVATE -Wall -Wextra -Werror)
endif()

set(I18N "${CMAKE_CURRENT_LIST_DIR}/../../components/eng_i18n")
add_executable(test_i18n_code test_i18n_code.c "${I18N}/src/eng_i18n_code.c")
target_include_directories(test_i18n_code PRIVATE "${I18N}/include" "${CMAKE_CURRENT_LIST_DIR}/stubs")
set_property(TARGET test_i18n_code PROPERTY C_STANDARD 11)

enable_testing()
add_test(NAME core_logic COMMAND test_core_logic)
add_test(NAME storage_path COMMAND test_storage_path)
add_test(NAME i18n_code COMMAND test_i18n_code)

# cJSON for the OTA manifest test: the copy the example build downloaded,
# otherwise a download of the same library.
find_path(CJSON_DIR cJSON.c
    HINTS "${CMAKE_CURRENT_LIST_DIR}/../../examples/minimal/managed_components/espressif__cjson/cJSON"
          "${CMAKE_CURRENT_LIST_DIR}/../../examples/minimal/managed_components/espressif__cjson"
    NO_DEFAULT_PATH)
if(NOT CJSON_DIR)
    include(FetchContent)
    FetchContent_Declare(cjson
        URL https://github.com/DaveGamble/cJSON/archive/refs/tags/v1.7.19.tar.gz)
    FetchContent_GetProperties(cjson)
    if(NOT cjson_POPULATED)
        FetchContent_Populate(cjson)
    endif()
    set(CJSON_DIR "${cjson_SOURCE_DIR}")
endif()

set(OTA "${CMAKE_CURRENT_LIST_DIR}/../../components/eng_ota")
add_executable(test_ota_policy test_ota_policy.c "${OTA}/src/eng_ota_policy.c" "${CJSON_DIR}/cJSON.c")
target_include_directories(test_ota_policy PRIVATE "${OTA}/src" "${CJSON_DIR}")
set_property(TARGET test_ota_policy PROPERTY C_STANDARD 11)
if(NOT MSVC)
    target_link_libraries(test_ota_policy PRIVATE m)
    set_source_files_properties(test_ota_policy.c "${OTA}/src/eng_ota_policy.c"
        PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Werror")
endif()
add_test(NAME ota_policy COMMAND test_ota_policy)

set(LED "${CMAKE_CURRENT_LIST_DIR}/../../components/eng_status_led")
add_executable(test_led_logic test_led_logic.c "${LED}/src/eng_led_logic.c")
target_include_directories(test_led_logic PRIVATE "${LED}/include" "${LED}/src" "${CMAKE_CURRENT_LIST_DIR}/stubs")
set_property(TARGET test_led_logic PROPERTY C_STANDARD 11)
if(NOT MSVC)
    target_compile_options(test_led_logic PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME led_logic COMMAND test_led_logic)

set(RTC "${CMAKE_CURRENT_LIST_DIR}/../../components/eng_rtc")
add_executable(test_rtc_codec test_rtc_codec.c "${RTC}/src/eng_rtc_codec.c")
target_include_directories(test_rtc_codec PRIVATE "${RTC}/src")
set_property(TARGET test_rtc_codec PROPERTY C_STANDARD 11)
if(NOT MSVC)
    target_compile_definitions(test_rtc_codec PRIVATE _DEFAULT_SOURCE)
    target_compile_options(test_rtc_codec PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME rtc_codec COMMAND test_rtc_codec)

add_executable(test_pins test_pins.c "${CORE}/src/eng_pins.c")
target_include_directories(test_pins PRIVATE "${CORE}/include")
set_property(TARGET test_pins PROPERTY C_STANDARD 11)
if(NOT MSVC)
    target_compile_options(test_pins PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME pins COMMAND test_pins)
