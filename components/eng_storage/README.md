<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# eng_storage

Internal flash file system and optional SD card. Requires: `eng_core`.
Uses the managed component `joltwallet/littlefs`.

## Media

| Medium | File system | Mount point | Notes |
| --- | --- | --- | --- |
| Internal memory | LittleFS on the partition `storage` | `/flash` | Formatted automatically on first use. Without the partition it is reported as unavailable. |
| SD card | FAT | `/sd` | Optional (`CONFIG_ENG_STORAGE_SD`). 4-bit SDMMC, 1-bit SDMMC or SPI. |

SD card behavior:

- Never formats on its own. A card without a readable file system is
  reported as "needs format" and left untouched.
- Card detect (optional GPIO, debounced). Without card detect, a mounted card
  is checked every 2 seconds and a missing card is retried with backoff
  (1 s up to 30 s), quietly after the first attempt.
- I/O errors while mounted (card pulled, contact problem) unmount the card
  and start reconnecting.
- Free space is computed in the background (the first scan of a large card
  takes a few seconds).

## Using files

```c
char path[300];
if (eng_storage_path(ENG_STORAGE_SD, "logs/today.csv", path, sizeof(path)) == ESP_OK &&
    eng_storage_acquire(ENG_STORAGE_SD, pdMS_TO_TICKS(1000)) == ESP_OK) {
    FILE *f = fopen(path, "a");
    /* ... */
    fclose(f);
    eng_storage_release(ENG_STORAGE_SD);
    eng_storage_notify_changed(ENG_STORAGE_SD);
}
```

- `eng_storage_acquire()` succeeds only while the medium is mounted. Close
  every file before `eng_storage_release()`: card removal and formatting wait
  for the lock.
- `eng_storage_path()` validates a relative path (no `..`, no control
  characters). `eng_storage_path.h` has the same checks for other uses.

## Resources: SD card first, then internal memory

```c
char path[300];
eng_storage_medium_t where;
if (eng_storage_find("languages/de.json", path, sizeof(path), &where) == ESP_OK) {
    /* acquire `where`, open `path`, ... */
} else {
    /* use the version built into the firmware */
}
```

Languages and skins use this order: a file on the SD card overrides one in
internal memory, which overrides the built-in one.

## Formatting

`CONFIG_ENG_STORAGE_FORMAT` (default on) allows `eng_storage_format()` and
the format buttons in the file manager. Off: nothing can be formatted at run
time.

## Configuration (menuconfig → ESP32 Engine: storage)

Partition label and mount points, formatting, SD bus, clock, pins, card
detect and polarity, internal pull-ups.

SD bus, clock, pins, card detect and pull-ups are the defaults of hardware
settings (`storage.sd_bus` with "none", `sd_khz`, `sd_cd`, `sd_cd_high`,
`sd_pullups`, `sd_clk` ... `sd_cs`), changeable in the maker mode. In the
maker mode without an active configuration the SD card is not touched; the
internal memory works as usual.

For long file names on the SD card add to `sdkconfig.defaults`:

```text
CONFIG_FATFS_LFN_HEAP=y
CONFIG_FATFS_API_ENCODING_UTF_8=y
```

The build prints a warning when SD support is on without long file names.

The partition table needs a data partition named `storage`, for example:

```text
storage,  data, littlefs, 0x320000, 0xe0000
```

## Events (`ENG_STORAGE_EVENT`)

`MOUNTED`, `UNMOUNTED`, `FORMATTED`; payload `eng_storage_medium_t`.

## File manager

Add the glue component [`eng_storage_web`](../eng_storage_web) to get the
page Administration → Files.
