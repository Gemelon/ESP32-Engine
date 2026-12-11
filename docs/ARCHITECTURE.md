<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# ESP32 Engine architecture

ESP32 Engine is a collection of ESP-IDF components that every ESP32 project
starts from. It provides the infrastructure that nearly every device needs
(networking, a web interface, settings, updates, storage, languages, skins,
status LEDs) so that a new project only contains its own application logic.

Target toolchain: **ESP-IDF v6.0.1**. No PlatformIO, no Arduino layer.

## Goals

1. **One concept for everything.** Every module follows the same contract:
   the same lifecycle, the same settings mechanism, the same events, the same
   folder layout and naming. There are no special cases.
2. **Modules are optional.** A project selects modules by listing them in
   `REQUIRES`. A module that is not listed is not compiled. A module that is
   compiled can additionally be switched off at runtime.
3. **No hidden coupling.** Modules talk to each other only through events,
   through the settings service, or through the public API of a dependency
   they declare. Optional integrations live in separate glue components.
4. **Extensible without breaking projects.** New modules, new settings and new
   events are additions. Existing APIs keep working. Projects pin a release
   tag and update deliberately.

## Repository layout

```text
esp32-engine/
├─ components/
│  ├─ eng_core/        central infrastructure (always required)
│  ├─ eng_network/     Wi-Fi station, setup access point, SNTP
│  ├─ eng_network_web/ Wi-Fi connection result and address (glue)
│  ├─ eng_web/         HTTP server, login, base web UI, extension API
│  ├─ eng_storage/     internal memory (LittleFS) and SD card
│  ├─ eng_storage_web/ file manager page (glue component)
│  ├─ eng_i18n/        languages
│  ├─ eng_i18n_storage/ language files from storage (glue)
│  ├─ eng_skins/       skins for the web interface
│  ├─ eng_skins_storage/ skin folders from storage (glue)
│  ├─ eng_ota/         firmware updates
│  ├─ eng_ota_web/     update page (glue)
│  ├─ eng_status_led/  status LED
│  ├─ eng_status_led_web/ LED list in the settings (glue)
│  ├─ eng_rtc/         real-time clock chip
│  ├─ eng_log/         debug log page
│  ├─ eng_i2c/         shared I2C bus (library)
│  └─ ...              further modules (see roadmap)
├─ examples/
│  ├─ minimal/         core + network + web
│  ├─ skins/ocean/     example skin
│  └─ full/            all modules (planned)
├─ boards/            hardware settings per board (sdkconfig, partitions)
├─ docs/
├─ tests/host/        host tests for platform-independent logic
└─ tools/             check_i18n.py, publish_firmware.cmake, github/ (workflow template)
```

## The central component: `eng_core`

`eng_core` is not a feature. It is the infrastructure that treats all modules
equally. Nothing in it knows about Wi-Fi, HTTP, OTA or SD cards.

### Module registry and lifecycle

A module describes itself with one `eng_module_t` descriptor:

```c
static const char *const deps[] = { "network", NULL };

static eng_module_t module = {
    .name = "ota",
    .title = "Firmware updates",
    .depends = deps,
    .init = ota_init,      /* register settings, allocate resources */
    .start = ota_start,    /* start tasks, timers, servers */
    .stop = ota_stop,      /* optional */
    .describe = ota_describe, /* optional status for the UI */
    .can_disable = true,
};
ENG_MODULE_REGISTER(module);
```

`ENG_MODULE_REGISTER` registers the descriptor before `app_main` runs. The
component is linked with `WHOLE_ARCHIVE`, so listing it in `REQUIRES` is the
only step needed to include a module.

`eng_start()` (called once from `app_main`) then:

1. initializes NVS and the default event loop,
2. orders all modules so that every dependency comes first,
3. marks modules with a missing or cyclic dependency as `UNAVAILABLE`,
4. calls `init` of every module in that order,
5. loads all settings,
6. calls `start` of every module that is enabled and whose dependencies are
   running,
7. after `CONFIG_ENG_STABLE_DELAY_MS` posts `ENG_EVENT_SYSTEM_STABLE`.

A failing module is marked `FAILED`. Modules that depend on it are skipped
(`BLOCKED`). All other modules keep running.

Module states: `REGISTERED`, `UNAVAILABLE`, `DISABLED`, `BLOCKED`, `FAILED`,
`RUNNING`, `STOPPED`, `WAITING` (uses GPIOs, maker mode not set up).

### Settings service

Modules never use NVS directly. They declare their settings once in `init`:

```c
static const eng_setting_def_t settings[] = {
    ENG_SETTING_STRING("url", "Update server", "Address of the update file.", CONFIG_ENG_OTA_URL, 0, 255, 0),
    ENG_SETTING_BOOL("notify", "Show a hint", NULL, true, 0),
};
eng_settings_register("ota", settings, ENG_ARRAY_SIZE(settings));
```

