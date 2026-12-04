/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * SD card handling: card detect, non-destructive mount, I/O error recovery,
 * free space, formatting. Everything except storage_sd_format() runs in the
 * storage task.
 */

#include "eng_storage_internal.h"

#include "sdkconfig.h"

#if !CONFIG_ENG_STORAGE_SD

esp_err_t storage_sd_register_settings(void) { return ESP_OK; }
void storage_sd_pins(eng_pins_t *pins) { (void)pins; }
esp_err_t storage_sd_init(void) { return ESP_OK; }
void storage_sd_poll(void) {}
void storage_sd_refresh_usage(void) {}
esp_err_t storage_sd_format(void) { return ESP_ERR_INVALID_STATE; }

#else

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "driver/sdspi_host.h"
#include "driver/spi_common.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"
#include "soc/soc_caps.h"

static const char *TAG = "eng_storage_sd";

#define MOUNT CONFIG_ENG_STORAGE_SD_MOUNT
#define CD_GPIO cfg.cd
#define CD_STABLE_SAMPLES 3          /* x 500 ms task period */
#define RETRY_MIN_MS 1000
#define RETRY_MAX_MS 30000
#define STATUS_CHECK_MS 2000         /* without card detect: is the card still there? */
#define UNMOUNT_LOCK_MS 3000

/* ---- settings: bus and pins (hardware settings, sdkconfig values are the defaults) --- */

#if CONFIG_ENG_STORAGE_SD_SPI
#define DEFAULT_BUS "spi"
#elif CONFIG_ENG_STORAGE_SD_SDMMC_1BIT
#define DEFAULT_BUS "sdmmc1"
#else
#define DEFAULT_BUS "sdmmc4"
#endif
#if CONFIG_ENG_STORAGE_SD_CD_ACTIVE_HIGH
#define DEFAULT_CD_HIGH true
#else
#define DEFAULT_CD_HIGH false
#endif
#if defined(CONFIG_ENG_STORAGE_SD_INTERNAL_PULLUPS) && CONFIG_ENG_STORAGE_SD_INTERNAL_PULLUPS
#define DEFAULT_PULLUPS true
#else
#define DEFAULT_PULLUPS false
#endif

static const char *const bus_options[] = {"none",
#if SOC_SDMMC_HOST_SUPPORTED
                                          "sdmmc4", "sdmmc1",
#endif
                                          "spi", NULL};

static const eng_setting_def_t sd_settings[] = {
    ENG_SETTING_ENUM("sd_bus", "SD card bus", "none: no SD card; sdmmc4/sdmmc1: 4-bit or 1-bit SDMMC; spi: SPI.",
                     bus_options, DEFAULT_BUS, ENG_SETTING_F_HARDWARE),
    ENG_SETTING_INT("sd_khz", "SD bus clock (kHz)", "Long wires or missing pull-ups may need a lower clock.",
                    CONFIG_ENG_STORAGE_SD_FREQ_KHZ, 400, 40000, ENG_SETTING_F_HARDWARE),
    ENG_SETTING_GPIO("sd_cd", "Card detect GPIO", "-1: no card-detect switch.", CONFIG_ENG_STORAGE_SD_GPIO_CD),
    ENG_SETTING_BOOL("sd_cd_high", "Card detect is high with a card", "Off: low means \"card inserted\" (internal pull-up on).",
                     DEFAULT_CD_HIGH, ENG_SETTING_F_HARDWARE),
    ENG_SETTING_BOOL("sd_pullups", "Internal pull-ups on the SDMMC lines", "External 10 kOhm pull-ups are better.",
                     DEFAULT_PULLUPS, ENG_SETTING_F_HARDWARE),
    ENG_SETTING_GPIO("sd_clk", "SDMMC CLK GPIO", NULL, CONFIG_ENG_STORAGE_SD_GPIO_CLK),
    ENG_SETTING_GPIO("sd_cmd", "SDMMC CMD GPIO", NULL, CONFIG_ENG_STORAGE_SD_GPIO_CMD),
    ENG_SETTING_GPIO("sd_d0", "SDMMC D0 GPIO", NULL, CONFIG_ENG_STORAGE_SD_GPIO_D0),
    ENG_SETTING_GPIO("sd_d1", "SDMMC D1 GPIO", "4-bit only.", CONFIG_ENG_STORAGE_SD_GPIO_D1),
    ENG_SETTING_GPIO("sd_d2", "SDMMC D2 GPIO", "4-bit only.", CONFIG_ENG_STORAGE_SD_GPIO_D2),
    ENG_SETTING_GPIO("sd_d3", "SDMMC D3 GPIO", "4-bit only.", CONFIG_ENG_STORAGE_SD_GPIO_D3),
    ENG_SETTING_GPIO("sd_miso", "SPI MISO GPIO", NULL, CONFIG_ENG_STORAGE_SD_GPIO_MISO),
    ENG_SETTING_GPIO("sd_mosi", "SPI MOSI GPIO", NULL, CONFIG_ENG_STORAGE_SD_GPIO_MOSI),
    ENG_SETTING_GPIO("sd_sclk", "SPI CLK GPIO", NULL, CONFIG_ENG_STORAGE_SD_GPIO_SCLK),
    ENG_SETTING_GPIO("sd_cs", "SPI CS GPIO", NULL, CONFIG_ENG_STORAGE_SD_GPIO_CS),
};

