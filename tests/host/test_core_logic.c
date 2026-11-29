/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Host tests for the platform-independent parts of eng_core.
 * Build and run: see tests/host/README.md
 */

#include <stdio.h>
#include <string.h>

#include "eng_order.h"
#include "eng_setting_types.h"

static int failures;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            ++failures;                                                   \
        }                                                                 \
    } while (0)

static size_t position(const size_t *order, size_t n, size_t index)
{
    for (size_t i = 0; i < n; ++i) {
        if (order[i] == index) {
            return i;
        }
    }
    return (size_t)-1;
}

static void test_order_dependencies_first(void)
{
    static const char *const web_deps[] = {"network", NULL};
    static const char *const skins_deps[] = {"web", "storage", NULL};
    const eng_order_node_t nodes[] = {
        {"skins", skins_deps}, {"web", web_deps}, {"storage", NULL}, {"network", NULL},
    };
    size_t order[4];
    eng_order_result_t result[4];
    uint8_t scratch[4];
    const size_t n = eng_order_resolve(nodes, 4, order, result, scratch);
    CHECK(n == 4);
    CHECK(position(order, n, 3) < position(order, n, 1)); /* network before web */
    CHECK(position(order, n, 1) < position(order, n, 0)); /* web before skins */
    CHECK(position(order, n, 2) < position(order, n, 0)); /* storage before skins */
}

static void test_order_missing_and_transitive(void)
{
    static const char *const ota_deps[] = {"network", NULL};
    static const char *const ui_deps[] = {"ota", NULL};
    const eng_order_node_t nodes[] = {{"ota", ota_deps}, {"ota_web", ui_deps}, {"web", NULL}};
    size_t order[3];
    eng_order_result_t result[3];
    uint8_t scratch[3];
    const size_t n = eng_order_resolve(nodes, 3, order, result, scratch);
    CHECK(n == 1);
    CHECK(order[0] == 2);
    CHECK(result[0] == ENG_ORDER_MISSING_DEPENDENCY);
    CHECK(result[1] == ENG_ORDER_MISSING_DEPENDENCY);
    CHECK(result[2] == ENG_ORDER_OK);
}

static void test_order_cycle_and_duplicate(void)
{
    static const char *const a_deps[] = {"b", NULL};
    static const char *const b_deps[] = {"a", NULL};
    static const char *const c_deps[] = {"a", NULL};
    static const char *const self_deps[] = {"self", NULL};
    const eng_order_node_t nodes[] = {
        {"a", a_deps}, {"b", b_deps}, {"c", c_deps}, {"d", NULL}, {"d", NULL}, {"self", self_deps},
    };
    size_t order[6];
    eng_order_result_t result[6];
    uint8_t scratch[6];
    const size_t n = eng_order_resolve(nodes, 6, order, result, scratch);
    CHECK(n == 1);
    CHECK(order[0] == 3);
    CHECK(result[0] == ENG_ORDER_CYCLE);
    CHECK(result[1] == ENG_ORDER_CYCLE);
    CHECK(result[2] == ENG_ORDER_MISSING_DEPENDENCY);
    CHECK(result[4] == ENG_ORDER_DUPLICATE);
    CHECK(result[5] == ENG_ORDER_CYCLE);
}

static bool no_spaces(const char *v)
{
    return strchr(v, ' ') == NULL;
}

static void test_settings_validation(void)
{
    static const char *const modes[] = {"fallback", "always", NULL};
    const eng_setting_def_t b = ENG_SETTING_BOOL("login", "Login", NULL, true, 0);
    const eng_setting_def_t i = ENG_SETTING_INT("hours", "Hours", NULL, 24, 1, 720, 0);
    const eng_setting_def_t s = ENG_SETTING_STRING("ssid", "SSID", NULL, "", 0, 32, 0);
    const eng_setting_def_t e = ENG_SETTING_ENUM("ap_mode", "AP", NULL, modes, "fallback", 0);
    eng_setting_def_t v = ENG_SETTING_STRING("host", "Host", NULL, "abc", 1, 10, 0);
    v.validate = no_spaces;

    CHECK(eng_setting_def_valid(&b));
    CHECK(eng_setting_def_valid(&i));
    CHECK(eng_setting_def_valid(&s));
    CHECK(eng_setting_def_valid(&e));
    CHECK(eng_setting_def_valid(&v));

    const eng_setting_def_t bad_key = ENG_SETTING_BOOL("Bad-Key", "x", NULL, false, 0);
    const eng_setting_def_t long_key = ENG_SETTING_BOOL("a_very_long_key_x", "x", NULL, false, 0);
    const eng_setting_def_t bad_default = ENG_SETTING_INT("n", "n", NULL, 0, 1, 5, 0);
    const eng_setting_def_t bad_enum = ENG_SETTING_ENUM("m", "m", NULL, modes, "never", 0);
    CHECK(!eng_setting_def_valid(&bad_key));
    CHECK(!eng_setting_def_valid(&long_key));
    CHECK(!eng_setting_def_valid(&bad_default));
    CHECK(!eng_setting_def_valid(&bad_enum));

    int32_t out = -1;
    CHECK(eng_setting_parse_int(&b, "true", &out) && out == 1);
    CHECK(eng_setting_parse_int(&b, "off", &out) && out == 0);
    CHECK(!eng_setting_parse_int(&b, "2", &out));
    CHECK(eng_setting_parse_int(&i, "720", &out) && out == 720);
    CHECK(!eng_setting_parse_int(&i, "0", &out));
    CHECK(!eng_setting_parse_int(&i, "12x", &out));
    CHECK(!eng_setting_parse_int(&i, "", &out));
    CHECK(!eng_setting_parse_int(&i, "99999999999", &out));

    CHECK(eng_setting_str_valid(&s, ""));
    CHECK(eng_setting_str_valid(&s, "My WLAN"));
    CHECK(!eng_setting_str_valid(&s, "123456789012345678901234567890123"));
    CHECK(!eng_setting_str_valid(&s, "line\nbreak"));
    CHECK(eng_setting_str_valid(&e, "always"));
    CHECK(!eng_setting_str_valid(&e, "sometimes"));
    CHECK(eng_setting_str_valid(&v, "abc"));
    CHECK(!eng_setting_str_valid(&v, "a b"));
    CHECK(!eng_setting_str_valid(&v, ""));
}

int main(void)
{
    test_order_dependencies_first();
    test_order_missing_and_transitive();
    test_order_cycle_and_duplicate();
    test_settings_validation();
    if (failures) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("All host tests passed\n");
    return 0;
}
