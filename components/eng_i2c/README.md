<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# eng_i2c

The shared I2C master bus of the board. Not a module: components that use
I2C chips (for example `eng_rtc`) require it and get their devices here, so
several chips can share the same two pins.

menuconfig → **ESP32 Engine: I2C bus**: SDA, SCL (EBCTester: 15, 16),
internal pull-ups.

```c
i2c_master_dev_handle_t dev;
esp_err_t err = eng_i2c_add_device(0x48, 400000, &dev); /* ESP_ERR_NOT_FOUND: no answer */
```
