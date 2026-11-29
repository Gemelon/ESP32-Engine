/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * eng_log: debug log in the web interface ("Administration -> Debug").
 *
 * Mirrors the ESP-IDF log output into a ring buffer, so a device can be
 * diagnosed over Wi-Fi without USB. Off by default (setting "enabled");
 * when off, the buffer is released and the log output is untouched.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ENG_LOG_LINE_MAX 159

/** True while lines are captured. */
bool eng_log_capturing(void);

/** Clears the buffer. */
void eng_log_clear(void);

/**
 * Reads the first buffered line with a sequence number >= `wanted`.
 * Returns false when there is none. `seq` receives the line's number.
 */
bool eng_log_read(uint32_t wanted, uint32_t *seq, char *text, size_t capacity);

/** Sequence numbers: oldest buffered line and the next line to come. */
void eng_log_cursor(uint32_t *first, uint32_t *next);

/** Chunks lost because the buffer was being read at that moment. */
uint32_t eng_log_dropped(void);

#ifdef __cplusplus
}
#endif
