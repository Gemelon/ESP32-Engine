<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# Changelog

## Unreleased

- `eng_network`: in the maker mode the Wi-Fi station (and the time server)
  also runs before the hardware configuration is active. Before, saved
  credentials were silently ignored until then, so the connection dialog
  never appeared and the user never saw the address of the device. Wi-Fi
  uses no GPIO. `GET /api/network` no longer has `stationAllowed`.
- `eng_network`: saving new credentials no longer drops the phone or PC on
  the setup access point. While the access point runs, the mode is always
  APSTA (as in v2), and mode and access point configuration are only set when
  they change; before, every save restarted the access point, so the
  connection dialog could never show the new address.
  Saving SSID and password now starts one attempt (the two changes are
  combined), and a running attempt is stopped first; before, the second
  change failed with "sta is connecting, cannot set config" and no
  connection was made. Our own disconnect no longer counts as a failure.
- `eng_network_web` (new glue component, module `network_web`): the Wi-Fi
  card of the settings page shows whether the device is connected and its
  address (`http://<ip>`, plus `<host name>.local` when a module `mdns`
  runs). After new credentials are saved, a dialog follows the connection
  attempt and shows the new address in large letters while the browser is
  still on the setup access point: copy button, "take a photo" hint, next
  steps and "Done", which switches the access point off. Wrong password and
  network not found (2.4 GHz only) are reported in plain words. Routes
  `GET /api/network`, `POST /api/network/ap-off`. Projects add
  `eng_network_web` to `REQUIRES`.
- `eng_network`: `eng_network_status_t` has new fields at the end
  (`connecting`, `attempt`, `fail`, `failures`); new enum
  `eng_network_fail_t` and `eng_network_stop_setup_ap()`. The name of the
  setup access point is in the status from the start, not only while it
  runs. Changing the credentials marks the station as disconnected at once
  (event `DISCONNECTED`), so the old address is never taken for the result
  of the new attempt.

- `eng_ota`: update generations. `ENG_OTA_GENERATION` (default 1) and
  `ENG_OTA_INSTALL_URL` in the project's CMakeLists.txt. The generation is
  stored in the image (section `.rodata_custom_desc`) and in the update file;
  updates are only installed within one generation, from the server and from
  a file. A newer version of a later generation is announced on the update
  page and the status page with a link to the installer for a complete
  installation over USB. When the update file has another generation, the
  device reads `<project>-g<generation>.json` for the last firmware of its
  own generation. New: `eng_ota_generation()`, status fields `generation`,
  `usb_only`, `usb_version`, `install_url`; `GET /api/ota` returns
  `generation`, `usbOnly`, `usbVersion`, `installUrl`.
- `tools/publish_firmware.cmake`: writes `generation`, `install_url` and a
  `layout` fingerprint (partition table, flash size, bootloader settings)
  into the update file, publishes `<project>-g<generation>.json` as well, and
  stops when the layout changed without a new generation
  (`-DPREVIOUS_MANIFEST`, update file on the server).
- `tools/github/firmware.yml`: checks the update generation against the
  latest release before publishing.
- `tools/auto_version.cmake` (new): automatic build number. A local build
  with changed sources (project, `sdkconfig` or engine, including an engine
  working copy) gets the next PATCH version; it is written to
  `set(PROJECT_VER ...)` in the project's CMakeLists.txt only when the build
  succeeded, so a failed build keeps the number for the next attempt. Off in
  CI. Use: `include(${ENG_DIR}/tools/auto_version.cmake)` before `project()`,
  `eng_auto_version_finish()` after it.
- `tools/github/firmware.yml`: the update server upload loads the ESP-IDF
  environment; it failed with "cmake: command not found".
- Migration: a project that puts its own data into `.rodata_custom_desc`
  must move it; that section now holds the update information of `eng_ota`.

- `eng_storage`: lock watchdog. The holder task and the hold time of each
  medium are tracked in `eng_storage_acquire()`/`eng_storage_release()`.
  Holds longer than `CONFIG_ENG_STORAGE_LOCK_WARN_S` (30 s) are logged with
  the task name, a timed-out acquire logs the current holder, and the status
  page shows "SD lock" while it is held for more than 2 s. Without progress
  for `CONFIG_ENG_STORAGE_LOCK_RESTART_S` (300 s, 0 = off) the device
  restarts. New `eng_storage_keepalive()` for long operations that are still
  working.

