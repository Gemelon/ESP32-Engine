/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * eng_status_led: status LED (WS2812/SK6812 chain or a plain LED).
 *
 * The LED shows layers. Every layer has a source name, a priority, a
 * pattern, a color and the pixels it covers; each pixel shows the layer
 * with the highest priority. The engine sets its own layers from events
 * (start, network, failed modules, updates, restart, identify); a project
 * adds its own layers with eng_status_led_set(). No module has to know the
 * LED: it listens to events.
 *
 * What each LED shows is a setting ("roles", Settings -> Status LED):
 * "System" (the engine states), "Off" or a function the project added with
 * eng_status_led_add_function(), for example "Tester". The project asks
 * eng_status_led_pixels() which LEDs belong to its function.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t r, g, b;
} eng_led_color_t;

#define ENG_LED_RGB(red, green, blue) ((eng_led_color_t){(red), (green), (blue)})
#define ENG_LED_WHITE ENG_LED_RGB(255, 255, 255)
#define ENG_LED_RED ENG_LED_RGB(255, 0, 0)
#define ENG_LED_GREEN ENG_LED_RGB(0, 255, 0)
#define ENG_LED_BLUE ENG_LED_RGB(0, 0, 255)
#define ENG_LED_YELLOW ENG_LED_RGB(255, 150, 0)
#define ENG_LED_CYAN ENG_LED_RGB(0, 200, 255)
#define ENG_LED_MAGENTA ENG_LED_RGB(255, 0, 200)

typedef enum {
    ENG_LED_OFF,
    ENG_LED_ON,
    ENG_LED_BLINK,      /**< 0.5 s on, 0.5 s off */
    ENG_LED_BLINK_FAST, /**< 0.1 s on, 0.1 s off */
    ENG_LED_PULSE,      /**< smooth fade in and out, 2 s */
    ENG_LED_HEARTBEAT,  /**< short flash every 2 s */
} eng_led_pattern_t;

/** Priorities of the engine's layers; projects use values in between. */
enum {
    ENG_LED_PRIO_NORMAL = 0,     /**< everything fine (setting "Light when everything is fine") */
    ENG_LED_PRIO_START = 10,     /**< until the system is stable */
    ENG_LED_PRIO_NETWORK = 20,   /**< connecting (yellow), setup access point (blue) */
    ENG_LED_PRIO_PROJECT = 50,   /**< suggested for project states */
    ENG_LED_PRIO_ERROR = 70,     /**< a module failed (red) */
    ENG_LED_PRIO_UPDATE = 80,    /**< firmware update, restart */
    ENG_LED_PRIO_IDENTIFY = 100, /**< "Identify device" */
};

/** All pixels. */
#define ENG_LED_ALL_PIXELS 0xFFFFFFFFu
/** The LEDs whose role is "System"; may be combined with other bits. */
#define ENG_LED_SYSTEM_PIXELS (1u << 31)
/** Longest supported chain. */
#define ENG_LED_MAX_PIXELS 16
/** Functions a project can add. */
#define ENG_LED_MAX_FUNCTIONS 4

/**
 * Sets or replaces the layer of `source` (at most 15 characters).
 * `pixels` is a bit mask (bit 0 = first pixel). `duration_ms` 0 keeps the
 * layer until eng_status_led_clear(). Can be called from any task, also
 * before the module started.
 */
esp_err_t eng_status_led_set(const char *source, int priority, eng_led_pattern_t pattern, eng_led_color_t color,
                             uint32_t pixels, uint32_t duration_ms);

/** Removes the layer of `source`. */
esp_err_t eng_status_led_clear(const char *source);

/**
 * Short flash (about 60 ms) on `pixels`, for activity such as a received
 * message. Shown over layers below ENG_LED_PRIO_ERROR.
 */
void eng_status_led_blip(uint32_t pixels, eng_led_color_t color);

/** Number of pixels (1 for a plain LED); setting "count". */
size_t eng_status_led_count(void);

/** Largest possible count: ENG_LED_MAX_PIXELS, 1 for a plain LED. */
size_t eng_status_led_max_count(void);

/**
 * Adds a function the user can assign to LEDs, e.g. ("tester", "Tester").
 * `id`: 1..12 characters a-z, 0-9, '_', '-'. `title` is English (translated
 * in the web interface). `default_pixels`: LEDs that show the function until
 * the user changes the roles. Strings must outlive the program. Call it in
 * a module's init.
 */
esp_err_t eng_status_led_add_function(const char *id, const char *title, uint32_t default_pixels);

/**
 * LEDs that currently show `function` ("system" or an id from
 * eng_status_led_add_function()). Changes when the user changes the roles,
 * so ask again before setting a layer; 0 when no LED shows it.
 */
uint32_t eng_status_led_pixels(const char *function);

/** Added functions, for user interfaces. NULL past the end. */
const char *eng_status_led_function_id(size_t index);
const char *eng_status_led_function_title(size_t index);

#ifdef __cplusplus
}
#endif
