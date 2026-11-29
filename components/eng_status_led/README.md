<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# eng_status_led

Status LED: a chain of WS2812/SK6812 LEDs or one plain LED on a GPIO.
Requires only `eng_core`; it learns everything from events and needs neither
`eng_network` nor `eng_ota`.

## What the LED shows

| State | Color, pattern | Priority |
| --- | --- | --- |
| Identify device (System page) | white, fast blinking, 10 s, all LEDs | 100 |
| Firmware update running | cyan, fast blinking | 80 |
| Update installed / restart | green / white, on | 80 |
| Update failed | red, fast blinking, 10 s | 80 |
| A module failed | red, blinking | 70 |
| Project states | your choice | e.g. 50 |
| Setup access point, not connected | blue, blinking | 20 |
| Connecting to Wi-Fi | yellow, pulsing | 20 |
| Starting (until the system is stable) | white, on | 10 |
| Everything fine | green, dim (setting) | 0 |

Each LED shows the state with the highest priority.

## Configuration

menuconfig → **ESP32 Engine: status LED**: type (WS2812, SK6812 RGBW, plain
LED), GPIO (default 48: ESP32-S3-DevKitC-1, EBCTester), number of LEDs, and
which LEDs show the engine states (`CONFIG_ENG_STATUS_LED_SYSTEM_PIXELS`,
default: the first one). The others are free for the project.

Settings ("Status LED"): brightness, "Light when everything is fine", and the
`enabled` switch.

## Project states

```c
#include "eng_status_led.h"

/* LED 2 (bit 1) shows the test state */
eng_status_led_set("test", ENG_LED_PRIO_PROJECT, ENG_LED_PULSE, ENG_LED_GREEN, 1u << 1, 0);
eng_status_led_clear("test");

/* warning on the system LED for 5 s */
eng_status_led_set("battery", 60, ENG_LED_BLINK, ENG_LED_YELLOW, 1u << 0, 5000);

/* short flash for activity, e.g. a received message */
eng_status_led_blip(1u << 1, ENG_LED_BLUE);
```

Patterns: `ENG_LED_ON`, `ENG_LED_BLINK`, `ENG_LED_BLINK_FAST`,
`ENG_LED_PULSE`, `ENG_LED_HEARTBEAT`. The functions can be called from any
task, also before the module has started. Up to 16 layers.

A plain LED is on whenever the state has a color; patterns blink it.
