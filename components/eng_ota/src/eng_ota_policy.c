/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_ota_policy.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"

static const char *parse_number(const char *p, uint32_t *value)
{
    const char *start = p;
    uint32_t v = 0;
    while (*p >= '0' && *p <= '9') {
        const uint32_t digit = (uint32_t)(*p - '0');
        if (v > (UINT32_MAX - digit) / 10) {
            return NULL;
        }
        v = v * 10 + digit;
        ++p;
    }
    if (p == start || (p - start > 1 && *start == '0')) {
        return NULL;
    }
    *value = v;
    return p;
}

static const char *parse_triple(const char *p, uint32_t parts[3])
{
    for (int i = 0; i < 3; ++i) {
        p = parse_number(p, &parts[i]);
        if (p == NULL) {
            return NULL;
        }
        if (i < 2 && *p++ != '.') {
            return NULL;
        }
    }
    return p;
}

bool eng_ota_version_parse(const char *text, uint32_t parts[3])
{
    if (text == NULL || strlen(text) >= ENG_OTA_VERSION_MAX) {
        return false;
    }
    const char *end = parse_triple(text, parts);
    return end != NULL && *end == '\0';
}

bool eng_ota_version_parse_running(const char *text, uint32_t parts[3])
{
    if (text == NULL) {
        return false;
    }
    if (*text == 'v' || *text == 'V') {
        ++text;
    }
    const char *end = parse_triple(text, parts);
    return end != NULL && (*end == '\0' || *end == '-' || *end == '+');
}

bool eng_ota_version_newer(const char *candidate, const char *running)
{
    uint32_t a[3], b[3];
    if (!eng_ota_version_parse(candidate, a)) {
        return false;
    }
    if (!eng_ota_version_parse_running(running, b)) {
        return running == NULL || strcmp(candidate, running) != 0;
    }
    for (int i = 0; i < 3; ++i) {
        if (a[i] != b[i]) {
            return a[i] > b[i];
        }
    }
    return false;
}

/* Length of "scheme://host[:port]" or 0 when invalid. */
static size_t origin_len(const char *url, bool allow_http)
{
    size_t scheme;
    if (strncmp(url, "https://", 8) == 0) {
        scheme = 8;
    } else if (allow_http && strncmp(url, "http://", 7) == 0) {
        scheme = 7;
    } else {
        return 0;
    }
    const char *host = url + scheme;
    const char *end = host;
    while (*end && *end != '/') {
        const char c = *end;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
              c == '-' || c == ':' || c == '[' || c == ']')) {
            return 0; /* no credentials ('@'), spaces or other characters in the host */
        }
        ++end;
    }
    if (end == host || host[0] == ':' || host[0] == '.') {
        return 0;
    }
    return (size_t)(end - url);
}

bool eng_ota_url_valid(const char *url, bool allow_http)
{
    if (url == NULL || strlen(url) >= ENG_OTA_URL_MAX) {
        return false;
    }
    const size_t origin = origin_len(url, allow_http);
    if (origin == 0 || url[origin] != '/') {
        return false;
    }
    for (const unsigned char *p = (const unsigned char *)url + origin; *p; ++p) {
        if (*p <= 32 || *p >= 127 || *p == '#' || *p == '\\') {
            return false;
        }
    }
    const char *path = url + origin;
    return strstr(path, "/../") == NULL && strstr(path, "/./") == NULL &&
           (strlen(path) < 3 || strcmp(path + strlen(path) - 3, "/..") != 0);
}

static bool file_name_valid(const char *name)
{
    if (name[0] == '\0' || name[0] == '.' || strlen(name) > 96) {
        return false;
    }
    for (const char *c = name; *c; ++c) {
        if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '.' ||
              *c == '-' || *c == '_')) {
            return false;
        }
    }
    return true;
}

bool eng_ota_image_url(const char *manifest_url, const char *url, bool allow_http, char *out,
                       size_t out_len)
{
    if (!eng_ota_url_valid(manifest_url, allow_http) || url == NULL) {
        return false;
    }
    int n;
    if (strchr(url, '/') == NULL) {
        if (!file_name_valid(url)) {
            return false;
        }
        const char *slash = strrchr(manifest_url, '/'); /* exists: the path starts with '/' */
        const char *query = strchr(manifest_url, '?');
        if (query != NULL && query < slash) {
            return false;
        }
        n = snprintf(out, out_len, "%.*s/%s", (int)(slash - manifest_url), manifest_url, url);
    } else {
        const size_t origin = origin_len(manifest_url, allow_http);
        if (!eng_ota_url_valid(url, allow_http) || strncmp(url, manifest_url, origin) != 0 ||
            url[origin] != '/') {
            return false; /* other server */
        }
        n = snprintf(out, out_len, "%s", url);
    }
    return n > 0 && (size_t)n < out_len && eng_ota_url_valid(out, allow_http);
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static const char *json_string(const cJSON *root, const char *key)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
    return cJSON_IsString(item) ? item->valuestring : NULL;
}

