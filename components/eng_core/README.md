<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# eng_core

Central infrastructure of ESP32 Engine. Always required. Contains no device
features.

- **Modules:** `eng_module_t`, `ENG_MODULE_REGISTER`, `eng_start()`,
  dependency ordering, module states.
- **Settings:** `eng_settings_register()`, typed getters and setters,
  schema enumeration for user interfaces. Values live in NVS, one namespace
  per module.
- **Events:** `ENG_EVENT` (`MODULE_STATE`, `SETTING_CHANGED`,
  `SYSTEM_STABLE`, `RESTARTING`).
- **Status:** `eng_status_add()` for a module's `describe` callback.
- **System:** device name and id, uptime, restart, factory reset.
- **Maker mode** (`CONFIG_ENG_MAKER_MODE`, off by default): `eng_hw_mode()`,
  `eng_hw_active()`, `eng_hw_set_active()`, `eng_hw_check()`; module fields
  `hardware` and `pins`; setting flags `ENG_SETTING_F_HARDWARE` and
  `ENG_SETTING_F_GPIO` (`ENG_SETTING_GPIO()`); `eng_pins_add()`. See
  [Maker mode](../../docs/ARCHITECTURE.md#maker-mode).
- **Tasks:** `eng_task_create()` creates a task on the engine core
  (`CONFIG_ENG_TASK_CORE`, default core 0), `eng_task_core()` returns it.
  Time-critical project tasks go to the other core; see
  [Tasks and CPU cores](../../docs/ARCHITECTURE.md#tasks-and-cpu-cores).

Settings of the `system` group:

| Key | Type | Default |
| --- | --- | --- |
| `name` | string (1-32) | `CONFIG_ENG_DEVICE_NAME` |

Every module with `can_disable = true` gets `<module>.enabled` (bool,
restart required).

With the maker mode the core also keeps the hidden group `hardware`: `mode`
("factory" or "maker", decided on the first start) and `active`
("Configuration active").

See [docs/ARCHITECTURE.md](../../docs/ARCHITECTURE.md).
