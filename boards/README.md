<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# Boards

Hardware settings per board: chip, flash, PSRAM, CPU clock, partition table
and the pins of SD card, status LED and I2C. A project picks its board in
its top-level CMakeLists.txt; its own `sdkconfig.defaults` then only holds
project settings and overrides the board where needed.

| Folder | Hardware |
| --- | --- |
| `ebctester` | EBCTester board: ESP32-S3-WROOM-1U-N16R8 (16 MB flash, 8 MB octal PSRAM), SD 4-bit, 2 × WS2812B on GPIO 48, DS3231 on I2C 15/16 |
| `esp32s3-4mb` | Any ESP32-S3 module with 4 MB flash, no extras |
| `esp32s3-n16r8` | Any ESP32-S3 module with 16 MB flash and 8 MB octal PSRAM (e.g. ESP32-S3-DevKitC-1 N16R8), no extras; the project sets its pins |

## Use in a project

```cmake
set(ENG_DIR "${CMAKE_CURRENT_LIST_DIR}/external/esp32-engine")
set(BOARD "ebctester" CACHE STRING "Board folder in esp32-engine/boards")
set(SDKCONFIG_DEFAULTS "${ENG_DIR}/boards/${BOARD}/sdkconfig.defaults;sdkconfig.defaults")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
```

Copy the board's partition table (`partitions_16mb.csv` or
`partitions_4mb.csv`) into the project folder; the board file refers to it
by name, so a project can change it.

Defaults only fill options that `sdkconfig` does not contain yet. After
changing the board, delete `sdkconfig` (and run `idf.py fullclean`), then
build and flash over USB: chip, flash and partition settings change the
bootloader and the partition table.

## New board

Copy a folder, adjust it, and add a line to the table above.
