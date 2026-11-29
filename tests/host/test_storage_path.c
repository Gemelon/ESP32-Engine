/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Host tests for the storage path helpers (security-relevant).
 */

#include <stdio.h>
#include <string.h>

#include "eng_storage_path.h"

static int failures;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
            ++failures;                                                   \
        }                                                                 \
    } while (0)

static bool norm(const char *in, const char *expect)
{
    char out[64];
    const bool ok = eng_storage_path_normalize(in, out, sizeof(out));
    if (expect == NULL) {
        return !ok;
    }
    return ok && strcmp(out, expect) == 0;
}

int main(void)
{
    CHECK(norm("", ""));
    CHECK(norm("/", ""));
    CHECK(norm("languages/de.json", "languages/de.json"));
    CHECK(norm("//a///b/", "a/b"));
    CHECK(norm("Mein Ordner/Datei äöü.txt", "Mein Ordner/Datei äöü.txt"));
    CHECK(norm("..", NULL));
    CHECK(norm("a/../b", NULL));
    CHECK(norm("a/./b", NULL));
    CHECK(norm("a\\b", NULL));
    CHECK(norm("a/b\n", NULL));
    CHECK(norm("a/ lead", NULL));
    CHECK(norm("a/trail.", NULL));
    CHECK(norm("c:/x", NULL));
    {
        char small[4];
        CHECK(!eng_storage_path_normalize("abcd", small, sizeof(small)));
    }

    CHECK(eng_storage_name_valid("de.json"));
    CHECK(!eng_storage_name_valid(""));
    CHECK(!eng_storage_name_valid("a/b"));
    CHECK(!eng_storage_name_valid("what?"));

    char path[64];
    CHECK(eng_storage_path_join("/sd", "a/b", path, sizeof(path)) && strcmp(path, "/sd/a/b") == 0);
    CHECK(eng_storage_path_join("/sd", "", path, sizeof(path)) && strcmp(path, "/sd") == 0);
    CHECK(!eng_storage_path_join("/sd", "0123456789012345678901234567890123456789012345678901234567890", path, sizeof(path)));

    char dec[32];
    CHECK(eng_storage_url_decode("a%20b+c%2Fd", dec, sizeof(dec)) && strcmp(dec, "a b c/d") == 0);
    CHECK(eng_storage_url_decode("%C3%A4", dec, sizeof(dec)) && strcmp(dec, "\xc3\xa4") == 0);
    CHECK(!eng_storage_url_decode("%2", dec, sizeof(dec)));
    CHECK(!eng_storage_url_decode("%zz", dec, sizeof(dec)));
    CHECK(!eng_storage_url_decode("%00", dec, sizeof(dec)));
    {
        char tiny[3];
        CHECK(!eng_storage_url_decode("abc", tiny, sizeof(tiny)));
    }

    if (failures) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("All storage path tests passed\n");
    return 0;
}
