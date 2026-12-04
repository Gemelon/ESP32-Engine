/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_status_led.h"

#include <string.h>

#include "eng_core.h"
#include "eng_led_logic.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "driver/gpio.h"
#include "driver/rmt_encoder.h"
#include "driver/rmt_tx.h"
#include "soc/soc_caps.h"

/* LED type, GPIO and polarity are hardware settings (sdkconfig values are
 * the defaults; changeable in the maker mode). Both drivers are built in. */
#define MAX_PIXELS ENG_LED_MAX_PIXELS
#if CONFIG_ENG_STATUS_LED_GPIO_LED
#define DEFAULT_TYPE "gpio"
#elif CONFIG_ENG_STATUS_LED_SK6812_RGBW
#define DEFAULT_TYPE "sk6812"
#else
#define DEFAULT_TYPE "ws2812"
#endif
#if defined(CONFIG_ENG_STATUS_LED_ACTIVE_LOW) && CONFIG_ENG_STATUS_LED_ACTIVE_LOW
#define DEFAULT_ACTIVE_LOW true
#else
#define DEFAULT_ACTIVE_LOW false
#endif

typedef enum { TYPE_WS2812, TYPE_SK6812, TYPE_GPIO } led_type_t;
static led_type_t led_type = TYPE_WS2812;
static int led_gpio = -1;
static bool active_low;

static const char *TAG = "eng_status_led";
static const char *MODULE = "led";

#define FRAME_MS 40
#define BLIP_MS 60
#ifdef CONFIG_ENG_STATUS_LED_SYSTEM_PIXELS
#define DEFAULT_SYSTEM_PIXELS ((uint32_t)CONFIG_ENG_STATUS_LED_SYSTEM_PIXELS)
#else
#define DEFAULT_SYSTEM_PIXELS 1u
#endif
#ifdef CONFIG_ENG_STATUS_LED_COUNT
#define DEFAULT_COUNT CONFIG_ENG_STATUS_LED_COUNT
#else
#define DEFAULT_COUNT 1
#endif
#define SYSTEM_PIXELS ENG_LED_SYSTEM_PIXELS

/* Layers can be set from any task, also before the module starts. */
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static led_stack_t stack;
static int64_t blip_until[MAX_PIXELS];
static eng_led_color_t blip_color[MAX_PIXELS];

/* Roles: what each LED shows (setting "roles"). Guarded by `mux`. */
static unsigned pixel_count = DEFAULT_COUNT;
static uint8_t roles[MAX_PIXELS];
static uint32_t system_mask = DEFAULT_SYSTEM_PIXELS;
static struct {
    const char *id;
    const char *title;
    uint32_t default_pixels;
} functions[ENG_LED_MAX_FUNCTIONS];
static size_t function_count;
static bool started;

static unsigned brightness = 30;
static TaskHandle_t task;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

/* ---- public API -------------------------------------------------------------- */

esp_err_t eng_status_led_set(const char *source, int priority, eng_led_pattern_t pattern, eng_led_color_t color,
                             uint32_t pixels, uint32_t duration_ms)
{
    taskENTER_CRITICAL(&mux);
    const bool ok = led_stack_set(&stack, source, priority, pattern, color, pixels, now_ms(), duration_ms);
    taskEXIT_CRITICAL(&mux);
    return ok ? ESP_OK : ESP_ERR_INVALID_ARG;
}

esp_err_t eng_status_led_clear(const char *source)
{
    taskENTER_CRITICAL(&mux);
    const bool ok = led_stack_clear(&stack, source);
    taskEXIT_CRITICAL(&mux);
    return ok ? ESP_OK : ESP_ERR_NOT_FOUND;
}

void eng_status_led_blip(uint32_t pixels, eng_led_color_t color)
{
    const int64_t until = now_ms() + BLIP_MS;
    taskENTER_CRITICAL(&mux);
    pixels = led_resolve_pixels(pixels, system_mask);
    for (unsigned i = 0; i < MAX_PIXELS; ++i) {
        if (pixels & (1u << i)) {
            blip_until[i] = until;
            blip_color[i] = color;
        }
    }
    taskEXIT_CRITICAL(&mux);
}

size_t eng_status_led_count(void)
{
    return pixel_count;
}

