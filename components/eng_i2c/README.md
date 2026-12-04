<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# eng_i2c

The shared I2C master bus of the board. Not a module: components that use
I2C chips (for example `eng_rtc`) require it and get their devices here, so
several chips can share the same two pins.

menuconfig → **ESP32 Engine: I2C bus**: SDA, SCL (EBCTester: 15, 16),
internal pull-ups. These are the defaults of the hardware settings
`i2c.sda`, `i2c.scl`, `i2c.pullups` (changeable in the maker mode). A module
that uses the bus calls `eng_i2c_register_settings()` in its init and
`eng_i2c_pins()` in its `pins` callback. In the maker mode without an active
configuration, and with a pin set to -1, `eng_i2c_bus()` returns
`ESP_ERR_INVALID_STATE`.

```c
i2c_master_dev_handle_t dev;
esp_err_t err = eng_i2c_add_device(0x48, 400000, &dev); /* ESP_ERR_NOT_FOUND: no answer */
```
