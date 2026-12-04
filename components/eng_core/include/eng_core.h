/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * ESP32 Engine core: module registry, settings, events, status and system
 * helpers. See docs/ARCHITECTURE.md.
 */

#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_event.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "eng_pins.h"
#include "eng_version.h"
#include "eng_setting_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ENG_ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

/**
 * Marks an English text that a user interface shows and translates, for
 * example a message passed on through an API. Has no effect at run time;
 * tools/check_i18n.py collects these texts.
 */
#define ENG_TEXT(text) (text)

/* ------------------------------------------------------------------------ */
/* Status                                                                    */
/* ------------------------------------------------------------------------ */

#define ENG_STATUS_MAX_ITEMS 12
#define ENG_STATUS_LABEL_MAX 32
#define ENG_STATUS_VALUE_MAX 64

typedef struct {
    char label[ENG_STATUS_LABEL_MAX];
    char value[ENG_STATUS_VALUE_MAX];
} eng_status_item_t;

/** Filled by a module's `describe` callback. */
typedef struct {
    size_t count;
    eng_status_item_t items[ENG_STATUS_MAX_ITEMS];
} eng_status_t;

/** Adds one item. Extra items beyond ENG_STATUS_MAX_ITEMS are dropped. */
void eng_status_add(eng_status_t *status, const char *label, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

/* ------------------------------------------------------------------------ */
/* Modules                                                                   */
/* ------------------------------------------------------------------------ */

typedef enum {
    ENG_MODULE_REGISTERED,  /**< known, not processed yet */
    ENG_MODULE_UNAVAILABLE, /**< missing/cyclic dependency or duplicate name */
    ENG_MODULE_FAILED,      /**< init or start returned an error */
    ENG_MODULE_BLOCKED,     /**< a dependency is not running */
    ENG_MODULE_DISABLED,    /**< switched off by its `enabled` setting */
    ENG_MODULE_INITIALIZED, /**< init done, waiting for start */
    ENG_MODULE_RUNNING,
    ENG_MODULE_STOPPED,
    /** Uses GPIOs, but the hardware is not set up yet (maker mode). */
    ENG_MODULE_WAITING,
} eng_module_state_t;

typedef struct eng_module {
    /** Unique, lowercase, at most ENG_NAME_MAX characters; also the NVS namespace. */
    const char *name;
    /** Human-readable English title. */
    const char *title;
    /** NULL-terminated list of module names this module requires, may be NULL. */
    const char *const *depends;
    /** Registers settings and allocates resources. Must not start activity. Optional. */
    esp_err_t (*init)(void);
    /** Starts tasks, timers or servers. Optional. */
    esp_err_t (*start)(void);
    /** Stops activity. Optional. */
    void (*stop)(void);
    /** Reports status items for user interfaces. Must not block. Optional. */
    void (*describe)(eng_status_t *status);
    /** When true, the core adds an `enabled` setting for this module. */
    bool can_disable;
    /** With can_disable: the `enabled` setting starts switched off. */
    bool off_by_default;
    /**
     * Uses GPIOs. In the maker mode the core does not start the module until
     * the hardware is set up (state ENG_MODULE_WAITING). Modules that only
     * partly use GPIOs leave this false and check eng_hw_active() themselves.
     */
    bool hardware;
    /**
     * Lists the GPIOs the module will use with the current settings, for the
     * conflict check of the Hardware page. Optional: without it, every
     * setting of the module flagged ENG_SETTING_F_GPIO counts (if not -1).
     */
    void (*pins)(eng_pins_t *pins);

    /* Managed by eng_core; leave zero. */
    struct eng_module *next_registered;
    eng_module_state_t state;
    esp_err_t error;
} eng_module_t;

/** Registers a module descriptor. Normally used through ENG_MODULE_REGISTER. */
void eng_module_register(eng_module_t *module);

/**
 * Registers `module_var` (an eng_module_t variable) before app_main runs.
 * The component must be built with WHOLE_ARCHIVE so the registration is linked.
 */
#define ENG_MODULE_REGISTER(module_var)                                         \
    static void __attribute__((constructor)) eng_register_##module_var(void)   \
    {                                                                           \
        eng_module_register(&(module_var));                                     \
    }

/** Number of modules known after eng_start (sorted by start order, then the rest). */
size_t eng_module_count(void);
/** Module at `index` (0 .. eng_module_count()-1), or NULL. */
const eng_module_t *eng_module_at(size_t index);
/** Module by name, or NULL. */
const eng_module_t *eng_module_find(const char *name);
/** True when the named module is registered and running. */
bool eng_module_is_running(const char *name);
/** English name of a state ("running", "failed", ...). */
const char *eng_module_state_name(eng_module_state_t state);

/**
 * Starts the engine: NVS, default event loop, settings, then init and start
 * of every registered module in dependency order. Call once from app_main.
 */
esp_err_t eng_start(void);

/* ------------------------------------------------------------------------ */
/* Hardware (maker mode)                                                     */
/* ------------------------------------------------------------------------ */

typedef enum {
    /** No maker mode in this firmware (CONFIG_ENG_MAKER_MODE off): board values. */
    ENG_HW_FIXED,
    /** Maker mode built in, the device is an original board: board values. */
    ENG_HW_FACTORY,
    /** Self-built device: the user sets the hardware on the Hardware page. */
    ENG_HW_MAKER,
} eng_hw_mode_t;

eng_hw_mode_t eng_hw_mode(void);

/**
 * True when modules may use GPIOs: always outside the maker mode; in the
 * maker mode once "Configuration active" was saved (from the next start).
 */
bool eng_hw_active(void);

/** Maker mode: the saved "Configuration active" (takes effect after a restart). */
bool eng_hw_active_saved(void);

/**
 * Maker mode: saves "Configuration active". Activating checks the GPIOs
 * first and fails with ESP_ERR_INVALID_STATE when eng_hw_check() finds
 * problems. ESP_ERR_NOT_SUPPORTED outside the maker mode.
 */
esp_err_t eng_hw_set_active(bool active);

/**
 * Collects the GPIOs of all modules that would run (with the saved settings)
 * and checks them: required, valid, reserved (CONFIG_ENG_MAKER_MODE_RESERVED_GPIOS),
 * used twice. Writes up to `max` problems, returns their number.
 */
size_t eng_hw_check(eng_pin_problem_t *out, size_t max);

/* ------------------------------------------------------------------------ */
/* Tasks                                                                     */
/* ------------------------------------------------------------------------ */

/**
 * Core of the engine's tasks (menuconfig → ESP32 Engine: core → CPU core for
 * engine tasks): 0, 1 or tskNO_AFFINITY.
 */
BaseType_t eng_task_core(void);

/**
 * Creates a task on the engine's core (see eng_task_core()). Same arguments
 * and result as xTaskCreate(). Use it for every task that is not
 * time-critical; pin time-critical tasks to the other core yourself.
 */
BaseType_t eng_task_create(TaskFunction_t fn, const char *name, uint32_t stack_size,
                           void *arg, UBaseType_t priority, TaskHandle_t *handle);

/* ------------------------------------------------------------------------ */
/* Settings                                                                  */
/* ------------------------------------------------------------------------ */

/**
 * Registers settings of `module` and loads stored values. `defs` must stay
 * valid for the lifetime of the program (normally a static const array).
 * Several calls for the same module are allowed; keys must stay unique.
 */
esp_err_t eng_settings_register(const char *module, const eng_setting_def_t *defs, size_t count);

bool eng_settings_get_bool(const char *module, const char *key);
int32_t eng_settings_get_int(const char *module, const char *key);
/** Copies a string or enum value. Returns ESP_ERR_INVALID_SIZE when truncated. */
esp_err_t eng_settings_get_str(const char *module, const char *key, char *buf, size_t len);

esp_err_t eng_settings_set_bool(const char *module, const char *key, bool value);
esp_err_t eng_settings_set_int(const char *module, const char *key, int32_t value);
esp_err_t eng_settings_set_str(const char *module, const char *key, const char *value);
/** Parses `text` according to the setting type and stores it. */
esp_err_t eng_settings_set_from_string(const char *module, const char *key, const char *text);
/** Like eng_settings_set_from_string but only validates. */
esp_err_t eng_settings_check_string(const char *module, const char *key, const char *text);
/** Restores the default value. */
esp_err_t eng_settings_reset(const char *module, const char *key);

/** Reference to one registered setting, used to enumerate the schema. */
typedef struct {
    const char *module;
    const eng_setting_def_t *def;
} eng_setting_ref_t;

/** Number of registered settings. */
size_t eng_settings_count(void);
/** Setting at `index` in registration order. */
bool eng_settings_at(size_t index, eng_setting_ref_t *ref);
/** Finds a definition, or NULL. */
const eng_setting_def_t *eng_settings_find(const char *module, const char *key);
/** True when the value differs from the default. */
bool eng_settings_is_set(const char *module, const char *key);

/**
 * Title of a settings group that is not a module (e.g. "i2c" -> "I2C bus").
 * Modules get their title from the module descriptor. `title` must outlive
 * the program.
 */
esp_err_t eng_settings_set_group_title(const char *group, const char *title);
/** Title of a settings group: module title, eng_settings_set_group_title(), or the name. */
const char *eng_settings_group_title(const char *group);

/* ------------------------------------------------------------------------ */
/* Events                                                                    */
/* ------------------------------------------------------------------------ */

ESP_EVENT_DECLARE_BASE(ENG_EVENT);

typedef enum {
    /** eng_event_module_t */
    ENG_EVENT_MODULE_STATE,
    /** eng_event_setting_t */
    ENG_EVENT_SETTING_CHANGED,
    /** All modules started and the stable delay has passed. No payload. */
    ENG_EVENT_SYSTEM_STABLE,
    /** A restart or factory reset is imminent. No payload. */
    ENG_EVENT_RESTARTING,
    /** "Identify device" was requested. Payload: uint32_t duration in ms. */
    ENG_EVENT_IDENTIFY,
    /** The system time was set (eng_time_set). Payload: eng_event_time_t. */
    ENG_EVENT_TIME_SET,
} eng_event_id_t;

typedef struct {
    char module[ENG_NAME_MAX + 1];
    eng_module_state_t state;
    esp_err_t error;
} eng_event_module_t;

typedef struct {
    char module[ENG_NAME_MAX + 1];
    char key[ENG_NAME_MAX + 1];
} eng_event_setting_t;

typedef struct {
    int64_t utc;                     /**< seconds since 1970-01-01 UTC */
    char source[ENG_NAME_MAX + 1];   /**< "ntp", "rtc", "browser", ... */
} eng_event_time_t;

/** True once ENG_EVENT_SYSTEM_STABLE has been posted. */
bool eng_system_is_stable(void);

/* ------------------------------------------------------------------------ */
/* System                                                                    */
/* ------------------------------------------------------------------------ */

/** Engine version, e.g. "0.4.0" (ENG_VERSION). */
const char *eng_version(void);
/**
 * Where the engine came from, read from Git when the project was configured:
 * e.g. "v0.4.0", "v0.4.0-3-gabc1234" (3 commits later) or
 * "v0.4.0-3-gabc1234-dirty" (uncommitted changes). "" without Git.
 */
const char *eng_version_git(void);

/** Device name from the `system.name` setting. */
esp_err_t eng_device_name(char *buf, size_t len);
/** Stable device id: 12 lowercase hex digits of the base MAC address. */
void eng_device_id(char out[13]);
/** Seconds since boot. */
uint32_t eng_uptime_s(void);
/** Posts ENG_EVENT_RESTARTING and restarts after `delay_ms`. */
esp_err_t eng_system_restart(uint32_t delay_ms);
/** Erases all stored settings and restarts after `delay_ms`. */
esp_err_t eng_system_factory_reset(uint32_t delay_ms);

/**
 * "Identify device": makes the device noticeable for `duration_ms`, for
 * example by flashing a status LED. Posts ENG_EVENT_IDENTIFY. A module that
 * reacts to it calls eng_identify_set_available() in its init, so that user
 * interfaces only offer the action when something will happen.
 */
/* ---- time ---- */

/** The system clock holds a real date (it was set since the start). */
bool eng_time_valid(void);

/**
 * Sets the system clock and posts ENG_EVENT_TIME_SET, so that for example
 * an RTC chip takes over the time. `source` names where the time comes from
 * ("ntp", "rtc", "browser"). ESP_ERR_INVALID_ARG for dates before 2025.
 */
esp_err_t eng_time_set(int64_t utc, const char *source);

/** Source of the last eng_time_set() ("" when never set). */
void eng_time_source(char *buf, size_t len);

esp_err_t eng_identify(uint32_t duration_ms);
void eng_identify_set_available(void);
bool eng_identify_available(void);

#ifdef __cplusplus
}
#endif