Every setting has a type (`bool`, `int`, `string`, `enum`), a label, an
optional help text, a default (normally taken from the module's Kconfig),
limits and flags (`SECRET`, `REBOOT`, `ADVANCED`, `HIDDEN`, `READ_ONLY`,
`HARDWARE`, `GPIO`; see [Maker mode](#maker-mode)).
The service validates every write, stores the value in an NVS namespace named
after the module and posts `ENG_EVENT_SETTING_CHANGED`.

Because the schema is data, any user interface can display it. The web module
generates the complete settings page from it. A module therefore gets a web
settings page without depending on the web module.

Every module with `can_disable = true` automatically gets an `enabled`
setting (switched off at first start with `off_by_default = true`). Changing it takes effect after a restart.

The core itself registers the `system` group (device name, for example).

### Events

All engine events use `esp_event` on the default event loop.

| Event | Posted by | Payload |
| --- | --- | --- |
| `ENG_EVENT_MODULE_STATE` | core | `eng_event_module_t` |
| `ENG_EVENT_SETTING_CHANGED` | core | `eng_event_setting_t` |
| `ENG_EVENT_SYSTEM_STABLE` | core | none |
| `ENG_EVENT_RESTARTING` | core | none |
| `ENG_EVENT_IDENTIFY` | core (`eng_identify()`) | `uint32_t` duration in ms |
| `ENG_EVENT_TIME_SET` | core (`eng_time_set()`: NTP, RTC, browser) | `eng_event_time_t` |

Modules declare their own event base (`ENG_NETWORK_EVENT`, `ENG_OTA_EVENT`,
...) for their own events. Handlers must not block.

Example: the OTA module confirms a new firmware image when it receives
`ENG_EVENT_SYSTEM_STABLE`. Without the OTA module nobody reacts. The status
LED module shows update progress by listening to `ENG_OTA_EVENT`. OTA does not
know that LEDs exist.

### Status

The optional `describe` callback lets a module report a few key/value items
(`eng_status_add(status, "IP address", "192.168.1.20")`). The web overview
shows one card per module, again without the module depending on the web.

### System actions

`eng_system_restart()`, `eng_system_factory_reset()` and device identity
helpers (`eng_device_name()`, `eng_device_id()`) live in the core so that every
user interface uses the same implementation.

### Maker mode

Firmware that also runs on self-built devices enables `CONFIG_ENG_MAKER_MODE`
(off by default). Then the hardware is not fixed at build time:

- On the first start (and after a factory reset) the core reads
  `CONFIG_ENG_MAKER_MODE_GPIO` (default 47) with pull-down and pull-up, never
  driving it. Driven high from outside: **factory** (original board).
  Low, open or unstable: **maker**. The result is saved; later starts do not
  read the pin again.
- Factory, and every device without the maker mode: hardware settings always
  have their defaults, the board values from sdkconfig.
- Maker: the user enters the hardware on **Administration → Hardware** and
  saves "Configuration active". Until then **no module uses a GPIO**: modules
  with `hardware = true` stay in `WAITING`, storage skips the SD card and
  updates are not checked. Wi-Fi uses no GPIO and works from the start, so
  the network can be set up before the hardware. Activating checks all GPIOs first: required pins,
  pins that do not exist, reserved pins (`CONFIG_ENG_MAKER_MODE_RESERVED_GPIOS`:
  flash, PSRAM, USB, console) and pins used twice.

A module takes part like this:

```c
static const eng_setting_def_t settings[] = {
    /* sdkconfig values are the defaults (= the original board) */
    ENG_SETTING_GPIO("tx", "UART TX GPIO", NULL, CONFIG_MY_UART_TX),
    ENG_SETTING_INT("baud", "Baud rate", NULL, 9600, 1200, 115200, ENG_SETTING_F_HARDWARE),
};

static void my_pins(eng_pins_t *pins)  /* optional: pins that depend on other settings */
{
    eng_pins_add(pins, eng_settings_get_int("my", "tx"), "UART TX GPIO", true);
}

static eng_module_t my_module = {
    .name = "my", ...,
    .hardware = true,   /* not started before the hardware is set up */
    .pins = my_pins,    /* without it: all GPIO settings of the module, optional */
};
```

Modules read the values with `eng_settings_get_*()` as usual; the core
returns the defaults outside the maker mode. `eng_hw_mode()` and
`eng_hw_active()` tell the state. Hardware settings are only shown on the
Hardware page, never on the settings page.

## Optional integrations: glue components

ESP-IDF resolves `REQUIRES` before Kconfig is known, so a dependency cannot be
made conditional. Instead:

- Settings and status reach the web UI automatically through the core.
- Anything that needs both modules (a dedicated OTA web page, the SD file
  browser) lives in a small glue component such as `eng_ota_web`, which
  requires both. A project adds it when it uses both modules.

## Module rules

Every module follows these rules. A module that breaks one is not merged.

| Rule | |
| --- | --- |
| Name | Component `eng_<name>`, module name `<name>` (max. 15 characters, used as NVS namespace) |
| Layout | `include/eng_<name>.h`, `src/`, `Kconfig`, `web/` (assets), `README.md`, `CMakeLists.txt` |
| API prefix | `eng_<name>_...` for functions, `ENG_<NAME>_...` for macros and Kconfig |
| Registration | Exactly one `eng_module_t`, registered with `ENG_MODULE_REGISTER`, component built with `WHOLE_ARCHIVE` |
| Kconfig tracking | `CMakeLists.txt` adds its `Kconfig` to `CMAKE_CONFIGURE_DEPENDS`, so new options appear after an engine update without `idf.py reconfigure` |
| Settings | Only through the settings service, defaults from Kconfig |
| GPIOs | Every pin and hardware option is a setting flagged `ENG_SETTING_F_GPIO` or `ENG_SETTING_F_HARDWARE` (default from Kconfig). A module that drives pins sets `hardware = true` or checks `eng_hw_active()` before touching a GPIO |
| Coupling | Only events, settings, or the public API of a declared dependency |
| Failure | Return an error from `init`/`start`; never abort the system for a non-fatal problem |
| UI text | English text only; translations map English to the target language. Every visible text needs a German entry (`tools/check_i18n.py`). Status values are single words or numbers, not sentences built with `%s`. Other C texts that reach the UI are marked with `ENG_TEXT("...")` |
| Blocking | Event handlers and `describe` never block |
| Tasks | Created with `eng_task_create()`, so they run on the engine core (see below) |
| Language | Code, comments and docs in English |

## Tasks and CPU cores

On dual-core chips the engine keeps its work on one core, chosen in
menuconfig → ESP32 Engine: core → CPU core for engine tasks
(`CONFIG_ENG_TASK_CORE`, default core 0). Every engine task (web server,
updates, storage, status LED, clock, restart) is created with
`eng_task_create()` and the HTTP server runs on the same core. Wi-Fi, the
TCP/IP stack, the default event loop and `esp_timer` run on core 0 by
default as well.

Core 1 therefore stays free for time-critical project work:

- Pin such a task to the other core with `xTaskCreatePinnedToCore()` and
  give it a priority above the engine tasks (they use 2 to 5).
- Keep everything else of the project (network servers, user interface,
  slow hardware) on the engine core with `eng_task_create()`.
- Exchange data between the cores without blocking the time-critical side:
  critical sections around small copies, queues or ring buffers. Never call
  settings, NVS, logging in a loop or the web server from the time-critical
  task.
- Settings changes arrive as `ENG_EVENT_SETTING_CHANGED` on the event loop
  task (core 0); apply them there and hand plain values to the time-critical
  task.

## Web interface base

`eng_web` provides a complete base interface:

- header, two-level navigation (sections and pages, shown as tabs or as
  drop-down menus, chosen in sdkconfig) and login; the engine's pages live in
  the section "Administration", projects add their own sections,
- **Overview**: device name, firmware version, uptime, memory, one card per
  module with its state and `describe` items,
- **Settings**: generated from all registered settings, grouped by module,
- **System**: restart and factory reset.

Modules and projects add sections with `eng_web_register_section()`, pages or
settings cards with `eng_web_register_page()` and API routes with `eng_web_register_route()`.
Routes declare their access level (`PUBLIC`, `USER`, `ADMIN`); the web module
enforces login, session and CSRF checks centrally.

Skins (`eng_skins`) change the look of exactly this base interface through
CSS variables; `/?skin=default` always restores the built-in look.

## Versioning

- One repository, one version for all components (semantic versioning tags
  `vMAJOR.MINOR.PATCH`).
- Projects include the repository as a Git submodule under `external/` and
  add `external/esp32-engine/components` to `EXTRA_COMPONENT_DIRS`.
- Additions increase MINOR. Breaking changes increase MAJOR and are listed in
  `CHANGELOG.md` with migration notes.

## Roadmap

| Module | Purpose | Requires |
| --- | --- | --- |
| `eng_core` | Registry, settings, events, status, system | – |
| `eng_network` | Wi-Fi station, setup AP, SNTP | core |
| `eng_network_web` | Wi-Fi connection result and address in the settings (glue) | network, web |
| `eng_web` | HTTP server, login, base UI | core |
| `eng_storage` | LittleFS, optional SD card, resource lookup SD → flash → firmware | core |
| `eng_storage_web` | File manager page (glue) | storage, web |
| `eng_i18n` | English base, German built in, more languages from files | core, web |
| `eng_i18n_storage` | Language files from storage (glue) | i18n, storage |
| `eng_skins` | Skins for the base web UI, built-in and from files | web |
| `eng_skins_storage` | Skin folders from storage (glue) | skins, storage |
| `eng_ota` | Update check, installation, rollback confirmation | core |
| `eng_ota_web` | Update page (glue) | ota, web |
| `eng_status_led` | Status LED with layered states and a role per LED | core |
| `eng_status_led_web` | LED list in the settings (glue) | led, web |
| `eng_rtc` | Real-time clock chip, exchangeable drivers | core, i2c |
| `eng_log` | Debug log in the web interface | web |
