<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# eng_storage_web

Glue component: file manager for `eng_storage` in the web interface
(Administration → Files). Requires: `eng_storage`, `eng_web`.

- Switch between internal memory and SD card, used and total space.
- Browse folders, upload (several files, progress, ask before replacing),
  download, create folders, rename, delete files and empty folders.
- No recursive deletion.
- Formatting is not on the Files page but in Administration → Settings, in
  the Storage card, visible with "Show advanced settings" (only when
  `CONFIG_ENG_STORAGE_FORMAT` is on):
  confirmation plus typing `FORMAT`. It runs in the background and the card
  shows its progress. The Files page points there when a card needs
  formatting.
- Shows card insertion and removal within a few seconds.

## API (login required)

| Route | Method | Parameters |
| --- | --- | --- |
| `/api/storage` | GET | – |
| `/api/storage/list` | GET | `m`, `path` |
| `/api/storage/download` | GET | `m`, `path` |
| `/api/storage/upload` | POST (raw body) | `m`, `path` (folder), `name`, `overwrite=1` |
| `/api/storage/mkdir` | POST | `{"m","path"}` |
| `/api/storage/delete` | POST | `{"m","path"}` |
| `/api/storage/rename` | POST | `{"m","from","to"}` |
| `/api/storage/format` | POST | `{"m","confirm":true}` |

`m` is `flash` or `sd`. Every path is validated; `..` and control characters
are rejected.