static led_type_t read_type(void)
{
    char text[8];
    eng_settings_get_str(MODULE, "type", text, sizeof(text));
    return strcmp(text, "gpio") == 0 ? TYPE_GPIO : strcmp(text, "sk6812") == 0 ? TYPE_SK6812 : TYPE_WS2812;
}

size_t eng_status_led_max_count(void)
{
    return read_type() == TYPE_GPIO ? 1 : MAX_PIXELS;
}

/* Reads "count" and "roles" and works out the pixel masks. Pixels without a
 * saved role take the first function whose default covers them, else
 * "System" when CONFIG_ENG_STATUS_LED_SYSTEM_PIXELS covers them, else "Off". */
static void apply_roles(void)
{
    char text[ENG_SETTING_STRING_LIMIT + 1] = "";
    int32_t count = eng_settings_get_int(MODULE, "count");
    eng_settings_get_str(MODULE, "roles", text, sizeof(text));
    if (count < 1 || count > MAX_PIXELS) {
        count = DEFAULT_COUNT;
    }
    if (read_type() == TYPE_GPIO) {
        count = 1; /* a plain LED */
    }
    taskENTER_CRITICAL(&mux);
    const char *ids[ENG_LED_MAX_FUNCTIONS];
    for (size_t i = 0; i < function_count; ++i) {
        ids[i] = functions[i].id;
    }
    pixel_count = (unsigned)count;
    led_roles_parse(text, pixel_count, ids, function_count, roles);
    for (unsigned p = 0; p < pixel_count; ++p) {
        if (roles[p] != LED_ROLE_DEFAULT) {
            continue;
        }
        roles[p] = (DEFAULT_SYSTEM_PIXELS & (1u << p)) ? LED_ROLE_SYSTEM : LED_ROLE_OFF;
        for (size_t f = 0; f < function_count; ++f) {
            if (functions[f].default_pixels & (1u << p)) {
                roles[p] = (uint8_t)(LED_ROLE_FUNCTION + f);
                break;
            }
        }
    }
    system_mask = led_roles_mask(roles, pixel_count, LED_ROLE_SYSTEM);
    taskEXIT_CRITICAL(&mux);
}

