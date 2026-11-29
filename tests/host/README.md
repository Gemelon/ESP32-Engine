<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# Host tests

Tests for the platform-independent parts of `eng_core` (dependency ordering,
setting validation), `eng_storage` (path validation, URL decoding),
`eng_i18n` (language codes) and `eng_ota` (versions, URLs, update manifest). They run on the development PC without ESP-IDF.

```sh
cmake -S tests/host -B tests/host/build
cmake --build tests/host/build
ctest --test-dir tests/host/build --output-on-failure
```

On Windows use a Developer PowerShell (MSVC) or MinGW; the commands are the
same.

The OTA test needs cJSON. It uses the copy in
`examples/minimal/managed_components` (present after building the example)
or downloads it; `-DCJSON_DIR=<folder with cJSON.c>` selects another copy.
