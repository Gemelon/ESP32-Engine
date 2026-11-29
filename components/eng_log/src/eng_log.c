/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Capture: an esp_log_set_vprintf() hook, installed before app_main() so the
 * start-up messages are kept. The original output always runs first, so the
 * USB console is unchanged. The hook never blocks, allocates or logs: it
 * tries the spinlock once and drops the chunk when a reader holds it.
 */

#include "eng_log.h"

#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "sdkconfig.h"

#define LINES CONFIG_ENG_LOG_LINES

typedef struct {
    uint32_t seq;
    uint16_t len;
    char text[ENG_LOG_LINE_MAX + 1];
} entry_t;

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static entry_t *entries;
static size_t head, count;
static uint32_t next_seq = 1;
static char pending[ENG_LOG_LINE_MAX + 1];
static size_t pending_len;
static uint8_t escape; /* 0 none, 1 ESC seen, 2 inside a CSI sequence */
static volatile bool capturing;
static vprintf_like_t original;
static atomic_uint_fast32_t dropped;
static atomic_bool resync;

static void commit_locked(void)
{
    if (pending_len == 0) {
        return;
    }
    entry_t *e = &entries[(head + count) % LINES];
    e->seq = next_seq++;
    e->len = (uint16_t)pending_len;
    memcpy(e->text, pending, pending_len);
    e->text[pending_len] = '\0';
    if (count < LINES) {
        ++count;
    } else {
        head = (head + 1) % LINES;
    }
    pending_len = 0;
}

static void append(const char *data, size_t len)
{
    if (portTRY_ENTER_CRITICAL_SAFE(&lock, portMUX_TRY_LOCK) != pdPASS) {
        atomic_fetch_add(&dropped, 1);
        atomic_store(&resync, true);
        return;
    }
    if (atomic_exchange(&resync, false)) {
        pending_len = 0; /* a chunk was lost: do not merge unrelated text */
        escape = 0;
    }
    for (size_t i = 0; entries != NULL && i < len; ++i) {
        const unsigned char c = (unsigned char)data[i];
        if (escape == 1) {
            escape = c == '[' ? 2 : 0;
        } else if (escape == 2) {
            if (c >= 0x40 && c <= 0x7E) {
                escape = 0;
            }
        } else if (c == 0x1B) {
            escape = 1;
        } else if (c == '\n') {
            commit_locked();
        } else if (c != '\r' && c != '\0' && pending_len < ENG_LOG_LINE_MAX) {
            pending[pending_len++] = (char)c;
        }
    }
    portEXIT_CRITICAL_SAFE(&lock);
}

static int hook(const char *format, va_list args)
{
    va_list copy;
    va_copy(copy, args);
    const int written = original ? original(format, args) : vprintf(format, args);
    if (capturing) {
        char buf[ENG_LOG_LINE_MAX + 65];
        const int len = vsnprintf(buf, sizeof(buf), format, copy);
        if (len > 0) {
            append(buf, (size_t)len < sizeof(buf) ? (size_t)len : sizeof(buf) - 1);
        }
    }
    va_end(copy);
    return written;
}

/* Runs before app_main(); the heap is ready, NVS is not. */
static void __attribute__((constructor)) eng_log_early(void)
{
    entries = heap_caps_calloc(LINES, sizeof(entry_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (entries == NULL) {
        entries = calloc(LINES, sizeof(entry_t));
    }
    if (entries != NULL) {
        capturing = true;
        original = esp_log_set_vprintf(hook);
    }
}

/* Called by the module when it is switched off: release everything. */
void eng_log_stop(void)
{
    capturing = false;
    if (original != NULL) {
        esp_log_set_vprintf(original);
    }
    portENTER_CRITICAL(&lock);
    entry_t *old = entries;
    entries = NULL;
    head = count = pending_len = 0;
    portEXIT_CRITICAL(&lock);
    free(old);
}

bool eng_log_capturing(void)
{
    return capturing;
}

void eng_log_clear(void)
{
    portENTER_CRITICAL(&lock);
    head = count = pending_len = 0;
    escape = 0;
    portEXIT_CRITICAL(&lock);
    atomic_store(&dropped, 0);
}

uint32_t eng_log_dropped(void)
{
    return (uint32_t)atomic_load(&dropped);
}

void eng_log_cursor(uint32_t *first, uint32_t *next)
{
    portENTER_CRITICAL(&lock);
    const uint32_t n = next_seq;
    const uint32_t f = entries != NULL && count > 0 ? entries[head].seq : n;
    portEXIT_CRITICAL(&lock);
    if (first) *first = f;
    if (next) *next = n;
}

bool eng_log_read(uint32_t wanted, uint32_t *seq, char *text, size_t capacity)
{
    bool found = false;
    portENTER_CRITICAL(&lock);
    if (entries != NULL && count > 0 && capacity > 0) {
        const uint32_t first = entries[head].seq;
        const uint32_t target = wanted > first ? wanted : first;
        if (target < next_seq) {
            const entry_t *e = &entries[(head + (size_t)(target - first)) % LINES];
            const size_t len = e->len < capacity ? e->len : capacity - 1;
            memcpy(text, e->text, len);
            text[len] = '\0';
            *seq = e->seq;
            found = true;
        }
    }
    portEXIT_CRITICAL(&lock);
    return found;
}
