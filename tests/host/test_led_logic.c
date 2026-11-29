/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <string.h>

#include "eng_led_logic.h"

static int failures;

#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
            ++failures;                                                \
        }                                                              \
    } while (0)

static void test_layers(void)
{
    led_stack_t s;
    memset(&s, 0, sizeof(s));
    CHECK(led_stack_top(&s, 0) == NULL);
    CHECK(led_stack_set(&s, "normal", 0, ENG_LED_ON, ENG_LED_GREEN, 1, 0, 0));
    CHECK(led_stack_set(&s, "network", 20, ENG_LED_PULSE, ENG_LED_YELLOW, 1, 0, 0));
    CHECK(strcmp(led_stack_top(&s, 0)->source, "network") == 0);
    CHECK(led_stack_top(&s, 1) == NULL);

    /* identify on all pixels for 10 s */
    CHECK(led_stack_set(&s, "identify", 100, ENG_LED_BLINK_FAST, ENG_LED_WHITE, ENG_LED_ALL_PIXELS, 1000, 10000));
    CHECK(strcmp(led_stack_top(&s, 0)->source, "identify") == 0);
    CHECK(strcmp(led_stack_top(&s, 5)->source, "identify") == 0);
    led_stack_expire(&s, 10999);
    CHECK(strcmp(led_stack_top(&s, 0)->source, "identify") == 0);
    led_stack_expire(&s, 11000);
    CHECK(strcmp(led_stack_top(&s, 0)->source, "network") == 0);

    /* equal priority: the newer layer wins */
    CHECK(led_stack_set(&s, "app_a", 50, ENG_LED_ON, ENG_LED_RED, 1, 0, 0));
    CHECK(led_stack_set(&s, "app_b", 50, ENG_LED_ON, ENG_LED_BLUE, 1, 0, 0));
    CHECK(strcmp(led_stack_top(&s, 0)->source, "app_b") == 0);
    /* repeating the same call keeps the order and the pattern start */
    const int64_t since = led_stack_top(&s, 0)->since_ms;
    CHECK(led_stack_set(&s, "app_a", 50, ENG_LED_ON, ENG_LED_RED, 1, 500, 0));
    CHECK(strcmp(led_stack_top(&s, 0)->source, "app_b") == 0 && led_stack_top(&s, 0)->since_ms == since);
    /* a change brings it to the front */
    CHECK(led_stack_set(&s, "app_a", 50, ENG_LED_BLINK, ENG_LED_RED, 1, 600, 0));
    CHECK(strcmp(led_stack_top(&s, 0)->source, "app_a") == 0 && led_stack_top(&s, 0)->since_ms == 600);

    CHECK(led_stack_clear(&s, "app_a"));
    CHECK(!led_stack_clear(&s, "app_a"));
    CHECK(led_stack_clear(&s, "app_b"));
    CHECK(strcmp(led_stack_top(&s, 0)->source, "network") == 0);

    CHECK(!led_stack_set(&s, "", 1, ENG_LED_ON, ENG_LED_RED, 1, 0, 0));
    CHECK(!led_stack_set(&s, "sixteen_chars_xx", 1, ENG_LED_ON, ENG_LED_RED, 1, 0, 0));
    CHECK(!led_stack_set(&s, NULL, 1, ENG_LED_ON, ENG_LED_RED, 1, 0, 0));

    /* full stack */
    char name[8];
    int added = 0;
    for (int i = 0; i < 20; ++i) {
        snprintf(name, sizeof(name), "s%d", i);
        added += led_stack_set(&s, name, 1, ENG_LED_ON, ENG_LED_RED, 1, 0, 0);
    }
    CHECK(added == LED_MAX_LAYERS - 2);
}

static void test_patterns(void)
{
    CHECK(led_pattern_level(ENG_LED_OFF, 0) == 0);
    CHECK(led_pattern_level(ENG_LED_ON, 12345) == 255);
    CHECK(led_pattern_level(ENG_LED_BLINK, 0) == 255 && led_pattern_level(ENG_LED_BLINK, 499) == 255);
    CHECK(led_pattern_level(ENG_LED_BLINK, 500) == 0 && led_pattern_level(ENG_LED_BLINK, 1000) == 255);
    CHECK(led_pattern_level(ENG_LED_BLINK_FAST, 150) == 0 && led_pattern_level(ENG_LED_BLINK_FAST, 210) == 255);
    CHECK(led_pattern_level(ENG_LED_PULSE, 0) == 255);
    CHECK(led_pattern_level(ENG_LED_PULSE, 1000) == 20);
    CHECK(led_pattern_level(ENG_LED_PULSE, 500) < 255 && led_pattern_level(ENG_LED_PULSE, 500) > 20);
    CHECK(led_pattern_level(ENG_LED_HEARTBEAT, 50) == 255 && led_pattern_level(ENG_LED_HEARTBEAT, 100) == 0);
    CHECK(led_pattern_level(ENG_LED_BLINK, -5) == 255);
}

static void test_scale(void)
{
    eng_led_color_t c = led_scale(ENG_LED_RGB(255, 100, 0), 255, 100);
    CHECK(c.r == 255 && c.g == 100 && c.b == 0);
    c = led_scale(ENG_LED_RGB(255, 100, 0), 255, 50);
    CHECK(c.r == 128 && c.g == 50);
    c = led_scale(ENG_LED_RGB(255, 255, 255), 0, 100);
    CHECK(c.r == 0 && c.g == 0 && c.b == 0);
    c = led_scale(ENG_LED_RGB(255, 255, 255), 255, 250);
    CHECK(c.r == 255);
}

int main(void)
{
    test_layers();
    test_patterns();
    test_scale();
    if (failures == 0) {
        printf("led_logic: all tests passed\n");
    }
    return failures == 0 ? 0 : 1;
}
