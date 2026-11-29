<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# eng_i18n_storage

Glue component: language files for `eng_i18n` from `eng_storage`.
Requires: `eng_i18n`, `eng_storage`.

Files: `languages/<code>.json` on the SD card or in internal memory. When
both have the same file, the SD card wins. Codes are lowercase, for example
`de`, `fil`, `pt-br`, `en-custom`. Size limit: `CONFIG_ENG_I18N_MAX_FILE_KB`.
