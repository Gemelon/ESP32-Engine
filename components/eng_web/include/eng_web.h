/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * ESP32 Engine web module: HTTP server, login, base web interface and the
 * extension API for modules and projects.
 * Settings (module "web"): login, password, session_hours.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    /** No login needed (static assets, login endpoint). */
    ENG_WEB_ACCESS_PUBLIC,
    /** Requires a valid session when login is enabled. */
    ENG_WEB_ACCESS_PROTECTED,
} eng_web_access_t;

/**
 * An API route. Requests other than GET/HEAD must carry the header
 * `X-Requested-With: eng-web` (CSRF protection); the base UI's
 * `Engine.api()` helper adds it. The descriptor must outlive the program.
 */
typedef struct {
    const char *uri;          /**< may end with '*' for wildcard matching */
    httpd_method_t method;
    esp_err_t (*handler)(httpd_req_t *req);
    eng_web_access_t access;
    void *user_ctx;           /**< available as req->user_ctx in the handler */
} eng_web_route_t;

/**
 * A navigation section ("menu"). Pages are grouped into sections. The engine
 * registers the section "admin" ("Administration", order 1000) for its own
 * pages; projects register their own sections, normally with a lower order
 * so they come first. The descriptor must outlive the program.
 */
typedef struct {
    const char *id;           /**< lowercase letters, digits, '-' */
    const char *title;
    int order;                /**< lower first */
} eng_web_section_t;

/** Section id of the engine's administration pages. */
#define ENG_WEB_SECTION_ADMIN "admin"

typedef enum {
    /** Own page in the navigation (inside `section`). */
    ENG_WEB_PLACEMENT_TAB,
    /** Part of the settings page: own card, or inside a module's card (settings_group). */
    ENG_WEB_PLACEMENT_SETTINGS,
    /**
     * Part of the top bar, right of the device name, on every page. `html`
     * goes into the top bar; `js` is loaded once after login. Scripts can
     * use Engine.setLogo() and Engine.activity(). `title` is not shown.
     */
    ENG_WEB_PLACEMENT_HEADER,
} eng_web_placement_t;

/**
 * A UI extension. `html` is inserted into the page container, then `js` is
 * loaded. Scripts call `Engine.onPage(id, (root) => { ... })`.
 * Assets are usually embedded with EMBED_FILES. The descriptor must outlive
 * the program.
 */
typedef struct {
    const char *id;           /**< lowercase letters, digits, '-' */
    const char *title;
    eng_web_placement_t placement;
    int order;                /**< lower first within the section; built-in admin pages use 0, 100, 200 */
    const uint8_t *html;
    size_t html_len;
    const uint8_t *js;
    size_t js_len;
    /** Section of a TAB page; NULL means ENG_WEB_SECTION_ADMIN. */
    const char *section;
    /**
     * SETTINGS pages only: module whose settings card the extension is added
     * to (below its fields). NULL: the extension gets its own card.
     */
    const char *settings_group;
    /** SETTINGS pages only: shown only with "Show advanced settings". */
    bool advanced;
} eng_web_page_t;

/** Registers a navigation section. Allowed before and after the server starts. */
esp_err_t eng_web_register_section(const eng_web_section_t *section);

/** Registers a route. Allowed before and after the server starts. */
esp_err_t eng_web_register_route(const eng_web_route_t *route);
/** Registers a UI extension. Allowed before and after the server starts. */
esp_err_t eng_web_register_page(const eng_web_page_t *page);

/** True when the HTTP server is running. */
bool eng_web_is_running(void);

/** Sends `json` with status `status` (for example "200 OK"). */
esp_err_t eng_web_send_json(httpd_req_t *req, const char *status, const char *json);
/** Sends {"error": message} with status `status`. */
esp_err_t eng_web_send_error(httpd_req_t *req, const char *status, const char *message);
/**
 * Reads the request body into a new NUL-terminated buffer (free() it).
 * Fails with ESP_ERR_INVALID_SIZE when the body exceeds `max_len`.
 */
esp_err_t eng_web_read_body(httpd_req_t *req, size_t max_len, char **out);

#ifdef __cplusplus
}
#endif