esp_err_t eng_status_led_add_function(const char *id, const char *title, uint32_t default_pixels)
{
    if (!led_function_id_valid(id) || title == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    taskENTER_CRITICAL(&mux);
    esp_err_t err = function_count < ENG_LED_MAX_FUNCTIONS ? ESP_OK : ESP_ERR_NO_MEM;
    for (size_t i = 0; err == ESP_OK && i < function_count; ++i) {
        if (strcmp(functions[i].id, id) == 0) {
            err = ESP_ERR_INVALID_STATE;
        }
    }
    if (err == ESP_OK) {
        functions[function_count].id = id;
        functions[function_count].title = title;
        functions[function_count].default_pixels = default_pixels;
        ++function_count;
    }
    taskEXIT_CRITICAL(&mux);
    if (err == ESP_OK && started) {
        apply_roles(); /* added after the start: the saved roles may name it */
    }
    return err;
}

uint32_t eng_status_led_pixels(const char *function)
{
    if (function == NULL) {
        return 0;
    }
    uint32_t mask = 0;
    taskENTER_CRITICAL(&mux);
    if (strcmp(function, "system") == 0) {
        mask = system_mask;
    }
    for (size_t i = 0; i < function_count; ++i) {
        if (strcmp(functions[i].id, function) == 0) {
            mask = led_roles_mask(roles, pixel_count, (uint8_t)(LED_ROLE_FUNCTION + i));
        }
    }
    taskEXIT_CRITICAL(&mux);
    return mask;
}

const char *eng_status_led_function_id(size_t index)
{
    return index < function_count ? functions[index].id : NULL;
}

const char *eng_status_led_function_title(size_t index)
{
    return index < function_count ? functions[index].title : NULL;
}

/* ---- output -------------------------------------------------------------------- */

static rmt_channel_handle_t channel;
static rmt_encoder_handle_t encoder;

static esp_err_t out_init(void)
{
    if (led_type == TYPE_GPIO) {
        const gpio_config_t cfg = {
            .pin_bit_mask = 1ULL << led_gpio,
            .mode = GPIO_MODE_OUTPUT,
        };
        esp_err_t err = gpio_config(&cfg);
        if (err == ESP_OK) {
            err = gpio_set_level(led_gpio, active_low);
        }
        return err;
    }
    const rmt_tx_channel_config_t cfg = {
        .gpio_num = led_gpio,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10 * 1000 * 1000, /* 0.1 us per tick */
        .mem_block_symbols = SOC_RMT_MEM_WORDS_PER_CHANNEL, /* one block: 64 or 48 */
        .trans_queue_depth = 2,
    };
    /* WS2812: 0 = 0.3 us high, 0.9 us low; 1 = 0.9 us high, 0.3 us low. The
     * reset (> 50 us low) follows naturally, frames are 40 ms apart. */
    const rmt_bytes_encoder_config_t enc = {
        .bit0 = {.level0 = 1, .duration0 = 3, .level1 = 0, .duration1 = 9},
        .bit1 = {.level0 = 1, .duration0 = 9, .level1 = 0, .duration1 = 3},
        .flags.msb_first = 1,
    };
    esp_err_t err = rmt_new_tx_channel(&cfg, &channel);
    if (err == ESP_OK) {
        err = rmt_new_bytes_encoder(&enc, &encoder);
    }
    if (err == ESP_OK) {
        err = rmt_enable(channel);
    }
    return err;
}

static esp_err_t out_show(const eng_led_color_t *pixels)
{
    if (led_type == TYPE_GPIO) {
        /* A plain LED is on when the color is bright enough at full brightness. */
        const bool on = pixels[0].r + pixels[0].g + pixels[0].b > 0;
        return gpio_set_level(led_gpio, on != active_low);
    }
    /* All supported pixels are sent; those past "count" stay dark, so a
     * shorter count also switches off LEDs that were lit before. */
    static uint8_t buf[MAX_PIXELS * 4];
    const size_t bytes_per_pixel = led_type == TYPE_SK6812 ? 4 : 3;
    esp_err_t err = rmt_tx_wait_all_done(channel, 100);
    if (err != ESP_OK) {
        return err;
    }
    for (unsigned i = 0; i < MAX_PIXELS; ++i) {
        uint8_t *p = &buf[i * bytes_per_pixel];
        p[0] = pixels[i].g; /* WS2812 and SK6812 expect green, red, blue (, white) */
        p[1] = pixels[i].r;
        p[2] = pixels[i].b;
        if (bytes_per_pixel == 4) {
            p[3] = 0;
        }
    }
    const rmt_transmit_config_t tx = {.loop_count = 0};
    return rmt_transmit(channel, encoder, buf, MAX_PIXELS * bytes_per_pixel, &tx);
}

/* ---- rendering ------------------------------------------------------------------ */

static void render(eng_led_color_t *out, int64_t now)
{
    taskENTER_CRITICAL(&mux);
    led_stack_expire(&stack, now);
    for (unsigned i = 0; i < MAX_PIXELS; ++i) {
        if (i >= pixel_count) {
            out[i] = (eng_led_color_t){0, 0, 0};
            continue;
        }
        const led_layer_t *layer = led_stack_top(&stack, i, system_mask);
        eng_led_color_t color = {0, 0, 0};
        uint8_t level = 0;
        if (layer != NULL) {
            color = layer->color;
            level = led_pattern_level(layer->pattern, now - layer->since_ms);
        }
        if (now < blip_until[i] && (layer == NULL || layer->priority < ENG_LED_PRIO_ERROR)) {
            color = blip_color[i];
            level = 255;
        }
        out[i] = led_scale(color, level, brightness);
    }
    taskEXIT_CRITICAL(&mux);
}

static void led_task(void *arg)
{
    (void)arg;
    eng_led_color_t frame[MAX_PIXELS];
    eng_led_color_t shown[MAX_PIXELS];
    memset(shown, 0xFF, sizeof(shown)); /* force the first output */
    int failures = 0;
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        render(frame, now_ms());
        if (memcmp(frame, shown, sizeof(frame)) != 0) {
            if (out_show(frame) == ESP_OK) {
                memcpy(shown, frame, sizeof(shown));
                failures = 0;
            } else if (++failures == 25) {
                ESP_LOGE(TAG, "LED output does not respond; stopped");
                task = NULL;
                vTaskDelete(NULL);
            }
        }
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(FRAME_MS));
    }
}

/* ---- engine states ---------------------------------------------------------------- */

static bool network_running, network_connected, ap_active;