typedef enum { BUS_NONE, BUS_SDMMC4, BUS_SDMMC1, BUS_SPI } sd_bus_t;

static struct {
    sd_bus_t bus;
    int khz, cd, clk, cmd, d0, d1, d2, d3, miso, mosi, sclk, cs;
    bool cd_high, pullups;
} cfg = {.cd = -1};

static int pin(const char *key)
{
    return eng_settings_get_int(ENG_STORAGE_MODULE, key);
}

static sd_bus_t read_bus(void)
{
    char text[8];
    eng_settings_get_str(ENG_STORAGE_MODULE, "sd_bus", text, sizeof(text));
    return strcmp(text, "spi") == 0      ? BUS_SPI
           : strcmp(text, "sdmmc4") == 0 ? BUS_SDMMC4
           : strcmp(text, "sdmmc1") == 0 ? BUS_SDMMC1
                                         : BUS_NONE;
}

static void read_config(void)
{
    cfg.bus = read_bus();
    cfg.khz = pin("sd_khz");
    cfg.cd = pin("sd_cd");
    cfg.cd_high = eng_settings_get_bool(ENG_STORAGE_MODULE, "sd_cd_high");
    cfg.pullups = eng_settings_get_bool(ENG_STORAGE_MODULE, "sd_pullups");
    cfg.clk = pin("sd_clk");
    cfg.cmd = pin("sd_cmd");
    cfg.d0 = pin("sd_d0");
    cfg.d1 = pin("sd_d1");
    cfg.d2 = pin("sd_d2");
    cfg.d3 = pin("sd_d3");
    cfg.miso = pin("sd_miso");
    cfg.mosi = pin("sd_mosi");
    cfg.sclk = pin("sd_sclk");
    cfg.cs = pin("sd_cs");
}

esp_err_t storage_sd_register_settings(void)
{
    return eng_settings_register(ENG_STORAGE_MODULE, sd_settings, ENG_ARRAY_SIZE(sd_settings));
}

void storage_sd_pins(eng_pins_t *pins)
{
    const sd_bus_t bus = read_bus();
    if (bus == BUS_NONE) {
        return;
    }
    eng_pins_add(pins, pin("sd_cd"), "Card detect GPIO", false);
    if (bus == BUS_SPI) {
        eng_pins_add(pins, pin("sd_miso"), "SPI MISO GPIO", true);
        eng_pins_add(pins, pin("sd_mosi"), "SPI MOSI GPIO", true);
        eng_pins_add(pins, pin("sd_sclk"), "SPI CLK GPIO", true);
        eng_pins_add(pins, pin("sd_cs"), "SPI CS GPIO", true);
        return;
    }
    eng_pins_add(pins, pin("sd_clk"), "SDMMC CLK GPIO", true);
    eng_pins_add(pins, pin("sd_cmd"), "SDMMC CMD GPIO", true);
    eng_pins_add(pins, pin("sd_d0"), "SDMMC D0 GPIO", true);
    if (bus == BUS_SDMMC4) {
        eng_pins_add(pins, pin("sd_d1"), "SDMMC D1 GPIO", true);
        eng_pins_add(pins, pin("sd_d2"), "SDMMC D2 GPIO", true);
        eng_pins_add(pins, pin("sd_d3"), "SDMMC D3 GPIO", true);
    }
}

static const char *bus_name(void)
{
    return cfg.bus == BUS_SPI ? "SPI" : cfg.bus == BUS_SDMMC1 ? "1-bit SDMMC" : "4-bit SDMMC";
}

/* ---- state ------------------------------------------------------------------------ */

