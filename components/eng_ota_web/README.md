<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# eng_ota_web

Glue component: the page **Administration → Update** for `eng_ota`.
Requires: `eng_ota`, `eng_web`.

- Installed firmware: version, build time, app slot, rollback protection;
  a notice when a firmware was rejected or still waits for confirmation.
- Online update: last check, **Check now**, available version with notes,
  **Install update** with progress.
- Install from file (`CONFIG_ENG_OTA_WEB_UPLOAD`, default on): upload a
  `.bin` of the same project; it is checked before the device restarts.

The settings (update server, automatic check) are on the settings page in
the "Updates" card.

| Route | Purpose |
| --- | --- |
| `GET /api/ota` | Status |
| `POST /api/ota/check` | Start a check |
| `POST /api/ota/install` | `{"version": "1.2.0"}` |
| `POST /api/ota/upload` | Body: firmware image |
