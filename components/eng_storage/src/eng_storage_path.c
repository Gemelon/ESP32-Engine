/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_storage_path.h"

#include <stdio.h>
#include <string.h>

#define NAME_MAX_BYTES 255

static bool name_char_ok(unsigned char c)
{
    return c >= 0x20 && c != 0x7f && c != '\\' && c != ':' && c != '*' && c != '?' &&
           c != '"' && c != '<' && c != '>' && c != '|';
}

bool eng_storage_name_valid(const char *name)
{
    if (name == NULL || name[0] == '\0' || strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
        return false;
    }
    size_t len = 0;
    for (const unsigned char *c = (const unsigned char *)name; *c; ++c, ++len) {
        if (*c == '/' || !name_char_ok(*c)) {
            return false;
        }
    }
    /* Leading/trailing spaces and trailing dots cause trouble on FAT. */
    return len <= NAME_MAX_BYTES && name[0] != ' ' && name[len - 1] != ' ' && name[len - 1] != '.';
}

bool eng_storage_path_normalize(const char *in, char *out, size_t len)
{
    if (in == NULL || out == NULL || len == 0) {
        return false;
    }
    size_t n = 0;
    out[0] = '\0';
    const char *p = in;
    while (*p) {
        while (*p == '/') {
            ++p;
        }
        if (*p == '\0') {
            break;
        }
        const char *start = p;
        while (*p && *p != '/') {
            ++p;
        }
        const size_t seg = (size_t)(p - start);
        if (seg > NAME_MAX_BYTES) {
            return false;
        }
        char name[NAME_MAX_BYTES + 1];
        memcpy(name, start, seg);
        name[seg] = '\0';
        if (!eng_storage_name_valid(name)) {
            return false;
        }
        const size_t need = (n ? 1 : 0) + seg;
        if (n + need + 1 > len) {
            return false;
        }
        if (n) {
            out[n++] = '/';
        }
        memcpy(out + n, name, seg);
        n += seg;
        out[n] = '\0';
    }
    return true;
}

bool eng_storage_path_join(const char *root, const char *rel, char *out, size_t len)
{
    if (root == NULL || rel == NULL || out == NULL) {
        return false;
    }
    const int written = rel[0] ? snprintf(out, len, "%s/%s", root, rel) : snprintf(out, len, "%s", root);
    return written >= 0 && (size_t)written < len;
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool eng_storage_url_decode(const char *in, char *out, size_t len)
{
    if (in == NULL || out == NULL || len == 0) {
        return false;
    }
    size_t n = 0;
    for (const char *p = in; *p; ++p) {
        char c = *p;
        if (c == '+') {
            c = ' ';
        } else if (c == '%') {
            const int hi = hex_value(p[1]);
            const int lo = hi < 0 ? -1 : hex_value(p[2]);
            if (lo < 0) {
                return false;
            }
            c = (char)(hi * 16 + lo);
            if (c == '\0') {
                return false;
            }
            p += 2;
        }
        if (n + 1 >= len) {
            return false;
        }
        out[n++] = c;
    }
    out[n] = '\0';
    return true;
}
