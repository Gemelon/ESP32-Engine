<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# eng_network_web

Glue between `eng_network` and `eng_web` (module `network_web`). Written for
users who do not know what a router list, a network scanner or a serial
console is: they must learn the new address of the device on the page where
they entered the Wi-Fi credentials.

- **Wi-Fi card of the settings page:** shows whether the device is connected
  and the address under which it can be reached (`http://<ip>`, plus
  `http://<host name>.local` when a module named `mdns` is running). While it
  is not connected, it shows why (wrong password, network not found, ...).
  In the maker mode without active hardware configuration it explains that
  the network is used only after the hardware is set up.
- **Dialog after saving new credentials:** follows the connection attempt
  ("Connecting to ..."), then shows the new address in large letters, with
  "Copy address", a request to take a photo of the page and the next steps.
  Opened through the setup access point, "Done" switches the access point off
  (`eng_network_stop_setup_ap()`) so that the phone returns to its own Wi-Fi.
  A wrong password or a network that is not found (for example 5 GHz only)
  is reported in plain words. When the browser loses the access point for a
  moment (the access point follows the channel of the station), the dialog
  says so and keeps trying.

The access point stays on after the connection while a client is connected
(`CONFIG_ENG_NETWORK_AP_KEEP_S`, see `eng_network`), so the dialog can always
be reached.

API (protected):

| Route | Purpose |
| --- | --- |
| `GET /api/network` | `{"ssidSet":true,"stationAllowed":true,"configured":true,"connected":true,"connecting":false,"attempt":2,"fail":"","failures":0,"ssid":"Home","ip":"192.168.1.47","rssi":-61,"hostname":"ebctester","mdns":true,"apActive":true,"apSsid":"EBCTester-1A2B","apIp":"192.168.4.1"}`; `fail`: `""`, `password`, `not_found`, `other` |
| `POST /api/network/ap-off` | switches the setup access point off after about 1.5 s; 409 when the station is not connected or `ap_mode` is `always` |