## v0.4.0 - 2026-12-01

- Engine version: `ENG_VERSION` (`eng_version.h`), `eng_version()`,
  `eng_version_git()` (Git origin when the project was configured, e.g.
  `v0.4.0-3-gabc1234-dirty`). Shown in the start log and in the overview
  ("ESP32 Engine").
- Maker mode (`CONFIG_ENG_MAKER_MODE`, off by default) for firmware that also
  runs on self-built devices. On the first start `CONFIG_ENG_MAKER_MODE_GPIO`
  (default 47) is read without driving it: high = original board (board
  values), otherwise maker mode. In the maker mode no module uses a GPIO until
  the user has entered the hardware on **Administration → Hardware** and saved
  "Configuration active"; only the setup access point and the web interface
  run. Activating checks required, invalid, reserved and doubly used GPIOs.
- `eng_core`: setting flags `ENG_SETTING_F_HARDWARE` and `ENG_SETTING_F_GPIO`
  (`ENG_SETTING_GPIO()`), module fields `hardware` and `pins`, module state
  `WAITING`, `eng_hw_*()`, `eng_pins_*()`, `eng_settings_set_group_title()`.
  Hardware settings keep their defaults outside the maker mode.
- Pins and hardware options are now settings (sdkconfig values are the
  defaults): SD card bus, clock, card detect and pins (`eng_storage`), LED
  type, GPIO and polarity (`eng_status_led`), I2C pins and pull-ups
  (`eng_i2c`, group `i2c`), "RTC chip fitted" (`eng_rtc`). Both LED drivers
  and all SD buses are built in and chosen at run time.
- Migration: modules written in C++ that list every field of `eng_module_t`
  add `.hardware = false, .pins = nullptr`. The SD pin options in Kconfig no
  longer depend on the bus. `eng_i2c` now requires `eng_core`; a module that
  uses it calls `eng_i2c_register_settings()` in its init.

## v0.3.0 - 2026-12-01

- `eng_web`: header extensions (`ENG_WEB_PLACEMENT_HEADER`) in the top bar,
  right of the device name, loaded on every page after login.
  `Engine.setLogo(src, alt)` shows a logo left of the device name,
  `Engine.activity()` flashes the dot in the top bar.
- `eng_status_led`: a role per LED, saved in the settings `count` and
  `roles`: "System" (engine states), "Off" or a project function from
  `eng_status_led_add_function()`. `eng_status_led_pixels()` returns the LEDs
  of a function, `ENG_LED_SYSTEM_PIXELS` stands for the System LEDs.
  `CONFIG_ENG_STATUS_LED_COUNT` and `CONFIG_ENG_STATUS_LED_SYSTEM_PIXELS` are
  now defaults. All 16 supported pixels are sent; those past the count stay
  dark.
- `eng_status_led_web` (new glue component): list of the LEDs in the Status
  LED card of the settings page, role per LED, add or remove LEDs.
- Migration: `led_stack_top()` (internal) takes the System mask. Layers set
  with explicit pixel masks behave as before.

## v0.2.0 - 2026-11-29

- `eng_core`: `eng_task_create()` and `eng_task_core()`; engine tasks and
  the HTTP server run on one core, chosen with `CONFIG_ENG_TASK_CORE`
  (default core 0), so core 1 stays free for time-critical project work.
- `boards/esp32s3-n16r8`: any ESP32-S3 module with 16 MB flash and 8 MB
  octal PSRAM (e.g. ESP32-S3-DevKitC-1 N16R8) without fitted parts.
- `tools/check_i18n.py`: `--project` works for project folders outside the
  engine (engine as a submodule).

## v0.1.0 - 2026-11-29

First version of the engine.

- `eng_core`: module registry with dependency ordering, per-module `enabled`
  setting, settings service with schema and validation, engine events,
  module status, restart and factory reset.
- `eng_network`: Wi-Fi station with automatic setup access point, SNTP.
- `eng_web`: HTTP server, login with sessions and CSRF protection, base web
  interface (overview, generated settings page, system page) and extension
  API for tabs, settings cards and routes.
