<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# eng_ota

Firmware updates. Requires only `eng_core`; the web page is the glue
component [`eng_ota_web`](../eng_ota_web).

- **Check**: reads `firmware.json` from the update server, automatically
  (daily or weekly) or on request. A check never installs anything.
- **Install**: only on request — from the update server or from any other
  source through the write API (browser upload, SD card, ...).
- **Checks before the restart**: chip, project name, size, SHA-256 (server),
  image integrity; the running firmware cannot be installed again.
- **Rollback protection**: a new firmware is confirmed once the system is
  stable (`ENG_EVENT_SYSTEM_STABLE`, see `CONFIG_ENG_STABLE_DELAY_MS`). If it
  crashes or hangs before that, the bootloader starts the previous firmware
  at the next start, and the update page shows which version was rejected.

## Requirements

- A partition table with `otadata` and two app slots (`ota_0`, `ota_1`), as in
  the partition tables in `boards/`.
- `CONFIG_ENG_OTA_ROLLBACK` (default on) switches on the bootloader rollback.
  The bootloader changes with it: flash once over USB (`idf.py flash` does
  this). Later updates over the network keep the bootloader.
- Every firmware installed by update must contain `eng_ota`; otherwise
  nobody confirms it and it is rolled back at the next start.
- HTTPS needs the correct time (SNTP in `eng_network`); checks wait for it.

## Settings ("Updates")

| Key | Meaning | Default |
| --- | --- | --- |
| `url` | Address of `firmware.json`; empty: no online updates | `CONFIG_ENG_OTA_URL` |
| `check` | `off`, `daily`, `weekly` | `daily` |

`CONFIG_ENG_OTA_ALLOW_HTTP` allows `http://` servers for a trusted test
network. HTTPS servers are checked against the ESP-IDF certificate bundle.

## Update server

Any web server that serves static files. Per project two files:

```
https://example.org/
  my_project.json            release channel
  my_project-1.2.0.bin
  test/
    my_project.json          test channel
    my_project-1.3.0.bin
```

`<project>.json` (the update file):

```json
{
  "project": "my_project",
  "target": "esp32s3",
  "version": "1.2.0",
  "url": "my_project-1.2.0.bin",
  "size": 1265232,
  "sha256": "9f2c…",
  "notes": "Optional text shown before installing."
}
```

- `project` is the name from `project(...)` in the project's CMakeLists.txt,
  `target` the chip. A device ignores update files of other projects or chips.
- `version` must be `MAJOR.MINOR.PATCH` (`set(PROJECT_VER "1.2.0")`). Only a
  newer version is offered.
- `url` is a file name in the same folder or an absolute URL on the same
  server.

A device uses the channel its setting points to: test devices
`https://example.org/test/my_project.json`, all others
`https://example.org/my_project.json`.

## Publishing

[`tools/publish_firmware.cmake`](../../tools/publish_firmware.cmake) creates
both files from a build and uploads them by SFTP. Server settings are in
`ota_publish.cmake` in the project folder (template:
`examples/minimal/ota_publish.cmake.example`; the file is not committed).
The SSH key stays in your user folder.

```powershell
idf.py build
cmake -DBUILD_DIR=build "-DNOTES=Fixes the display" -P external\esp32-engine\tools\publish_firmware.cmake
```

- Without options it publishes to the **test channel** (`<folder>/test`).
- `-DACTION=list` shows the server folder; use it once to check the settings.
- `-DRUN_BUILD=ON` builds first. As a button in the VS Code status bar (ESP-IDF
  extension, "Execute custom task"), add to `.vscode/settings.json`:
  `"idf.customTask": "cmake -DBUILD_DIR=build -DRUN_BUILD=ON -P external/esp32-engine/tools/publish_firmware.cmake"`
- After the upload the script reads both files back and checks that the web
  server delivers the update file at `OTA_PUBLIC_URL`.
- A version on the server is never replaced with different content: raise
  `PROJECT_VER` before every upload.
- The **release channel** is published by GitHub Actions
  ([`tools/github`](../../tools/github)): a new `PROJECT_VER` on `main` becomes
  a GitHub release and the same files go to the server.
- `-DDESTINATION_DIR=<folder>` writes both files into a local folder instead.

## API

```c
eng_ota_check();                         /* background check */
eng_ota_install("1.2.0");                /* version from the last check */

eng_ota_write_begin(size);               /* other sources */
eng_ota_write(buf, len);
eng_ota_write_end(true);                 /* check, select, restart */

eng_ota_set_guard(no_update_during_test); /* refuse while busy */
eng_ota_set_health_check(sensors_ok);     /* reject a faulty firmware */
```

A guard returns `NULL` or an English reason; mark it with `ENG_TEXT()` and
translate it in the project catalog:

```c
static const char *no_update_during_test(void)
{
    return test_running() ? ENG_TEXT("A test is running.") : NULL;
}
```

`ENG_OTA_EVENT_PHASE` (payload `eng_ota_phase_t`) is posted on every change,
for example for a status LED.

## Security

SHA-256 in the manifest protects against damaged downloads, not against a
manipulated server. For signed firmware use ESP-IDF Secure Boot. The update
page is protected by the web login; anyone logged in can install firmware.
