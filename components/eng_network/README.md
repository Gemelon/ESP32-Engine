<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# eng_network

Wi-Fi station, setup access point and time synchronization.
Requires: `eng_core`.

## Behavior

- **No network configured:** only the setup access point runs
  (`<device name>-XXXX`, address `192.168.4.1`).
- **Network configured:** the station connects. If it is not connected after
  `CONFIG_ENG_NETWORK_FALLBACK_DELAY_S`, the access point switches on in
  addition. After connecting, it switches off again after
  `CONFIG_ENG_NETWORK_AP_KEEP_S`, but not while clients use it.
- Reconnects with backoff (1 s up to 30 s).
- Changed settings are applied immediately; no restart needed.
- Access point password, in this order: set in the web interface →
  `CONFIG_ENG_NETWORK_AP_PASSWORD` → generated once and stored. A password
  added to sdkconfig later replaces a generated one. The password in use is
  printed on the serial console every time the access point starts
  (`Wi-Fi password: ...`).
- Wi-Fi credentials are stored only by the settings service
  (`WIFI_STORAGE_RAM`).

## Settings (`network`)

| Key | Type | Notes |
| --- | --- | --- |
| `ssid` | string (0-32) | empty = access point only |
| `password` | secret | empty or 8-64 characters |
| `ap_mode` | enum `fallback`/`always` | advanced |
| `ap_password` | secret | default from sdkconfig; advanced |
| `sntp` | string | empty = no time sync; advanced |

## Events (`ENG_NETWORK_EVENT`)

`CONNECTED`, `DISCONNECTED`, `AP_STARTED`, `AP_STOPPED`, `TIME_SYNCED`
(payload: `int64_t` UTC seconds).

## API

- `eng_network_get_status()`: current state. For setup pages it also reports
  the connection attempt: `connecting`, `attempt` (counts attempts started by
  new credentials), `fail` (`ENG_NETWORK_FAIL_WRONG_PASSWORD`, `_NOT_FOUND`,
  `_OTHER`) and `failures` (failed tries of this attempt).
- `eng_network_stop_setup_ap()`: switches the setup access point off after
  about 1.5 s, also while clients are connected. Only while the station is
  connected and `ap_mode` is not `always`.

The web page for the connection result is the glue component
`eng_network_web`.