- `eng_web`: footer with copyright text, connection state and firmware
  version, each configurable in sdkconfig.
- `eng_web`: two-level navigation (sections and pages); engine pages in
  "Administration"; display as tabs or drop-down menus, chosen in sdkconfig.
- Engine components re-run CMake when their Kconfig changes, so new options
  are available without `idf.py reconfigure`.
- `eng_storage`: internal memory (LittleFS) and optional SD card (4-bit or
  1-bit SDMMC, SPI) with card detect, error recovery, shared lock, resource
  lookup SD → internal memory, formatting (switchable in sdkconfig).
- `eng_storage_web`: file manager page (Administration → Files); formatting
  in the Storage card of the settings page.
- `eng_web`: configurable start page (`CONFIG_ENG_WEB_START_PAGE`).
- `eng_web`: settings extensions can join a module's settings card
  (`settings_group`).
- `eng_web`: an extension page's script is started exactly once.
- `eng_i18n`: languages; English base text, German built in, language
  selector in the header, device default in Settings → Language.
- `eng_i18n_storage`: language files `languages/<code>.json` from SD card or
  internal memory; add languages or change single texts.
- `eng_skins`: skins for the web interface; built-in "default" and "dark",
  choice in Settings → Design, preview with `/?skin=NAME`, recovery with
  `/?skin=default`.
- `eng_skins_storage`: skin folders `skins/<name>/` from SD card or internal
  memory; example skin `examples/skins/ocean`.
- `eng_ota`: firmware updates; check of an update server (<project>.json,
  daily/weekly/on request), installation only on request, checks of chip,
  project, size and SHA-256, rollback protection with confirmation when the
  system is stable, write API for other sources, guard and health check
  hooks, `ENG_OTA_EVENT`.
- `eng_ota_web`: page Administration → Update with online update and
  installation from a file.
- `tools/publish_firmware.cmake`: publishes a build (`<project>-<version>.bin`,
  `<project>.json`) to the update server by SFTP (test or release channel) or
  into a folder.
- `tools/github/firmware.yml`: workflow template; a new `PROJECT_VER` on main
  becomes a GitHub release and is published to the update server.
- `eng_core`: `ENG_TEXT()` marks texts that interfaces translate.
- `eng_web`: `Engine.waitForDevice()` and `Engine.whileBusy()` for pages;
  the connection indicator stays green during long uploads.
- `eng_status_led`: status LED (WS2812, SK6812 RGBW or plain LED) with
  priority layers; shows start, Wi-Fi, setup access point, failed modules,
  updates and restart from events; project layers and activity flashes;
  brightness setting.
- `eng_core`: "Identify device" (`eng_identify()`, `ENG_EVENT_IDENTIFY`);
  button on the System page when a module supports it.
- `eng_rtc`: real-time clock chip; sets the system time at start, takes
  over time from NTP or the browser, corrects drift every 6 hours; drivers
  for DS3231/DS3232 and PCF8563/BM8563, own drivers with
  `eng_rtc_set_driver()`.
- `eng_i2c`: shared I2C master bus (pins in menuconfig).
- `eng_core`: `eng_time_set()`, `eng_time_valid()`, `ENG_EVENT_TIME_SET`;
  `eng_network` announces the NTP time with it.
- `eng_web`: clock in the header (`CONFIG_ENG_WEB_HEADER_CLOCK`) and "Device
  time" on the System page with "Set from this computer".
- `eng_log`: debug log page (Administration → Debug) with pause, clear,
  download and follow; off by default, captures from before `app_main()`.
- `eng_core`: `off_by_default` for modules whose `enabled` setting starts off.
- `boards/`: hardware settings per board, selected with `BOARD` in the
  project; `ebctester` (16 MB flash, 8 MB octal PSRAM, 240 MHz, two 4 MB app
  slots, ~7.9 MB internal storage, SD, LEDs, RTC) and `esp32s3-4mb`.
- `tools/check_i18n.py`: finds visible texts without a German translation.
- `eng_network`, `eng_storage`: status values split into translatable words.
- `examples/minimal`: core, network, web, storage, languages, skins, updates, a demo project module and
  a demo web section with two pages; partition table with two app slots and
  internal storage; SD card pins of the EBCTester board.
