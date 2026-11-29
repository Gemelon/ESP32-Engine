/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Platform-independent update rules: versions, URLs and the update
 * manifest. Host-tested (tests/host/test_ota_policy.c).
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ENG_OTA_URL_MAX 256
#define ENG_OTA_VERSION_MAX 32
#define ENG_OTA_NOTES_MAX 256
#define ENG_OTA_MANIFEST_MAX 2048

typedef struct {
    char version[ENG_OTA_VERSION_MAX];
    char url[ENG_OTA_URL_MAX];   /**< absolute image URL, same origin as the manifest */
    char notes[ENG_OTA_NOTES_MAX];
    uint32_t size;
    uint8_t sha256[32];
} eng_ota_candidate_t;

/** Strict "MAJOR.MINOR.PATCH" without leading zeros. */
bool eng_ota_version_parse(const char *text, uint32_t parts[3]);

/**
 * Lenient parse for the running firmware: an optional leading 'v' and a
 * suffix after '-' or '+' (as produced by `git describe`) are ignored.
 */
bool eng_ota_version_parse_running(const char *text, uint32_t parts[3]);

/**
 * True when `candidate` (strict) is newer than `running` (lenient). When
 * the running version cannot be parsed, any different valid candidate counts
 * as newer.
 */
bool eng_ota_version_newer(const char *candidate, const char *running);

/** http(s)://host[:port]/path without credentials, fragments or spaces. */
bool eng_ota_url_valid(const char *url, bool allow_http);

/**
 * Resolves the image URL of a manifest entry: either a plain file name in
 * the manifest's folder or an absolute URL with the manifest's origin.
 */
bool eng_ota_image_url(const char *manifest_url, const char *url, bool allow_http, char *out,
                       size_t out_len);

/**
 * Parses and checks an update manifest:
 * {"project", "target", "version", "url", "size", "sha256", "notes"?}.
 * Unknown keys are ignored. Returns false for anything invalid or for a
 * different project or target.
 */
bool eng_ota_manifest_parse(const char *body, size_t len, const char *manifest_url, bool allow_http,
                            const char *project, const char *target, uint32_t max_size,
                            eng_ota_candidate_t *out);