static void update_network_layer(void)
{
    if (ap_active && !network_connected) {
        eng_status_led_set("network", ENG_LED_PRIO_NETWORK, ENG_LED_BLINK, ENG_LED_BLUE, SYSTEM_PIXELS, 0);
    } else if (network_running && !network_connected) {
        eng_status_led_set("network", ENG_LED_PRIO_NETWORK, ENG_LED_PULSE, ENG_LED_YELLOW, SYSTEM_PIXELS, 0);
    } else {
        eng_status_led_clear("network");
    }
}

static void apply_settings(void)
{
    const int32_t b = eng_settings_get_int(MODULE, "brightness");
    brightness = b >= 1 && b <= 100 ? (unsigned)b : 30;
    if (eng_settings_get_bool(MODULE, "normal")) {
        eng_status_led_set("normal", ENG_LED_PRIO_NORMAL, ENG_LED_ON, ENG_LED_RGB(0, 120, 0), SYSTEM_PIXELS, 0);
    } else {
        eng_status_led_clear("normal");
    }
}

/* Events are matched by the name of their base, so this module needs neither
 * eng_network nor eng_ota; without them, their events simply never arrive. */
static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (strcmp(base, "ENG_EVENT") == 0) {
        switch (id) {
        case ENG_EVENT_SYSTEM_STABLE:
            eng_status_led_clear("start");
            break;
        case ENG_EVENT_MODULE_STATE: {
            const eng_event_module_t *m = data;
            if (m->state == ENG_MODULE_FAILED) {
                eng_status_led_set("modules", ENG_LED_PRIO_ERROR, ENG_LED_BLINK, ENG_LED_RED, SYSTEM_PIXELS, 0);
            }
            if (strcmp(m->module, "network") == 0) {
                network_running = m->state == ENG_MODULE_RUNNING;
                update_network_layer();
            }
            break;
        }
        case ENG_EVENT_SETTING_CHANGED: {
            const eng_event_setting_t *s = data;
            if (strcmp(s->module, MODULE) == 0) {
                apply_roles();
                apply_settings();
            }
            break;
        }
        case ENG_EVENT_RESTARTING:
            eng_status_led_set("restart", ENG_LED_PRIO_UPDATE, ENG_LED_ON, ENG_LED_WHITE, SYSTEM_PIXELS, 0);
            break;
        case ENG_EVENT_IDENTIFY: {
            const uint32_t ms = data ? *(const uint32_t *)data : 10000;
            eng_status_led_set("identify", ENG_LED_PRIO_IDENTIFY, ENG_LED_BLINK_FAST, ENG_LED_WHITE,
                               ENG_LED_ALL_PIXELS, ms);
            break;
        }
        default:
            break;
        }
    } else if (strcmp(base, "ENG_NETWORK_EVENT") == 0) {
        /* ids from eng_network.h: CONNECTED, DISCONNECTED, AP_STARTED, AP_STOPPED */
        switch (id) {
        case 0: network_connected = true; break;
        case 1: network_connected = false; break;
        case 2: ap_active = true; break;
        case 3: ap_active = false; break;
        default: return;
        }
        update_network_layer();
    } else if (strcmp(base, "ENG_OTA_EVENT") == 0 && id == 0 && data != NULL) {
        /* eng_ota_phase_t: IDLE, CHECKING, DOWNLOADING, RECEIVING, RESTARTING, FAILED */
        switch (*(const int *)data) {
        case 2:
        case 3:
            eng_status_led_set("update", ENG_LED_PRIO_UPDATE, ENG_LED_BLINK_FAST, ENG_LED_CYAN, SYSTEM_PIXELS, 0);
            break;
        case 4:
            eng_status_led_set("update", ENG_LED_PRIO_UPDATE, ENG_LED_ON, ENG_LED_GREEN, SYSTEM_PIXELS, 0);
            break;
        case 5:
            eng_status_led_set("update", ENG_LED_PRIO_UPDATE, ENG_LED_BLINK_FAST, ENG_LED_RED, SYSTEM_PIXELS, 10000);
            break;
        default:
            eng_status_led_clear("update");
            break;
        }
    }
}

/* ---- module ------------------------------------------------------------------------ */

static const char *const type_options[] = {"ws2812", "sk6812", "gpio", NULL};

