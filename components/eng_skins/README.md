<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# eng_skins

Skins for the base web interface. Requires: `eng_web`.
Skin files on the SD card or in internal memory need the glue component
[`eng_skins_storage`](../eng_skins_storage).

## Built-in skins

| Name | Look | Option |
| --- | --- | --- |
| `default` | Light, the look of `app.css` | always |
| `dark` | Dark | `CONFIG_ENG_SKINS_DARK` |

`CONFIG_ENG_SKINS_DEFAULT` sets the skin used until another one is chosen
in **Settings → Design**.

## Skin folder

```
skins/<name>/
  theme.css       required: CSS variables and optional rules
  manifest.json   optional: {"title": "Ocean", "apiVersion": 1}
  logo.svg ...    optional assets, referenced relative to theme.css
```

Names: lowercase letters, digits, `-` and `_`, at most 24 characters.
The SD card wins over internal memory when both have the same skin.
A skin whose manifest has an `apiVersion` other than 1 is listed as not
compatible and cannot be activated. Assets are served with a content type
by file extension (css, png, jpg, gif, svg, webp, ico, woff, woff2, json)
and cached for 60 seconds.

## CSS variables

A skin should only change these variables. Rules for engine classes are
possible but may change between versions.

| Variable | Used for |
| --- | --- |
| `--bg` | Page background |
| `--surface` | Cards, menus, dialogs |
| `--text` | Normal text |
| `--muted` | Secondary text, labels |
| `--border` | Borders and lines |
| `--primary` | Buttons, links, active tab |
| `--primary-text` | Text on `--primary` |
| `--topbar` | Header and footer background |
| `--topbar-text` | Text in header and footer |
| `--ok` | Running, connected |
| `--warn` | Warnings |
| `--danger` | Errors, destructive buttons |
| `--danger-text` | Text on `--danger` |
| `--radius` | Corner radius |
| `--shadow` | Card shadow |
| `--font` | Text font |
| `--mono` | Monospace font |

Example: [`examples/skins/ocean`](../../examples/skins/ocean).

## Preview and recovery

- `http://<device>/?skin=<name>` shows a skin in this browser tab only,
  without activating it. Settings → Design has a **Preview** button for this.
- `http://<device>/?skin=default` always shows the built-in look. Use it when
  a broken skin makes the interface unusable, then choose another skin.

## HTTP

| Route | Access | Purpose |
| --- | --- | --- |
| `GET /skin.css` | public | Imports the active skin |
| `GET /skins/<name>/<file>` | public | Skin files |
| `GET /api/skins` | login | Skins, active and chosen skin |
| `POST /api/skins/active` | login | Activate a skin |

## Own file source

`eng_skins_set_file_source()` connects another file source (for example a
project's own file system). `eng_skins_add_builtin()` adds a skin compiled
into the firmware.
