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
#define CD_GPIO CONFIG_ENG_STORAGE_SD_GPIO_CD
#define CD_STABLE_SAMPLES 3          /* x 500 ms task period */
#define RETRY_MIN_MS 1000
#define RETRY_MAX_MS 30000
#define STATUS_CHECK_MS 2000         /* without card detect: is the card still there? */
#define UNMOUNT_LOCK_MS 3000

#if CONFIG_ENG_STORAGE_SD_SPI
#define BUS_NAME "SPI"
#elif CONFIG_ENG_STORAGE_SD_SDMMC_1BIT
#define BUS_NAME "1-bit SDMMC"
#else
#define BUS_NAME "4-bit SDMMC"
#endif

static sdmmc_card_t *card;
#if CONFIG_ENG_STORAGE_SD_SPI
static bool spi_bus_ready;
#endif
static bool cleanup_failed;
static volatile bool io_error;
static esp_err_t (*card_transaction)(int slot, sdmmc_command_t *command);

static bool cd_present = true;
#if CD_GPIO >= 0
static bool cd_candidate;
static int cd_samples;
#endif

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
#if CD_GPIO >= 0
    const int level = gpio_get_level(CD_GPIO);
#if CONFIG_ENG_STORAGE_SD_CD_ACTIVE_HIGH
    const bool detected = level == 1;
#else
    const bool detected = level == 0;
#endif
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
#else
    return true;
#endif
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
#if CONFIG_ENG_STORAGE_SD_SPI
    if (spi_bus_ready && spi_bus_free(SDSPI_DEFAULT_HOST) == ESP_OK) {
        spi_bus_ready = false;
    }
#endif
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
#if CONFIG_ENG_STORAGE_SD_SPI
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.max_freq_khz = CONFIG_ENG_STORAGE_SD_FREQ_KHZ;
    card_transaction = host.do_transaction;
    host.do_transaction = monitored_transaction;
    if (!spi_bus_ready) {
        const spi_bus_config_t bus = {
            .mosi_io_num = CONFIG_ENG_STORAGE_SD_GPIO_MOSI,
            .miso_io_num = CONFIG_ENG_STORAGE_SD_GPIO_MISO,
            .sclk_io_num = CONFIG_ENG_STORAGE_SD_GPIO_SCLK,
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
    slot.gpio_cs = CONFIG_ENG_STORAGE_SD_GPIO_CS;
    slot.host_id = host.slot;
    err = esp_vfs_fat_sdspi_mount(MOUNT, &host, &slot, &config, &new_card);
    if (err != ESP_OK) {
        free_spi_bus();
    }
#else
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.max_freq_khz = CONFIG_ENG_STORAGE_SD_FREQ_KHZ;
    card_transaction = host.do_transaction;
    host.do_transaction = monitored_transaction;
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
#if CONFIG_ENG_STORAGE_SD_SDMMC_1BIT
    slot.width = 1;
#else
    slot.width = 4;
#endif
#if SOC_SDMMC_USE_GPIO_MATRIX
    slot.clk = CONFIG_ENG_STORAGE_SD_GPIO_CLK;
    slot.cmd = CONFIG_ENG_STORAGE_SD_GPIO_CMD;
    slot.d0 = CONFIG_ENG_STORAGE_SD_GPIO_D0;
#if !CONFIG_ENG_STORAGE_SD_SDMMC_1BIT
    slot.d1 = CONFIG_ENG_STORAGE_SD_GPIO_D1;
    slot.d2 = CONFIG_ENG_STORAGE_SD_GPIO_D2;
    slot.d3 = CONFIG_ENG_STORAGE_SD_GPIO_D3;
#endif
#endif
#if CONFIG_ENG_STORAGE_SD_INTERNAL_PULLUPS
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
#endif
    err = esp_vfs_fat_sdmmc_mount(MOUNT, &host, &slot, &config, &new_card);
#endif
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
    ESP_LOGI(TAG, "SD card mounted at %s over %s, %lu MiB", MOUNT, BUS_NAME,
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
#if CD_GPIO >= 0
    const gpio_config_t cd = {
        .pin_bit_mask = 1ULL << CD_GPIO,
        .mode = GPIO_MODE_INPUT,
#if CONFIG_ENG_STORAGE_SD_CD_ACTIVE_HIGH
        .pull_up_en = GPIO_PULLUP_DISABLE,
#else
        .pull_up_en = GPIO_PULLUP_ENABLE,
#endif
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&cd);
    if (err != ESP_OK) {
        return err;
    }
    /* Start from the current level instead of waiting for debouncing. */
#if CONFIG_ENG_STORAGE_SD_CD_ACTIVE_HIGH
    cd_present = gpio_get_level(CD_GPIO) == 1;
#else
    cd_present = gpio_get_level(CD_GPIO) == 0;
#endif
#endif
    storage_set_state(ENG_STORAGE_SD, true, cd_present, false, false,
                      cd_present ? "Waiting for the SD card." : "No SD card inserted.");
    return ESP_OK;
}

void storage_sd_poll(void)
{
    if (cleanup_failed) {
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
    if (cleanup_failed) {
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
