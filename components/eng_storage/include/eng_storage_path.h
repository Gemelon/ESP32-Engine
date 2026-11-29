/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Path helpers for storage clients (platform-independent, host-tested).
 * Use them to validate user-supplied paths before touching the file system.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>

/**
 * Normalizes a relative path inside a storage medium.
 * Accepts "", "/", "a/b", "/a//b/" and returns "" or "a/b".
 * Rejects "..", ".", backslashes, control characters and names longer than
 * 255 bytes. Returns false when the path is not allowed or does not fit.
 */
bool eng_storage_path_normalize(const char *in, char *out, size_t len);

/** Joins a mount point and a normalized relative path. */
bool eng_storage_path_join(const char *root, const char *rel, char *out, size_t len);

/** True when `name` is a valid single file or directory name. */
bool eng_storage_name_valid(const char *name);

/**
 * Decodes URL percent-encoding and '+' (as space) into `out`.
 * Returns false on malformed escapes, NUL bytes or overflow.
 */
bool eng_storage_url_decode(const char *in, char *out, size_t len);
