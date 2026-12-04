<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# Project instructions

## Toolchain

- ESP-IDF only (currently v6.0.1). No PlatformIO, no Arduino layer.

## Development language

All original code, identifiers, comments, documentation, README files, commit
messages, issues, pull requests, and other GitHub content must be in English.
The language of the conversation does not change this rule. English is the
base language and fallback of every user interface. Preserve third-party
license and copyright texts verbatim.

## Architecture

- Read [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) before changing or adding
  a module. Every module follows the module rules listed there without
  exception.
- `eng_core` stays feature-free: no Wi-Fi, HTTP, OTA, storage or LED code.
- A module never depends on another module it does not declare in
  `depends` and in its `CMakeLists.txt`. Optional integrations go into a
  separate glue component (`eng_<a>_<b>`).
- Settings only through `eng_settings_*`; never call NVS directly from a
  module.
- Public API changes: additions are fine; removals or behavior changes need a
  MAJOR version and a migration note in `CHANGELOG.md`.
- A release raises `ENG_VERSION` in `components/eng_core/include/eng_version.h`
  together with its `CHANGELOG.md` entry and the tag `v<version>`.

## Checks before finishing a change

- `tests/host`: build and run the host tests.
- `python tools/check_i18n.py`: no missing German texts. New visible texts
  get an entry in `components/eng_i18n/i18n/engine_de.json`.
- Build `examples/minimal` with `idf.py build` without warnings.
- Do not flash hardware automatically.

## Git

- Commit and push with the prompt `/commit`
  (`.github/prompts/commit.prompt.md`), releases with `/release`
  (`.github/prompts/release.prompt.md`).
- Never commit `ota_publish.cmake`, `sdkconfig`, build output, keys or other
  credentials.
- Always show the commit message and file list and wait for confirmation
  before committing; never force-push.
