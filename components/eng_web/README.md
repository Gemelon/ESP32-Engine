<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# eng_web

HTTP server, login and the base web interface. Requires: `eng_core`.
Works with any network interface; it does not depend on `eng_network`.

## Navigation

Two levels: **sections** (menus) and their **pages**. The engine's own pages
(Overview, Settings, System, and pages of engine modules) are in the section
`admin` ("Administration", order 1000). A project registers its own sections,
normally with a lower order so they come first; the first page of the first
section opens after login.

How it is shown is chosen in menuconfig → ESP32 Engine: web interface →
Navigation style:

- **Sections with tabs** (default): sections in the header, the pages of the
  current section as tabs below it.
- **Menus with submenus**: sections in the header, their pages in a drop-down
  menu.

Both use the same data, so switching needs no code changes. Every page has
its own address (`/#page-id`).

The page after login is set with menuconfig → ESP32 Engine: web interface →
Start page (`CONFIG_ENG_WEB_START_PAGE`, a page id such as `overview`,
`settings`, `files` or one of the project). Empty: the first page of the
first section. A page in the address (bookmark) always wins.

## Base interface

- **Overview:** device facts and one card per module (state and the items
  from its `describe` callback).
- **Settings:** generated from every registered setting, one card per module,
  advanced settings behind a switch, secrets never sent to the browser.
- **System:** restart, device time ("Set from this computer"), "Identify
  device" (when a module supports it, e.g. the status LED), factory reset.
- Extension tabs and settings cards registered by modules or the project.

- Footer (menuconfig → ESP32 Engine: web interface → Footer):
  copyright text (`CONFIG_ENG_WEB_FOOTER_COPYRIGHT`), connection state
  (`CONFIG_ENG_WEB_FOOTER_CONNECTION`, checked every 5 s) and firmware version
  (`CONFIG_ENG_WEB_FOOTER_VERSION`, only after login). The footer is hidden
  when all three are off.
- Clock in the header (`CONFIG_ENG_WEB_HEADER_CLOCK`): device time in the
  browser's time zone, "--:--" while the device does not know the time.

Styling uses CSS variables in `web/app.css` so skins can restyle it.

## Extending

```c
static const eng_web_section_t section = {
    .id = "measure", .title = "Measurement", .order = 10,
};

extern const uint8_t page_html[] asm("_binary_my_page_html_start");
extern const uint8_t page_html_end[] asm("_binary_my_page_html_end");
/* same for the script */

static const eng_web_page_t page = {
    .id = "my-page", .title = "My page", .placement = ENG_WEB_PLACEMENT_TAB,
    .section = "measure", .order = 50, .html = page_html, .html_len = page_html_end - page_html,
    .js = page_js, .js_len = page_js_end - page_js,
};
static const eng_web_route_t route = {
    .uri = "/api/my-page", .method = HTTP_GET, .handler = my_handler,
    .access = ENG_WEB_ACCESS_PROTECTED,
};

/* in the module's init(); the module lists "web" in depends */
eng_web_register_section(&section);
eng_web_register_page(&page);
eng_web_register_route(&route);
```

A complete example is `examples/minimal/main/demo_web.c`.

Settings extensions (`ENG_WEB_PLACEMENT_SETTINGS`) get their own card, or,
with `.settings_group = "<module>"`, are added to that module's generated
settings card below its fields. With `.advanced = true` it is only shown
with "Show advanced settings". `eng_storage_web` uses both for formatting in
the Storage card.

In the page script:

```js
Engine.onPage('my-page', async (root) => {
  const data = await Engine.api('GET', '/api/my-page');
  root.querySelector('.value').textContent = data.value;
});
```

`Engine.api()` sends the session cookie and the CSRF header. Every request
other than GET/HEAD needs the header `X-Requested-With: eng-web`.

### Top bar

Header extensions (`ENG_WEB_PLACEMENT_HEADER`) are shown in the top bar,
right of the device name, on every page. Their HTML is inserted there and
their script is loaded once after login, so it can poll the device for the
whole session. Two helpers belong to the top bar:

- `Engine.setLogo(src, alt)`: image left of the device name (a project logo);
  `Engine.setLogo(null)` removes it.
- `Engine.activity()`: flashes the dot left of the device name briefly, e.g.
  when the device received a message.

```js
Engine.onPage('my-header', (root) => {
  Engine.setLogo('/ui/my/logo.png', 'My device');
  setInterval(async () => {
    const s = await Engine.api('GET', '/api/my/state');
    root.textContent = s.mode;
    if (s.newMessage) Engine.activity();
  }, 1000);
});
```

## Hardware page (maker mode)

With `CONFIG_ENG_MAKER_MODE` and a device in the maker mode, Administration
gets the page **Hardware**: every setting flagged `ENG_SETTING_F_HARDWARE`
(grouped by module), the switch "Configuration active" and "Save and
restart". Activating fails with a list of GPIO problems (required, invalid,
reserved, used twice); the settings are saved anyway, the configuration stays
inactive. While it is inactive a banner on every page points to the page.
API: `GET /api/hardware`, `POST /api/hardware {"changes":[...],"active":true}`.
`GET /api/ui` reports `hardware: {mode, active}`.

## Settings (`web`)

| Key | Type | Notes |
| --- | --- | --- |
| `login` | bool | default on |
| `password` | secret (8-63) | default `CONFIG_ENG_WEB_PASSWORD`; changing it ends all sessions |
| `session_hours` | int (1-8760) | advanced |

## Project configuration

Session cookies and the CSRF header need larger request headers than the
ESP-IDF default. Add to the project's `sdkconfig.defaults`:

```text
CONFIG_HTTPD_MAX_REQ_HDR_LEN=1024
CONFIG_HTTPD_MAX_URI_LEN=512
```

## API

| Route | Method | Access |
| --- | --- | --- |
| `/api/session` | GET | public |
| `/api/login`, `/api/logout` | POST | public |
| `/api/status` | GET | protected |
| `/api/settings` | GET, POST | protected |
| `/api/ui` | GET | protected |
| `/api/system/restart` | POST | protected |
| `/api/system/factory-reset` | POST `{"confirm":true}` | protected |

The password is stored in NVS in plain text. Enable NVS encryption for
devices where flash readout is a concern.
