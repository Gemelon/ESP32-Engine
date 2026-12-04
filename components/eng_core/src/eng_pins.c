/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_pins.h"

#include <stdlib.h>

void eng_pins_add(eng_pins_t *pins, int gpio, const char *label, bool required)
{
    if (pins == NULL || pins->count >= ENG_PINS_MAX || (gpio < 0 && !required)) {
        return;
    }
    eng_pin_t *p = &pins->pins[pins->count++];
    p->gpio = gpio < 0 ? -1 : gpio;
    p->required = required;
    p->module = pins->module ? pins->module : "";
    p->label = label ? label : "";
}

static void report(eng_pin_problem_t *out, size_t max, size_t *n, eng_pin_problem_kind_t kind, const eng_pin_t *pin,
                   const eng_pin_t *other)
{
    if (*n < max) {
        out[*n].kind = kind;
        out[*n].pin = *pin;
        out[*n].other = other ? *other : (eng_pin_t){.gpio = -1, .module = "", .label = ""};
    }
    ++*n;
}

size_t eng_pins_check(const eng_pins_t *pins, uint64_t valid_mask, uint64_t reserved_mask, eng_pin_problem_t *out,
                      size_t max)
{
    size_t n = 0;
    for (size_t i = 0; i < pins->count; ++i) {
        const eng_pin_t *p = &pins->pins[i];
        if (p->gpio < 0) {
            if (p->required) {
                report(out, max, &n, ENG_PIN_MISSING, p, NULL);
            }
            continue;
        }
        const uint64_t bit = p->gpio < 64 ? (uint64_t)1 << p->gpio : 0;
        if ((valid_mask & bit) == 0) {
            report(out, max, &n, ENG_PIN_INVALID, p, NULL);
            continue;
        }
        if (reserved_mask & bit) {
            report(out, max, &n, ENG_PIN_RESERVED, p, NULL);
            continue;
        }
        for (size_t k = 0; k < i; ++k) {
            if (pins->pins[k].gpio == p->gpio) {
                report(out, max, &n, ENG_PIN_CONFLICT, p, &pins->pins[k]);
                break; /* one message per pin */
            }
        }
    }
    return n;
}

uint64_t eng_pins_parse_mask(const char *text)
{
    uint64_t mask = 0;
    const char *p = text ? text : "";
    while (*p) {
        char *end;
        long a = strtol(p, &end, 10);
        if (end == p) {
            ++p; /* skip separators and garbage */
            continue;
        }
        long b = a;
        p = end;
        if (*p == '-') {
            const char *q = p + 1;
            b = strtol(q, &end, 10);
            if (end == q) {
                b = a;
            }
            p = end;
        }
        for (long g = a; g <= b; ++g) {
            if (g >= 0 && g < 64) {
                mask |= (uint64_t)1 << g;
            }
        }
    }
    return mask;
}