bool eng_ota_manifest_parse(const char *body, size_t len, const char *manifest_url, bool allow_http,
                            const char *project, const char *target, uint32_t max_size,
                            eng_ota_candidate_t *out)
{
    if (body == NULL || len == 0 || len > ENG_OTA_MANIFEST_MAX || memchr(body, '\0', len) != NULL) {
        return false;
    }
    cJSON *root = cJSON_ParseWithLength(body, len);
    bool ok = cJSON_IsObject(root);
    const char *p = ok ? json_string(root, "project") : NULL;
    const char *t = ok ? json_string(root, "target") : NULL;
    const char *v = ok ? json_string(root, "version") : NULL;
    const char *u = ok ? json_string(root, "url") : NULL;
    const char *h = ok ? json_string(root, "sha256") : NULL;
    const cJSON *notes = ok ? cJSON_GetObjectItemCaseSensitive(root, "notes") : NULL;
    const cJSON *size = ok ? cJSON_GetObjectItemCaseSensitive(root, "size") : NULL;
    ok = p && t && v && u && h && cJSON_IsNumber(size) && strcmp(p, project) == 0 &&
         strcmp(t, target) == 0 && eng_ota_version_parse(v, (uint32_t[3]){0}) && strlen(h) == 64 &&
         (notes == NULL || (cJSON_IsString(notes) && strlen(notes->valuestring) < ENG_OTA_NOTES_MAX));
    if (ok) {
        const double s = size->valuedouble;
        ok = isfinite(s) && s >= 1 && s <= (double)max_size && floor(s) == s;
    }
    eng_ota_candidate_t c = {0};
    c.generation = 1;
    const cJSON *generation = ok ? cJSON_GetObjectItemCaseSensitive(root, "generation") : NULL;
    if (ok && generation != NULL) {
        const double g = cJSON_IsNumber(generation) ? generation->valuedouble : 0;
        ok = isfinite(g) && g >= 1 && g <= ENG_OTA_GENERATION_MAX && floor(g) == g;
        c.generation = ok ? (uint32_t)g : 1;
    }
    const cJSON *install = ok ? cJSON_GetObjectItemCaseSensitive(root, "install_url") : NULL;
    if (ok && install != NULL) {
        ok = cJSON_IsString(install) &&
             (install->valuestring[0] == '\0' || eng_ota_url_valid(install->valuestring, allow_http));
        if (ok) {
            snprintf(c.install_url, sizeof(c.install_url), "%s", install->valuestring);
        }
    }
    if (ok) {
        ok = eng_ota_image_url(manifest_url, u, allow_http, c.url, sizeof(c.url));
    }
    for (int i = 0; ok && i < 32; ++i) {
        const int hi = hex_value(h[2 * i]), lo = hex_value(h[2 * i + 1]);
        ok = hi >= 0 && lo >= 0;
        c.sha256[i] = (uint8_t)((hi << 4) | lo);
    }
    if (ok) {
        c.size = (uint32_t)size->valuedouble;
        snprintf(c.version, sizeof(c.version), "%s", v);
        snprintf(c.notes, sizeof(c.notes), "%s", notes ? notes->valuestring : "");
        *out = c;
    }
    cJSON_Delete(root);
    return ok;
}

uint32_t eng_ota_image_generation(const eng_ota_image_info_t *info)
{
    if (info == NULL || info->magic != ENG_OTA_IMAGE_INFO_MAGIC || info->generation == 0) {
        return 1;
    }
    return info->generation;
}

bool eng_ota_generation_url(const char *manifest_url, uint32_t generation, char *out, size_t out_len)
{
    if (manifest_url == NULL || generation < 1 || generation > ENG_OTA_GENERATION_MAX) {
        return false;
    }
    const char *query = strchr(manifest_url, '?');
    const size_t path_len = query ? (size_t)(query - manifest_url) : strlen(manifest_url);
    if (path_len < 6 || strncmp(manifest_url + path_len - 5, ".json", 5) != 0 ||
        manifest_url[path_len - 6] == '/') {
        return false;
    }
    const int n = snprintf(out, out_len, "%.*s-g%u.json%s", (int)(path_len - 5), manifest_url,
                           (unsigned)generation, query ? query : "");
    return n > 0 && (size_t)n < out_len;
}