static bool sd_enabled; /* bus set and hardware active */
static sdmmc_card_t *card;
static bool spi_bus_ready;
static bool cleanup_failed;
static volatile bool io_error;
static esp_err_t (*card_transaction)(int slot, sdmmc_command_t *command);

static bool cd_present = true;
static bool cd_candidate;
static int cd_samples;

static uint32_t retry_ms;
static TickType_t retry_from;
static TickType_t last_status_check;

/* ---- helpers --------------------------------------------------------------- */

static SemaphoreHandle_t lock(void)
{
    return storage_media[ENG_STORAGE_SD].lock;
}

static bool mounted(void)
{
    return card != NULL;
}

/* Wraps the host's command function: an I/O error while mounted schedules a
 * remount in the storage task (the card may have been pulled or glitched). */
static esp_err_t monitored_transaction(int slot, sdmmc_command_t *command)
{
    const esp_err_t result = card_transaction(slot, command);
    const esp_err_t error = result == ESP_OK ? command->error : result;
    if (card != NULL && (error == ESP_ERR_TIMEOUT || error == ESP_ERR_INVALID_CRC ||
                         error == ESP_ERR_INVALID_RESPONSE || error == ESP_FAIL)) {
        if (!io_error) {
            ESP_LOGE(TAG, "SD command %" PRIu32 " failed: %s", command->opcode, esp_err_to_name(error));
        }
        io_error = true;
    }
    return result;
}

static bool read_card_detect(void)
{
    if (CD_GPIO < 0) {
        return true;
    }
    const int level = gpio_get_level(CD_GPIO);
    const bool detected = cfg.cd_high ? level == 1 : level == 0;
    if (detected == cd_present) {
        cd_samples = 0;
    } else if (detected != cd_candidate || cd_samples == 0) {
        cd_candidate = detected;
        cd_samples = 1;
    } else if (++cd_samples >= CD_STABLE_SAMPLES) {
        cd_present = detected;
        cd_samples = 0;
        ESP_LOGI(TAG, "Card %s", cd_present ? "inserted" : "removed");
    }
    return cd_present;
}

static void schedule_retry(void)
{
    retry_ms = retry_ms == 0 ? RETRY_MIN_MS : retry_ms * 2;
    if (retry_ms > RETRY_MAX_MS) {
        retry_ms = RETRY_MAX_MS;
    }
    retry_from = xTaskGetTickCount();
}

static bool retry_due(void)
{
    return retry_ms == 0 || xTaskGetTickCount() - retry_from >= pdMS_TO_TICKS(retry_ms);
}

static void free_spi_bus(void)
{
    if (spi_bus_ready && spi_bus_free(SDSPI_DEFAULT_HOST) == ESP_OK) {
        spi_bus_ready = false;
    }
}

/* ---- mount / unmount ------------------------------------------------------- */

static esp_err_t do_mount(bool format_if_failed)
{
    esp_vfs_fat_mount_config_t config = {
        .format_if_mount_failed = format_if_failed,
        .max_files = CONFIG_ENG_STORAGE_SD_MAX_FILES,
        .allocation_unit_size = 16 * 1024,
        .disk_status_check_enable = true,
    };
    sdmmc_card_t *new_card = NULL;
    esp_err_t err;
    if (cfg.bus == BUS_SPI) {
        sdmmc_host_t host = SDSPI_HOST_DEFAULT();
        host.max_freq_khz = cfg.khz;
        card_transaction = host.do_transaction;
        host.do_transaction = monitored_transaction;
        if (!spi_bus_ready) {
            const spi_bus_config_t bus = {
                .mosi_io_num = cfg.mosi,
                .miso_io_num = cfg.miso,
                .sclk_io_num = cfg.sclk,
                .quadwp_io_num = -1,
                .quadhd_io_num = -1,
                .max_transfer_sz = 4096,
            };
            err = spi_bus_initialize(host.slot, &bus, SDSPI_DEFAULT_DMA);
            if (err != ESP_OK) {
                return err;
            }
            spi_bus_ready = true;
        }
        sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
        slot.gpio_cs = cfg.cs;
        slot.host_id = host.slot;
        err = esp_vfs_fat_sdspi_mount(MOUNT, &host, &slot, &config, &new_card);
        if (err != ESP_OK) {
            free_spi_bus();
        }
    } else {
#if SOC_SDMMC_HOST_SUPPORTED
        sdmmc_host_t host = SDMMC_HOST_DEFAULT();
        host.max_freq_khz = cfg.khz;
        card_transaction = host.do_transaction;
        host.do_transaction = monitored_transaction;
        sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
        slot.width = cfg.bus == BUS_SDMMC1 ? 1 : 4;
#if SOC_SDMMC_USE_GPIO_MATRIX
        slot.clk = cfg.clk;
        slot.cmd = cfg.cmd;
        slot.d0 = cfg.d0;
        if (cfg.bus == BUS_SDMMC4) {
            slot.d1 = cfg.d1;
            slot.d2 = cfg.d2;
            slot.d3 = cfg.d3;
        }
#endif
        if (cfg.pullups) {
            slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
        }
        err = esp_vfs_fat_sdmmc_mount(MOUNT, &host, &slot, &config, &new_card);
#else
        err = ESP_ERR_NOT_SUPPORTED;
#endif
    }
    if (err == ESP_OK) {
        card = new_card;
    }
    return err;
}

