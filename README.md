<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# ESP32 Engine

**The common foundation for ESP32 projects: modules for networking, a web
interface, settings and more, all following one concept.**

A new project starts from the engine and only contains its own application
logic. Modules are selected per project, can be switched off, and new modules
can be added later without breaking existing projects.

Toolchain: **ESP-IDF v6.0.1**.

## Modules

| Component | Purpose | Status |
| --- | --- | --- |
| [`eng_core`](components/eng_core) | Module registry, settings, events, status, system | available |
| [`eng_network`](components/eng_network) | Wi-Fi station, setup access point, SNTP | available |
| [`eng_network_web`](components/eng_network_web) | Connection result and device address in the Wi-Fi settings (glue: network + web) | available |
| [`eng_web`](components/eng_web) | HTTP server, login, base web interface, extensions | available |
| [`eng_storage`](components/eng_storage) | Internal memory (LittleFS), optional SD card, resource lookup | available |
| [`eng_storage_web`](components/eng_storage_web) | File manager page (glue: storage + web) | available |
| [`eng_i18n`](components/eng_i18n) | Languages: English base, German built in, more from files | available |
| [`eng_i18n_storage`](components/eng_i18n_storage) | Language files from SD card / internal memory (glue) | available |
| [`eng_skins`](components/eng_skins) | Skins for the web interface: default, dark, more from files | available |
| [`eng_skins_storage`](components/eng_skins_storage) | Skin folders from SD card / internal memory (glue) | available |
| [`eng_ota`](components/eng_ota) | Firmware updates: check, install, rollback protection | available |
| [`eng_ota_web`](components/eng_ota_web) | Update page (glue: OTA + web) | available |
| [`eng_status_led`](components/eng_status_led) | Status LED (WS2812 or plain LED), "Identify device" | available |
| [`eng_status_led_web`](components/eng_status_led_web) | LED list with a role per LED (glue: LED + web) | available |
| [`eng_rtc`](components/eng_rtc) | Real-time clock chip (DS3231, PCF8563, own drivers) | available |
| [`eng_log`](components/eng_log) | Debug log in the web interface (off by default) | available |
| [`eng_i2c`](components/eng_i2c) | Shared I2C bus of the board (not a module) | available |

The concept and the rules every module follows are described in
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Try the example

```powershell
cd examples\minimal
idf.py build flash monitor
```

The example is set up for the EBCTester board; other boards: see
[boards/README.md](boards/README.md).

On first start the device opens the access point `Engine Minimal-XXXX`. Its
password is printed on the serial console. Connect, open
`http://192.168.4.1` and log in with `esp32engine`. Enter your Wi-Fi network
under **Settings → Network** and change the admin password under
**Settings → Web interface**.

## Using the engine in a project

1. Add the engine as a Git submodule:

   ```powershell
   git submodule add https://github.com/Gemelon/esp32-engine.git external/esp32-engine
   git -C external/esp32-engine checkout v0.1.0
   ```

2. Project `CMakeLists.txt`:

   ```cmake
   cmake_minimum_required(VERSION 3.22)
   set(PROJECT_VER "1.0.0")
   set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/external/esp32-engine/components")
   include($ENV{IDF_PATH}/tools/cmake/project.cmake)
   idf_build_set_property(MINIMAL_BUILD ON)
   project(my_device)
   ```

3. `main/CMakeLists.txt` selects the modules:

   ```cmake
   idf_component_register(SRCS "main.c" INCLUDE_DIRS "."
                          REQUIRES eng_core eng_network eng_network_web eng_web eng_storage eng_storage_web
                                   eng_i18n eng_i18n_storage
                          WHOLE_ARCHIVE)
   ```

4. `main/main.c`:

   ```c
   #include "eng_core.h"

   void app_main(void)
   {
       ESP_ERROR_CHECK(eng_start());
   }
   ```

5. Project defaults in `sdkconfig.defaults` (device name, passwords, pins,
   and the HTTP header sizes listed in [`eng_web`](components/eng_web)).

Application code becomes one or more project modules; see
[`examples/minimal/main/demo_module.c`](examples/minimal/main/demo_module.c).
Their settings appear on the web settings page and their status on the
overview automatically.

## Tests

- Host tests: [tests/host](tests/host)
- Translations: `python tools/check_i18n.py`
- Firmware: build `examples/minimal` without warnings.

## License

Apache-2.0. See [LICENSE](LICENSE).
