<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# Minimal example

`eng_core`, `eng_network`, `eng_web`, `eng_storage` with the file manager
(`eng_storage_web`), languages (`eng_i18n`, `eng_i18n_storage`), skins (`eng_skins`,
`eng_skins_storage`), updates (`eng_ota`, `eng_ota_web`), the status LED (`eng_status_led`), the real-time clock (`eng_rtc`), the debug log (`eng_log`) and a project
module (`demo`).

- Every component is optional: remove it from `main/CMakeLists.txt` and the
  rest keeps working (glue components need both of their modules).
- `demo_module.c` shows the project-module pattern: settings with defaults
  and limits, reaction to setting changes, status for the overview, and the
  automatic `enabled` switch.
- `demo_web.c` adds the project's own navigation section "Demo" with two
  pages (`web/`) and an API route. It is a separate module so that
  `demo_module.c` stays free of web code. Its German texts are in
  `i18n/demo_de.json`, added with `eng_i18n_add_catalog()`.

`PROJECT_VER` in `CMakeLists.txt` is the firmware version; raise it for
every release. Publish a build to the test channel of the update server:
copy `ota_publish.cmake.example` to `ota_publish.cmake`, fill it in, then

```powershell
idf.py build
cmake -DBUILD_DIR=build -P ..\..\tools\publish_firmware.cmake
```

Details: `components/eng_ota/README.md`.

**Board:** `BOARD` in `CMakeLists.txt` selects the hardware settings from
`boards/` (default `ebctester`: 16 MB flash, 8 MB PSRAM, 240 MHz, SD card,
LEDs, RTC; partition table `partitions_16mb.csv`). For a plain ESP32-S3
with 4 MB flash: `idf.py -DBOARD=esp32s3-4mb reconfigure` (uses
`partitions_4mb.csv`). See `boards/README.md`.

After changing the board or pulling a change of the defaults, delete
`sdkconfig` once (`idf.py fullclean`) so the new defaults apply, and flash
over USB:

```powershell
idf.py build flash monitor
```

The example references the engine with a relative path (`../..`). A real
project uses the engine as a Git submodule; see the main README.