/* Caller holds the SD lock. */
static void do_unmount(const char *message, bool present)
{
    if (card != NULL) {
        const esp_err_t err = esp_vfs_fat_sdcard_unmount(MOUNT, card);
        card = NULL; /* ESP-IDF frees the card even when unregistering fails */
        if (err != ESP_OK) {
            cleanup_failed = true;
            ESP_LOGE(TAG, "Cannot unmount SD card: %s; restart required", esp_err_to_name(err));
            storage_set_state(ENG_STORAGE_SD, true, present, false, false,
                              "SD card cleanup failed; restart the device.");
            storage_post(ENG_STORAGE_EVENT_UNMOUNTED, ENG_STORAGE_SD);
            return;
        }
    }
    free_spi_bus();
    io_error = false;
    storage_set_state(ENG_STORAGE_SD, true, present, false, false, message);
    storage_post(ENG_STORAGE_EVENT_UNMOUNTED, ENG_STORAGE_SD);
}

static void after_mount(void)
{
    io_error = false;
    retry_ms = 0;
    last_status_check = xTaskGetTickCount();
    storage_set_state(ENG_STORAGE_SD, true, true, true, false, "Ready.");
    storage_sd_refresh_usage();
    const uint64_t size = (uint64_t)card->csd.capacity * card->csd.sector_size;
    ESP_LOGI(TAG, "SD card mounted at %s over %s, %lu MiB", MOUNT, bus_name(),
             (unsigned long)(size / (1024 * 1024)));
    storage_post(ENG_STORAGE_EVENT_MOUNTED, ENG_STORAGE_SD);
}

/* ESP-IDF logs every failed mount attempt as an error. After the first
 * attempt the retries are quiet; our own state message says what is wrong. */
static void quiet_driver_logs(bool quiet)
{
    static const char *const tags[] = {"vfs_fat_sdmmc", "vfs_fat", "sdmmc_common", "sdmmc_sd",
                                       "sdmmc_init", "sdmmc_cmd", "sdspi_host", "sdmmc_periph"};
    for (size_t i = 0; i < sizeof(tags) / sizeof(tags[0]); ++i) {
        esp_log_level_set(tags[i], quiet ? ESP_LOG_NONE : ESP_LOG_WARN);
    }
}

static void try_mount(void)
{
    quiet_driver_logs(retry_ms != 0);
    const esp_err_t err = do_mount(false);
    quiet_driver_logs(false);
    if (err == ESP_OK) {
        after_mount();
        return;
    }
    /* ESP_FAIL: the card answered, but f_mount found no FAT file system. */
    const bool no_fs = err == ESP_FAIL;
    char message[96];
    if (no_fs) {
        snprintf(message, sizeof(message), "No readable file system on the SD card. Nothing was changed.");
    } else if (err == ESP_ERR_TIMEOUT || err == ESP_ERR_NOT_FOUND || err == ESP_ERR_INVALID_RESPONSE) {
        snprintf(message, sizeof(message), "No SD card found.");
    } else {
        snprintf(message, sizeof(message), "SD card not ready (%s).", esp_err_to_name(err));
    }
    if (retry_ms == 0) {
        ESP_LOGW(TAG, "%s", message);
    }
    storage_set_state(ENG_STORAGE_SD, true, no_fs || CD_GPIO >= 0, false, no_fs, message);
    schedule_retry();
}

/* ---- storage task interface ------------------------------------------------- */

