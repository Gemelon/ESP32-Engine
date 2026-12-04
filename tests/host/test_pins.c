/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <string.h>

#include "eng_pins.h"

static int failures;

#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
            ++failures;                                                \
        }                                                              \
    } while (0)

static void test_mask(void)
{
    CHECK(eng_pins_parse_mask("19,20") == ((1ull << 19) | (1ull << 20)));
    CHECK(eng_pins_parse_mask("26-28") == ((1ull << 26) | (1ull << 27) | (1ull << 28)));
    CHECK(eng_pins_parse_mask(" 1 , x, 3-3 ") == ((1ull << 1) | (1ull << 3)));
    CHECK(eng_pins_parse_mask("") == 0 && eng_pins_parse_mask(NULL) == 0);
    CHECK(eng_pins_parse_mask("63,64,-1") == (1ull << 63));
}

static void test_check(void)
{
    eng_pins_t p;
    memset(&p, 0, sizeof(p));
    p.module = "SD card";
    eng_pins_add(&p, 6, "CLK", true);
    eng_pins_add(&p, -1, "D1", false); /* unused optional: not listed */
    eng_pins_add(&p, -1, "CMD", true);
    p.module = "Status LED";
    eng_pins_add(&p, 6, "GPIO", false);
    eng_pins_add(&p, 33, "PSRAM", false);
    eng_pins_add(&p, 60, "Nope", false);
    CHECK(p.count == 5);
    const uint64_t valid = (1ull << 49) - 1;
    const uint64_t reserved = eng_pins_parse_mask("26-37");
    eng_pin_problem_t out[8];
    const size_t n = eng_pins_check(&p, valid, reserved, out, 8);
    CHECK(n == 4);
    CHECK(out[0].kind == ENG_PIN_MISSING && strcmp(out[0].pin.label, "CMD") == 0);
    CHECK(out[1].kind == ENG_PIN_CONFLICT && out[1].pin.gpio == 6 && strcmp(out[1].pin.module, "Status LED") == 0 &&
          strcmp(out[1].other.module, "SD card") == 0);
    CHECK(out[2].kind == ENG_PIN_RESERVED && out[2].pin.gpio == 33);
    CHECK(out[3].kind == ENG_PIN_INVALID && out[3].pin.gpio == 60);
    CHECK(eng_pins_check(&p, valid, reserved, out, 1) == 4); /* counts beyond max */
    CHECK(eng_pins_check(&p, valid, reserved, NULL, 0) == 4);

    memset(&p, 0, sizeof(p));
    eng_pins_add(&p, 10, "TX", true);
    eng_pins_add(&p, 11, "RX", true);
    CHECK(eng_pins_check(&p, valid, reserved, out, 8) == 0);
}

int main(void)
{
    test_mask();
    test_check();
    if (failures == 0) {
        printf("pins: all tests passed\n");
    }
    return failures == 0 ? 0 : 1;
}
