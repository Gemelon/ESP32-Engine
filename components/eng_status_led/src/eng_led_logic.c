/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_led_logic.h"

#include <string.h>

static bool source_valid(const char *source)
{
    return source != NULL && source[0] != '\0' && strlen(source) <= LED_SOURCE_MAX;
}

static led_layer_t *find(led_stack_t *stack, const char *source)
{
    for (unsigned i = 0; i < LED_MAX_LAYERS; ++i) {
        if (stack->layers[i].used && strcmp(stack->layers[i].source, source) == 0) {
            return &stack->layers[i];
        }
    }
    return NULL;
}

bool led_stack_set(led_stack_t *stack, const char *source, int priority, eng_led_pattern_t pattern,
                   eng_led_color_t color, uint32_t pixels, int64_t now_ms, uint32_t duration_ms)
{
    if (!source_valid(source)) {
        return false;
    }
    led_layer_t *layer = find(stack, source);
    const bool same = layer != NULL && layer->pattern == pattern && layer->priority == priority &&
                      layer->pixels == pixels && memcmp(&layer->color, &color, sizeof(color)) == 0;
    for (unsigned i = 0; layer == NULL && i < LED_MAX_LAYERS; ++i) {
        if (!stack->layers[i].used) {
            layer = &stack->layers[i];
        }
    }
    if (layer == NULL) {
        return false;
    }
    if (!same) {
        /* A changed layer starts its pattern again; repeating the same call does not. */
        memset(layer, 0, sizeof(*layer));
        layer->used = true;
        strcpy(layer->source, source);
        layer->priority = priority;
        layer->pattern = pattern;
        layer->color = color;
        layer->pixels = pixels;
        layer->since_ms = now_ms;
        layer->seq = ++stack->seq;
    }
    layer->until_ms = duration_ms ? now_ms + (int64_t)duration_ms : 0;
    return true;
}

bool led_stack_clear(led_stack_t *stack, const char *source)
{
    led_layer_t *layer = source_valid(source) ? find(stack, source) : NULL;
    if (layer == NULL) {
        return false;
    }
    layer->used = false;
    return true;
}

void led_stack_expire(led_stack_t *stack, int64_t now_ms)
{
    for (unsigned i = 0; i < LED_MAX_LAYERS; ++i) {
        led_layer_t *layer = &stack->layers[i];
        if (layer->used && layer->until_ms != 0 && now_ms >= layer->until_ms) {
            layer->used = false;
        }
    }
}

uint32_t led_resolve_pixels(uint32_t pixels, uint32_t system_mask)
{
    if (pixels == ENG_LED_ALL_PIXELS) {
        return pixels;
    }
    return (pixels & ~ENG_LED_SYSTEM_PIXELS) | ((pixels & ENG_LED_SYSTEM_PIXELS) ? system_mask : 0);
}

const led_layer_t *led_stack_top(const led_stack_t *stack, unsigned pixel, uint32_t system_mask)
{
    const led_layer_t *best = NULL;
    const uint32_t bit = pixel < 31 ? 1u << pixel : 0;
    for (unsigned i = 0; i < LED_MAX_LAYERS; ++i) {
        const led_layer_t *layer = &stack->layers[i];
        if (!layer->used || (led_resolve_pixels(layer->pixels, system_mask) & bit) == 0) {
            continue;
        }
        if (best == NULL || layer->priority > best->priority ||
            (layer->priority == best->priority && layer->seq > best->seq)) {
            best = layer;
        }
    }
    return best;
}

uint8_t led_pattern_level(eng_led_pattern_t pattern, int64_t elapsed_ms)
{
    if (elapsed_ms < 0) {
        elapsed_ms = 0;
    }
    switch (pattern) {
    case ENG_LED_ON:
        return 255;
    case ENG_LED_BLINK:
        return elapsed_ms % 1000 < 500 ? 255 : 0;
    case ENG_LED_BLINK_FAST:
        return elapsed_ms % 200 < 100 ? 255 : 0;
    case ENG_LED_PULSE: {
        /* Triangle 255 -> 20 -> 255 over 2 s, squared for a softer look. */
        const int64_t phase = elapsed_ms % 2000;
        const int64_t ramp = phase < 1000 ? 1000 - phase : phase - 1000; /* 1000..0..1000 */
        const uint32_t linear = (uint32_t)(ramp * 255 / 1000);
        const uint32_t level = linear * linear / 255;
        return (uint8_t)(level < 20 ? 20 : level);
    }
    case ENG_LED_HEARTBEAT:
        return elapsed_ms % 2000 < 80 ? 255 : 0;
    default:
        return 0;
    }
}

eng_led_color_t led_scale(eng_led_color_t color, uint8_t level, unsigned brightness_pct)
{
    if (brightness_pct > 100) {
        brightness_pct = 100;
    }
    const uint32_t factor = (uint32_t)level * brightness_pct; /* 0..25500 */
    return (eng_led_color_t){
        (uint8_t)((color.r * factor + 12750) / 25500),
        (uint8_t)((color.g * factor + 12750) / 25500),
        (uint8_t)((color.b * factor + 12750) / 25500),
    };
}

/* ---- roles ---------------------------------------------------------------------- */

bool led_function_id_valid(const char *id)
{
    const size_t len = id ? strlen(id) : 0;
    if (len == 0 || len > LED_FUNCTION_ID_MAX || strcmp(id, "off") == 0 || strcmp(id, "system") == 0) {
        return false;
    }
    for (size_t i = 0; i < len; ++i) {
        const char c = id[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            return false;
        }
    }
    return true;
}

static uint8_t role_of(const char *word, size_t len, const char *const *ids, size_t id_count)
{
    if (len == 3 && strncmp(word, "off", 3) == 0) {
        return LED_ROLE_OFF;
    }
    if (len == 6 && strncmp(word, "system", 6) == 0) {
        return LED_ROLE_SYSTEM;
    }
    for (size_t i = 0; i < id_count && i < LED_ROLE_DEFAULT - LED_ROLE_FUNCTION; ++i) {
        if (strlen(ids[i]) == len && strncmp(word, ids[i], len) == 0) {
            return (uint8_t)(LED_ROLE_FUNCTION + i);
        }
    }
    return LED_ROLE_DEFAULT;
}

void led_roles_parse(const char *text, unsigned count, const char *const *function_ids, size_t function_count,
                     uint8_t *out)
{
    const char *p = text ? text : "";
    for (unsigned i = 0; i < count; ++i) {
        const char *end = strchr(p, ',');
        const size_t len = end ? (size_t)(end - p) : strlen(p);
        out[i] = len ? role_of(p, len, function_ids, function_count) : LED_ROLE_DEFAULT;
        p = end ? end + 1 : p + len;
    }
}

uint32_t led_roles_mask(const uint8_t *roles, unsigned count, uint8_t role)
{
    uint32_t mask = 0;
    for (unsigned i = 0; i < count && i < 31; ++i) {
        if (roles[i] == role) {
            mask |= 1u << i;
        }
    }
    return mask;
}
