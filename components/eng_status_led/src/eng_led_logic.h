/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Platform-independent LED logic: layers and patterns.
 * Host-tested (tests/host/test_led_logic.c).
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "eng_status_led.h"

#define LED_MAX_LAYERS 16
#define LED_SOURCE_MAX 15

typedef struct {
    bool used;
    char source[LED_SOURCE_MAX + 1];
    int priority;
    eng_led_pattern_t pattern;
    eng_led_color_t color;
    uint32_t pixels;
    int64_t since_ms;
    int64_t until_ms; /* 0 = no end */
    uint32_t seq;     /* newer layers win at equal priority */
} led_layer_t;

typedef struct {
    led_layer_t layers[LED_MAX_LAYERS];
    uint32_t seq;
} led_stack_t;

/** Sets or replaces the layer of `source`. False when the source name is invalid or the stack is full. */
bool led_stack_set(led_stack_t *stack, const char *source, int priority, eng_led_pattern_t pattern,
                   eng_led_color_t color, uint32_t pixels, int64_t now_ms, uint32_t duration_ms);

/** Removes the layer of `source`; false when there is none. */
bool led_stack_clear(led_stack_t *stack, const char *source);

/** Removes layers whose time is over. */
void led_stack_expire(led_stack_t *stack, int64_t now_ms);

/** Layer shown on `pixel`, or NULL. */
const led_layer_t *led_stack_top(const led_stack_t *stack, unsigned pixel);

/** Intensity 0..255 of `pattern` after `elapsed_ms` (patterns start "on"). */
uint8_t led_pattern_level(eng_led_pattern_t pattern, int64_t elapsed_ms);

/** Color scaled by a pattern level (0..255) and a brightness (1..100 %). */
eng_led_color_t led_scale(eng_led_color_t color, uint8_t level, unsigned brightness_pct);
