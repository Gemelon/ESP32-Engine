/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * GPIO lists of the modules and their conflict check (maker mode). This
 * header has no ESP-IDF dependencies so that the check can be tested on the
 * host.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ENG_PINS_MAX 48

/** One GPIO a module will use. `module` and `label` are English texts. */
typedef struct {
    int gpio;              /**< -1: not assigned */
    bool required;         /**< -1 is an error */
    const char *module;    /**< title of the module */
    const char *label;     /**< e.g. the label of the setting */
} eng_pin_t;

typedef struct {
    const char *module;    /**< set by the caller of a module's `pins` callback */
    size_t count;
    eng_pin_t pins[ENG_PINS_MAX];
} eng_pins_t;

/**
 * Adds a GPIO to the list (called in a module's `pins` callback). Unused
 * optional pins (-1, not required) may be added or left out.
 */
void eng_pins_add(eng_pins_t *pins, int gpio, const char *label, bool required);

typedef enum {
    ENG_PIN_MISSING,  /**< a required pin is -1 */
    ENG_PIN_INVALID,  /**< not a GPIO of this chip */
    ENG_PIN_RESERVED, /**< flash, PSRAM, USB, console, ... */
    ENG_PIN_CONFLICT, /**< used twice: `pin` and `other` */
} eng_pin_problem_kind_t;

typedef struct {
    eng_pin_problem_kind_t kind;
    eng_pin_t pin;
    eng_pin_t other; /**< ENG_PIN_CONFLICT only */
} eng_pin_problem_t;

/**
 * Checks a list: required pins, valid and reserved GPIOs (bit masks, bit n =
 * GPIO n), pins used twice. Writes up to `max` problems; returns the number
 * of problems found (may be larger than `max`).
 */
size_t eng_pins_check(const eng_pins_t *pins, uint64_t valid_mask, uint64_t reserved_mask, eng_pin_problem_t *out,
                      size_t max);

/** Parses "19,20,26-37" into a bit mask. Ignores invalid parts. */
uint64_t eng_pins_parse_mask(const char *text);

#ifdef __cplusplus
}
#endif
