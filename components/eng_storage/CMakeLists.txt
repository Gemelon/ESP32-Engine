# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0

idf_component_register(
    SRCS "src/eng_storage.c" "src/eng_storage_sd.c" "src/eng_storage_path.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src"
    REQUIRES esp_event
    PRIV_REQUIRES eng_core esp_partition fatfs sdmmc esp_driver_sdmmc esp_driver_sdspi
                  esp_driver_spi esp_driver_gpio joltwallet__littlefs
    WHOLE_ARCHIVE
)

# Long file names on the SD card need FatFs LFN support (a project setting).
if(CONFIG_ENG_STORAGE_SD AND CONFIG_FATFS_LFN_NONE)
    message(WARNING "eng_storage: SD card support without long file names. "
                    "Set CONFIG_FATFS_LFN_HEAP=y (and CONFIG_FATFS_API_ENCODING_UTF_8=y) "
                    "in sdkconfig.defaults.")
endif()

# Re-run CMake when this Kconfig changes (ESP-IDF does not track it), so new
# options are available right after an engine update without "reconfigure".
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/Kconfig")