esp_err_t storage_sd_init(void)
{
    read_config();
    if (!eng_hw_active()) {
        storage_set_state(ENG_STORAGE_SD, false, false, false, false, "SD card not set up (maker mode).");
        return ESP_OK;
    }
    if (cfg.bus == BUS_NONE) {
        storage_set_state(ENG_STORAGE_SD, false, false, false, false, "No SD card configured.");
        return ESP_OK;
    }
    if (CD_GPIO >= 0) {
        const gpio_config_t cd = {
            .pin_bit_mask = 1ULL << CD_GPIO,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = cfg.cd_high ? GPIO_PULLUP_DISABLE : GPIO_PULLUP_ENABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        esp_err_t err = gpio_config(&cd);
        if (err != ESP_OK) {
            return err;
        }
        /* Start from the current level instead of waiting for debouncing. */
        cd_present = cfg.cd_high ? gpio_get_level(CD_GPIO) == 1 : gpio_get_level(CD_GPIO) == 0;
    }
    sd_enabled = true;
    storage_set_state(ENG_STORAGE_SD, true, cd_present, false, false,
                      cd_present ? "Waiting for the SD card." : "No SD card inserted.");
    return ESP_OK;
}

void storage_sd_poll(void)
{
    if (!sd_enabled || cleanup_failed) {
        return;
    }
    const bool present = read_card_detect();

    if (mounted()) {
        bool lost = !present || io_error;
        if (!lost && CD_GPIO < 0 &&
            xTaskGetTickCount() - last_status_check >= pdMS_TO_TICKS(STATUS_CHECK_MS)) {
            last_status_check = xTaskGetTickCount();
            if (xSemaphoreTakeRecursive(lock(), 0) == pdTRUE) {
                lost = sdmmc_get_status(card) != ESP_OK;
                xSemaphoreGiveRecursive(lock());
            }
        }
        if (!lost) {
            return;
        }
        /* Wait for running file operations; they fail anyway without a card. */
        if (xSemaphoreTakeRecursive(lock(), pdMS_TO_TICKS(UNMOUNT_LOCK_MS)) != pdTRUE) {
            ESP_LOGW(TAG, "SD card busy; unmounting later");
            return;
        }
        ESP_LOGW(TAG, "SD card %s; unmounting", present ? "stopped responding" : "removed");
        do_unmount(present ? "SD card error; trying to reconnect." : "No SD card inserted.", present);
        xSemaphoreGiveRecursive(lock());
        if (present) {
            schedule_retry();
        } else {
            retry_ms = 0;
        }
        return;
    }

    if (!present) {
        eng_storage_info_t info;
        eng_storage_get_info(ENG_STORAGE_SD, &info);
        if (info.present || info.needs_format) {
            storage_set_state(ENG_STORAGE_SD, true, false, false, false, "No SD card inserted.");
        }
        retry_ms = 0;
        return;
    }
    if (!retry_due()) {
        return;
    }
    if (xSemaphoreTakeRecursive(lock(), 0) != pdTRUE) {
        return; /* a format is running */
    }
    try_mount();
    xSemaphoreGiveRecursive(lock());
}

void storage_sd_refresh_usage(void)
{
    if (!mounted() || xSemaphoreTakeRecursive(lock(), 0) != pdTRUE) {
        return;
    }
    uint64_t total = 0, free_bytes = 0;
    /* The first call on a large card scans the FAT and can take a few seconds. */
    if (card != NULL && esp_vfs_fat_info(MOUNT, &total, &free_bytes) == ESP_OK) {
        storage_set_usage(ENG_STORAGE_SD, true, total, total - free_bytes);
    }
    xSemaphoreGiveRecursive(lock());
}

esp_err_t storage_sd_format(void)
{
    if (!sd_enabled || cleanup_failed) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTakeRecursive(lock(), portMAX_DELAY);
    esp_err_t err;
    if (card != NULL) {
        ESP_LOGW(TAG, "Formatting SD card");
        err = esp_vfs_fat_sdcard_format(MOUNT, card);
    } else {
        /* Not mounted: mounting with format_if_mount_failed creates a new
         * file system only when none can be read. */
        ESP_LOGW(TAG, "Formatting SD card (no readable file system)");
        err = do_mount(true);
    }
    if (err == ESP_OK && card != NULL) {
        after_mount();
        storage_post(ENG_STORAGE_EVENT_FORMATTED, ENG_STORAGE_SD);
    } else {
        ESP_LOGE(TAG, "Formatting the SD card failed: %s", esp_err_to_name(err));
        if (err == ESP_OK) {
            err = ESP_FAIL;
        }
    }
    xSemaphoreGiveRecursive(lock());
    return err;
}

#endif /* CONFIG_ENG_STORAGE_SD */
