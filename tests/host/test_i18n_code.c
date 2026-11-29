/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>

#include "eng_i18n.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

int main(void)
{
    CHECK(eng_i18n_code_valid("de"));
    CHECK(eng_i18n_code_valid("fil"));
    CHECK(eng_i18n_code_valid("pt-br"));
    CHECK(eng_i18n_code_valid("en-custom"));
    CHECK(!eng_i18n_code_valid(""));
    CHECK(!eng_i18n_code_valid("d"));
    CHECK(!eng_i18n_code_valid("DE"));
    CHECK(!eng_i18n_code_valid("de-"));
    CHECK(!eng_i18n_code_valid("de--x"));
    CHECK(!eng_i18n_code_valid("1de"));
    CHECK(!eng_i18n_code_valid("../de"));
    CHECK(!eng_i18n_code_valid("a-very-long-code-x"));
    if (failures) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("All i18n code tests passed\n");
    return 0;
}
