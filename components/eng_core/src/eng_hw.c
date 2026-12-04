/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Maker mode (CONFIG_ENG_MAKER_MODE). On the first start a strapping GPIO
 * tells an original board (factory) from a self-built device (maker). In
 * the maker mode no module drives a GPIO until the user has entered the
 * hardware on the Hardware page and saved "Configuration active".
 */

#include <string.h>

#include "driver/gpio.h"
#include "eng_core_internal.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "sdkconfig.h"
#include "soc/gpio_periph.h"
#include "soc/soc_caps.h"

static eng_hw_mode_t mode = ENG_HW_FIXED;
static bool active = true; /* for this run, fixed at the start */

#if CONFIG_ENG_MAKER_MODE

static const char *TAG = "eng_hw";
static const char *MODULE = "hardware";

static const char *const mode_options[] = {"", "factory", "maker", NULL};

static const eng_setting_def_t settings[] = {
    ENG_SETTING_ENUM("mode", "Hardware mode", NULL, mode_options, "", ENG_SETTING_F_HIDDEN),
    ENG_SETTING_BOOL("active", "Configuration active", NULL, false, ENG_SETTING_F_HIDDEN),
};

/* Factory only when the pin is driven high from outside: it reads high with
 * the pull-down and with the pull-up. Low, open or changing reads: maker. The
 * pin is only read, never driven, and left as an input without pulls. */
static bool strap_says_factory(int gpio)
{
    if (gpio < 0 || !GPIO_IS_VALID_GPIO(gpio)) {
        return false;
    }
    gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << gpio,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    int high = 0;
    for (int pass = 0; pass < 2; ++pass) {
        if (gpio_config(&cfg) != ESP_OK) {
            return false;
        }
        esp_rom_delay_us(200);
        for (int i = 0; i < 5; ++i) {
            high += gpio_get_level(gpio);
            esp_rom_delay_us(50);
        }
        cfg.pull_down_en = GPIO_PULLDOWN_DISABLE;
        cfg.pull_up_en = GPIO_PULLUP_ENABLE;
    }
    cfg.pull_up_en = GPIO_PULLUP_DISABLE;
    gpio_config(&cfg);
    return high == 10;
}

esp_err_t eng_hw_init(void)
{
    esp_err_t err = eng_settings_register(MODULE, settings, ENG_ARRAY_SIZE(settings));
    if (err != ESP_OK) {
        return err;
    }
    char saved[12];
    eng_settings_get_str(MODULE, "mode", saved, sizeof(saved));
    if (saved[0] == '\0') {
        /* First start (or after a factory reset): ask the strapping pin once. */
        const bool factory = strap_says_factory(CONFIG_ENG_MAKER_MODE_GPIO);
        strcpy(saved, factory ? "factory" : "maker");
        err = eng_settings_set_str(MODULE, "mode", saved);
        if (err == ESP_OK) {
            err = eng_settings_set_bool(MODULE, "active", factory);
        }
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Cannot store the hardware mode: %s", esp_err_to_name(err));
        }
        ESP_LOGW(TAG, "First start: GPIO %d selects the %s mode", CONFIG_ENG_MAKER_MODE_GPIO, saved);
    }
    mode = strcmp(saved, "factory") == 0 ? ENG_HW_FACTORY : ENG_HW_MAKER;
    active = mode == ENG_HW_FACTORY || eng_settings_get_bool(MODULE, "active");
    if (mode == ENG_HW_MAKER && !active) {
        ESP_LOGW(TAG, "Maker mode: hardware not set up. No GPIO is used; set it up on the Hardware page.");
    } else {
        ESP_LOGI(TAG, "%s mode, hardware active", mode == ENG_HW_MAKER ? "Maker" : "Factory");
    }
    return ESP_OK;
}

bool eng_hw_active_saved(void)
{
    return mode != ENG_HW_MAKER || eng_settings_get_bool(MODULE, "active");
}

esp_err_t eng_hw_set_active(bool on)
{
    if (mode != ENG_HW_MAKER) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (on && eng_hw_check(NULL, 0) > 0) {
        return ESP_ERR_INVALID_STATE;
    }
    return eng_settings_set_bool(MODULE, "active", on);
}

#else

esp_err_t eng_hw_init(void)
{
    return ESP_OK;
}

bool eng_hw_active_saved(void)
{
    return true;
}

esp_err_t eng_hw_set_active(bool on)
{
    (void)on;
    return ESP_ERR_NOT_SUPPORTED;
}

#endif

eng_hw_mode_t eng_hw_mode(void)
{
    return mode;
}

bool eng_hw_active(void)
{
    return active;
}

bool eng_hw_use_defaults(void)
{
    return mode != ENG_HW_MAKER;
}

/* ---- GPIO check ------------------------------------------------------------------ */

/* Would the module run with the saved settings? */
static bool will_run(const eng_module_t *m)
{
    if (m->state == ENG_MODULE_UNAVAILABLE) {
        return false;
    }
    return !m->can_disable || eng_settings_get_bool(m->name, "enabled");
}

/* Modules without a `pins` callback: every GPIO setting of the module. */
static void setting_pins(const eng_module_t *m, eng_pins_t *pins)
{
    eng_setting_ref_t ref;
    for (size_t i = 0; eng_settings_at(i, &ref); ++i) {
        if (strcmp(ref.module, m->name) == 0 && (ref.def->flags & ENG_SETTING_F_GPIO) == ENG_SETTING_F_GPIO) {
            eng_pins_add(pins, eng_settings_get_int(m->name, ref.def->key), ref.def->label, false);
        }
    }
}

size_t eng_hw_check(eng_pin_problem_t *out, size_t max)
{
    static eng_pins_t pins; /* about 1 KB; checks are rare and come from one task */
    memset(&pins, 0, sizeof(pins));
    for (size_t i = 0; i < eng_module_count(); ++i) {
        const eng_module_t *m = eng_module_at(i);
        if (m == NULL || !will_run(m)) {
            continue;
        }
        pins.module = m->title ? m->title : m->name;
        if (m->pins) {
            m->pins(&pins);
        } else {
            setting_pins(m, &pins);
        }
    }
#ifdef CONFIG_ENG_MAKER_MODE_RESERVED_GPIOS
    const uint64_t reserved = eng_pins_parse_mask(CONFIG_ENG_MAKER_MODE_RESERVED_GPIOS);
#else
    const uint64_t reserved = 0;
#endif
    return eng_pins_check(&pins, SOC_GPIO_VALID_GPIO_MASK, reserved, out, max);
}
