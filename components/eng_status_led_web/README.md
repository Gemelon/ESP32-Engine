<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# eng_status_led_web

Glue between `eng_status_led` and `eng_web` (module `led_web`). Adds a list of
the LEDs to the **Status LED** card of the settings page. For every LED the
user chooses what it shows: **System** (the engine states), **Off** or a
function the project added with `eng_status_led_add_function()`. Buttons add
an LED at the end of the chain or remove the last one (up to 16). Every change
is saved at once.

API (protected):

| Route | Purpose |
| --- | --- |
| `GET /api/led/roles` | `{"count":2,"max":16,"roles":["system","tester"],"functions":[{"id":"system","title":"System"},…]}` |
| `POST /api/led/roles` | `{"count":3,"roles":["system","tester","off"]}` |

Stored in the settings `led/count` and `led/roles`.
