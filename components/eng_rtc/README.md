<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# eng_rtc

Battery-backed real-time clock chip, so the device knows the time without
network. Requires `eng_core` and the shared bus [`eng_i2c`](../eng_i2c).

## What it does

- **Start:** reads the chip and sets the system clock. A chip without valid
  time (new, battery empty) is reported in the log and in the overview.
- **Time from elsewhere** (`ENG_EVENT_TIME_SET`: NTP from `eng_network`,
  "Set from this computer" on the System page): written to the chip.
- **Every 6 hours:** with NTP the chip is updated; without NTP the system
  clock is corrected from the chip when it differs by 2 s or more.

The chip stores UTC. The web interface shows the time in the browser's time
zone.

## Chips

menuconfig → **ESP32 Engine: real-time clock**:

| Choice | Chips | Address |
| --- | --- | --- |
| DS3231 | DS3231, DS3232 (with temperature) | 0x68 |
| PCF8563 | PCF8563, BM8563 | 0x51 |
| Project driver | any chip, see below | |

Pins: **ESP32 Engine: I2C bus** (EBCTester: SDA 15, SCL 16). Hardware
setting `rtc.fitted` ("RTC chip fitted", default on): off, or I2C pins -1,
means no chip; the module then runs without one. In the maker mode the
module waits for the hardware setup.

## Another chip

A driver is a struct with the address and three functions; the date
arithmetic and BCD helpers are in `src/eng_rtc_codec.h` and can be copied.

```c
#include "eng_rtc.h"

static esp_err_t my_read(i2c_master_dev_handle_t dev, int64_t *utc) { ... }
static esp_err_t my_write(i2c_master_dev_handle_t dev, int64_t utc) { ... }

static const eng_rtc_driver_t my_chip = {
    .name = "RV-3028", .address = 0x52, .read = my_read, .write = my_write,
};

void app_main(void)
{
    eng_rtc_set_driver(&my_chip);   /* before eng_start() */
    ESP_ERROR_CHECK(eng_start());
}
```

`read` returns `ESP_ERR_INVALID_STATE` when the chip has no valid time.
New built-in drivers belong in `src/` next to `eng_rtc_ds3231.c`, with their
register layout in `eng_rtc_codec.c` and a host test.
