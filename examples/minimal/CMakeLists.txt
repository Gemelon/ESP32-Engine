# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.22)

set(PROJECT_VER "0.1.5")
# Update generation: raise it when a version changes the partition table or
# the bootloader; such a version is only offered for installation over USB
# (see components/eng_ota/README.md, "Update generations").
set(ENG_OTA_GENERATION 1)
# set(ENG_OTA_INSTALL_URL "https://example.github.io/my_project/")

# In a real project the engine is a Git submodule:
#   set(ENG_DIR "${CMAKE_CURRENT_LIST_DIR}/external/esp32-engine")
set(ENG_DIR "${CMAKE_CURRENT_LIST_DIR}/../.." CACHE PATH "Path to esp32-engine")
set(EXTRA_COMPONENT_DIRS "${ENG_DIR}/components")

# Board: chip, flash, PSRAM and pins from esp32-engine/boards/<BOARD>/;
# sdkconfig.defaults of this project comes second and overrides it.
set(BOARD "ebctester" CACHE STRING "Board folder in esp32-engine/boards")
set(SDKCONFIG_DEFAULTS "${ENG_DIR}/boards/${BOARD}/sdkconfig.defaults;sdkconfig.defaults")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# Build only the components that main requires (directly or indirectly).
idf_build_set_property(MINIMAL_BUILD ON)
project(eng_minimal)
