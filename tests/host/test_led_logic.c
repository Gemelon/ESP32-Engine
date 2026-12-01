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
    CHECK(led_stack_top(&s, 0, 1u) == NULL);
    CHECK(led_stack_set(&s, "normal", 0, ENG_LED_ON, ENG_LED_GREEN, 1, 0, 0));
    CHECK(led_stack_set(&s, "network", 20, ENG_LED_PULSE, ENG_LED_YELLOW, 1, 0, 0));
    CHECK(strcmp(led_stack_top(&s, 0, 1u)->source, "network") == 0);
    CHECK(led_stack_top(&s, 1, 1u) == NULL);

    /* identify on all pixels for 10 s */
    CHECK(led_stack_set(&s, "identify", 100, ENG_LED_BLINK_FAST, ENG_LED_WHITE, ENG_LED_ALL_PIXELS, 1000, 10000));
    CHECK(strcmp(led_stack_top(&s, 0, 1u)->source, "identify") == 0);
    CHECK(strcmp(led_stack_top(&s, 5, 1u)->source, "identify") == 0);
    led_stack_expire(&s, 10999);
    CHECK(strcmp(led_stack_top(&s, 0, 1u)->source, "identify") == 0);
    led_stack_expire(&s, 11000);
    CHECK(strcmp(led_stack_top(&s, 0, 1u)->source, "network") == 0);

    /* equal priority: the newer layer wins */
    CHECK(led_stack_set(&s, "app_a", 50, ENG_LED_ON, ENG_LED_RED, 1, 0, 0));
    CHECK(led_stack_set(&s, "app_b", 50, ENG_LED_ON, ENG_LED_BLUE, 1, 0, 0));
    CHECK(strcmp(led_stack_top(&s, 0, 1u)->source, "app_b") == 0);
    /* repeating the same call keeps the order and the pattern start */
    const int64_t since = led_stack_top(&s, 0, 1u)->since_ms;
    CHECK(led_stack_set(&s, "app_a", 50, ENG_LED_ON, ENG_LED_RED, 1, 500, 0));
    CHECK(strcmp(led_stack_top(&s, 0, 1u)->source, "app_b") == 0 && led_stack_top(&s, 0, 1u)->since_ms == since);
    /* a change brings it to the front */
    CHECK(led_stack_set(&s, "app_a", 50, ENG_LED_BLINK, ENG_LED_RED, 1, 600, 0));
    CHECK(strcmp(led_stack_top(&s, 0, 1u)->source, "app_a") == 0 && led_stack_top(&s, 0, 1u)->since_ms == 600);

    CHECK(led_stack_clear(&s, "app_a"));
    CHECK(!led_stack_clear(&s, "app_a"));
    CHECK(led_stack_clear(&s, "app_b"));
    CHECK(strcmp(led_stack_top(&s, 0, 1u)->source, "network") == 0);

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

static void test_system_pixels(void)
{
    led_stack_t s;
    memset(&s, 0, sizeof(s));
    led_stack_set(&s, "network", 20, ENG_LED_BLINK, ENG_LED_BLUE, ENG_LED_SYSTEM_PIXELS, 0, 0);
    /* system LEDs 0 and 2 */
    CHECK(led_stack_top(&s, 0, 0x5) != NULL && led_stack_top(&s, 2, 0x5) != NULL);
    CHECK(led_stack_top(&s, 1, 0x5) == NULL);
    /* no system LED: the layer shows nowhere */
    CHECK(led_stack_top(&s, 0, 0) == NULL);
    CHECK(led_resolve_pixels(ENG_LED_SYSTEM_PIXELS | 0x8, 0x1) == 0x9);
    CHECK(led_resolve_pixels(ENG_LED_ALL_PIXELS, 0) == ENG_LED_ALL_PIXELS);
    CHECK(led_resolve_pixels(0x2, 0x1) == 0x2);
}

static void test_roles(void)
{
    const char *const ids[] = {"tester", "frames"};
    uint8_t r[4];
    led_roles_parse("system,tester,off,frames", 4, ids, 2, r);
    CHECK(r[0] == LED_ROLE_SYSTEM && r[1] == LED_ROLE_FUNCTION && r[2] == LED_ROLE_OFF && r[3] == LED_ROLE_FUNCTION + 1);
    led_roles_parse("tester", 3, ids, 2, r);
    CHECK(r[0] == LED_ROLE_FUNCTION && r[1] == LED_ROLE_DEFAULT && r[2] == LED_ROLE_DEFAULT);
    led_roles_parse("", 2, ids, 2, r);
    CHECK(r[0] == LED_ROLE_DEFAULT && r[1] == LED_ROLE_DEFAULT);
    led_roles_parse("unknown,,system", 3, ids, 2, r);
    CHECK(r[0] == LED_ROLE_DEFAULT && r[1] == LED_ROLE_DEFAULT && r[2] == LED_ROLE_SYSTEM);
    led_roles_parse("test,testers", 2, ids, 2, r); /* no prefix matches */
    CHECK(r[0] == LED_ROLE_DEFAULT && r[1] == LED_ROLE_DEFAULT);
    led_roles_parse(NULL, 1, ids, 2, r);
    CHECK(r[0] == LED_ROLE_DEFAULT);
    const uint8_t roles[] = {LED_ROLE_SYSTEM, LED_ROLE_FUNCTION, LED_ROLE_FUNCTION, LED_ROLE_SYSTEM};
    CHECK(led_roles_mask(roles, 4, LED_ROLE_SYSTEM) == 0x9);
    CHECK(led_roles_mask(roles, 4, LED_ROLE_FUNCTION) == 0x6);
    CHECK(led_roles_mask(roles, 2, LED_ROLE_SYSTEM) == 0x1);
    CHECK(led_function_id_valid("tester") && led_function_id_valid("led_2-a"));
    CHECK(!led_function_id_valid("") && !led_function_id_valid("system") && !led_function_id_valid("off"));
    CHECK(!led_function_id_valid("Tester") && !led_function_id_valid("abcdefghijklm"));
}

int main(void)
{
    test_layers();
    test_system_pixels();
    test_roles();
    test_patterns();
    test_scale();
    if (failures == 0) {
        printf("led_logic: all tests passed\n");
    }
    return failures == 0 ? 0 : 1;
}