static const eng_setting_def_t settings[] = {
    ENG_SETTING_INT("brightness", "Brightness", "In percent.", 30, 1, 100, 0),
    ENG_SETTING_ENUM("type", "LED type", "ws2812: WS2812/WS2812B chain, sk6812: SK6812 RGBW chain, gpio: plain LED.",
                     type_options, DEFAULT_TYPE, ENG_SETTING_F_HARDWARE),
    ENG_SETTING_GPIO("gpio", "LED GPIO", "Data line of the chain or the plain LED.", CONFIG_ENG_STATUS_LED_GPIO),
    ENG_SETTING_BOOL("active_low", "Plain LED lights when the GPIO is low", NULL, DEFAULT_ACTIVE_LOW,
                     ENG_SETTING_F_HARDWARE),
    /* Edited in the LED list of the settings page (eng_status_led_web). */
    ENG_SETTING_INT("count", "Number of LEDs", NULL, DEFAULT_COUNT, 1, MAX_PIXELS, ENG_SETTING_F_HIDDEN),
    ENG_SETTING_STRING("roles", "LED roles", NULL, "", 0, ENG_SETTING_STRING_LIMIT, ENG_SETTING_F_HIDDEN),
    ENG_SETTING_BOOL("normal", "Light when everything is fine",
                     "Dim green while the device runs normally. Off: the LED only lights up for "
                     "other states.",
                     true, 0),
};

static esp_err_t led_init(void)
{
    esp_err_t err = eng_settings_register(MODULE, settings, ENG_ARRAY_SIZE(settings));
    /* Registered in init so that events of modules started before this one are seen. */
    if (err == ESP_OK) {
        err = esp_event_handler_register(ESP_EVENT_ANY_BASE, ESP_EVENT_ANY_ID, on_event, NULL);
    }
    if (err == ESP_OK) {
        eng_status_led_set("start", ENG_LED_PRIO_START, ENG_LED_ON, ENG_LED_RGB(90, 90, 90), SYSTEM_PIXELS, 0);
    }
    return err;
}

static esp_err_t led_start(void)
{
    started = true;
    led_type = read_type();
    led_gpio = eng_settings_get_int(MODULE, "gpio");
    active_low = eng_settings_get_bool(MODULE, "active_low");
    apply_roles();
    apply_settings();
    if (led_gpio < 0) {
        ESP_LOGI(TAG, "No status LED (GPIO -1)");
        return ESP_OK;
    }
    esp_err_t err = out_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Cannot use the LED on GPIO %d: %s", led_gpio, esp_err_to_name(err));
        return err;
    }
    if (eng_task_create(led_task, "eng_led", 3072, NULL, 2, &task) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    eng_identify_set_available();
    ESP_LOGI(TAG, "Status LED on GPIO %d (%u pixel%s)", led_gpio, pixel_count,
             pixel_count == 1 ? "" : "s");
    return ESP_OK;
}

/* Words for the overview; the source names of the engine's layers. */
static const char *layer_word(const char *source)
{
    static const struct {
        const char *source;
        const char *word;
    } words[] = {
        {"normal", ENG_TEXT("normal")},       {"start", ENG_TEXT("starting")},
        {"network", ENG_TEXT("network")},     {"modules", ENG_TEXT("error")},
        {"update", ENG_TEXT("update")},       {"restart", ENG_TEXT("restart")},
        {"identify", ENG_TEXT("identify")},
    };
    for (size_t i = 0; i < ENG_ARRAY_SIZE(words); ++i) {
        if (strcmp(source, words[i].source) == 0) {
            return words[i].word;
        }
    }
    return source; /* project layer: its own name */
}

static void led_describe(eng_status_t *st)
{
    char source[LED_SOURCE_MAX + 1] = "";
    taskENTER_CRITICAL(&mux);
    const led_layer_t *top = led_stack_top(&stack, 0, system_mask);
    if (top != NULL) {
        strcpy(source, top->source);
    }
    taskEXIT_CRITICAL(&mux);
    eng_status_add(st, "GPIO", "%d", led_gpio);
    eng_status_add(st, "Showing", "%s", source[0] ? layer_word(source) : "off");
    if (task == NULL) {
        eng_status_add(st, "Output", "%s", "failed");
    }
}

static void led_pins(eng_pins_t *pins)
{
    eng_pins_add(pins, eng_settings_get_int(MODULE, "gpio"), "LED GPIO", false);
}

static eng_module_t led_module = {
    .name = "led",
    .title = "Status LED",
    .init = led_init,
    .start = led_start,
    .describe = led_describe,
    .can_disable = true,
    .hardware = true,
    .pins = led_pins,
};
ENG_MODULE_REGISTER(led_module);
