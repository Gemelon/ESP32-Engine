/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include "eng_ota.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "eng_core.h"
#include "eng_ota_policy.h"
#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "psa/crypto.h"
#include "sdkconfig.h"

ESP_EVENT_DEFINE_BASE(ENG_OTA_EVENT);

static const char *TAG = "eng_ota";
static const char *MODULE = "ota";

#ifdef CONFIG_ENG_OTA_ALLOW_HTTP
#define ALLOW_HTTP true
#else
#define ALLOW_HTTP false
#endif

#define CHUNK 4096
#define TASK_STACK 8192
#define HTTP_TIMEOUT_MS 15000
#define TIMER_PERIOD_US (60ULL * 1000000ULL)
#define RETRY_AFTER_S (60 * 60)          /* after a failed automatic check */
#define FIRST_CHECK_DELAY_S 30           /* after the system became stable */

/* Update generation of this firmware: ENG_OTA_GENERATION in the project's
 * CMakeLists.txt (see README). It is stored in the image, right after
 * esp_app_desc_t, so an update can be checked before it is written. */
#ifndef ENG_OTA_GENERATION
#define ENG_OTA_GENERATION 1
#endif
_Static_assert(ENG_OTA_GENERATION >= 1 && ENG_OTA_GENERATION <= ENG_OTA_GENERATION_MAX,
               "ENG_OTA_GENERATION must be 1..65535");

_Static_assert(sizeof(eng_ota_image_info_t) == 16, "image information layout");

__attribute__((used, section(".rodata_custom_desc"))) const eng_ota_image_info_t eng_ota_image_info = {
    .magic = ENG_OTA_IMAGE_INFO_MAGIC,
    .generation = ENG_OTA_GENERATION,
    .info_version = 1,
};

/* ---- state ------------------------------------------------------------------ */

static SemaphoreHandle_t lock;
static eng_ota_status_t st;          /* guarded by lock */
static eng_ota_candidate_t candidate; /* guarded by lock; valid when st.available */
static int64_t last_check_us;        /* successful check, esp_timer time; 0 = none */
static int64_t last_attempt_us;      /* automatic check attempt */
static int64_t stable_since_us;
static bool started;
static eng_ota_guard_t guard;
static eng_ota_health_check_t health_check;
static esp_timer_handle_t timer;

/* Image header, first segment header, app description and update information:
 * enough to reject a wrong file after the first few hundred bytes. */
#define DESC_OFFSET (sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t))
#define HEAD_LEN (DESC_OFFSET + sizeof(esp_app_desc_t) + sizeof(eng_ota_image_info_t))

typedef struct {
    bool active;
    esp_ota_handle_t handle;
    const esp_partition_t *part;
    psa_hash_operation_t hash;
    uint8_t head[HEAD_LEN];
    size_t head_len;
} writer_t;

static writer_t w;

static void take(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
}

static void give(void)
{
    xSemaphoreGive(lock);
}

static void post_phase(eng_ota_phase_t phase)
{
    esp_event_post(ENG_OTA_EVENT, ENG_OTA_EVENT_PHASE, &phase, sizeof(phase), 0);
}

static void set_phase(eng_ota_phase_t phase, const char *message)
{
    take();
    st.phase = phase;
    snprintf(st.message, sizeof(st.message), "%s", message ? message : "");
    give();
    post_phase(phase);
}

static void fail(const char *message)
{
    ESP_LOGW(TAG, "%s", message);
    set_phase(ENG_OTA_FAILED, message);
}

static bool busy_locked(void)
{
    return st.phase == ENG_OTA_CHECKING || st.phase == ENG_OTA_DOWNLOADING || st.phase == ENG_OTA_RECEIVING ||
           st.phase == ENG_OTA_RESTARTING;
}

/* Reserves the single operation slot. */
static bool claim(eng_ota_phase_t phase)
{
    take();
    const bool ok = started && !busy_locked();
    if (ok) {
        st.phase = phase;
        st.message[0] = '\0';
        st.done = 0;
        st.total = 0;
    }
    give();
    if (ok) {
        post_phase(phase);
    }
    return ok;
}

static void manifest_url(char *buf, size_t len)
{
    if (eng_settings_get_str(MODULE, "url", buf, len) != ESP_OK) {
        buf[0] = '\0';
    }
}

static bool clock_valid(void)
{
    return eng_time_valid();
}

size_t eng_ota_slot_size(void)
{
    const esp_partition_t *next = esp_ota_get_next_update_partition(NULL);
    return next ? next->size : 0;
}

/* ---- settings --------------------------------------------------------------- */

static bool url_ok(const char *value)
{
    return value[0] == '\0' || eng_ota_url_valid(value, ALLOW_HTTP);
}

static const char *const check_options[] = {"off", "daily", "weekly", NULL};

static const eng_setting_def_t settings[] = {
    {
        .key = "url",
        .label = "Update server",
        .help = "Address of the update file <project>.json on the server, for example "
                "https://example.org/test/my_project.json. Empty: no online updates.",
        .type = ENG_SETTING_TYPE_STRING,
        .def_str = CONFIG_ENG_OTA_URL,
        .min = 0,
        .max = ENG_OTA_URL_MAX - 1,
        .validate = url_ok,
    },
    {
        .key = "check",
        .label = "Automatic check",
        .help = "Looks for a newer firmware. Installing always needs a confirmation.",
        .type = ENG_SETTING_TYPE_ENUM,
        .def_str = "daily",
        .options = check_options,
    },
};

/* Seconds between automatic checks, 0 = off. */
static int64_t check_interval_s(void)
{
    char mode[8];
    if (eng_settings_get_str(MODULE, "check", mode, sizeof(mode)) != ESP_OK || strcmp(mode, "off") == 0) {
        return 0;
    }
    return strcmp(mode, "weekly") == 0 ? 7 * 24 * 3600 : 24 * 3600;
}

/* ---- HTTP ------------------------------------------------------------------- */

static esp_http_client_handle_t http_open(const char *url, int64_t *length, const char **error)
{
    const esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = HTTP_TIMEOUT_MS,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .disable_auto_redirect = true,
        .buffer_size = 2048,
        .keep_alive_enable = false,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (client == NULL) {
        *error = ENG_TEXT("Out of memory.");
        return NULL;
    }
    if (esp_http_client_open(client, 0) != ESP_OK) {
        *error = ENG_TEXT("Update server not reachable.");
        esp_http_client_cleanup(client);
        return NULL;
    }
    *length = esp_http_client_fetch_headers(client);
    const int status = esp_http_client_get_status_code(client);
    if (*length < 0 || status != 200) {
        ESP_LOGW(TAG, "HTTP status %d for %s", status, url);
        *error = ENG_TEXT("The update server answered with an error.");
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return NULL;
    }
    return client;
}

static void http_close(esp_http_client_handle_t client)
{
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
}

/* ---- check ------------------------------------------------------------------ */

/* Downloads and checks one update file. Returns NULL or an English error. */
static const char *fetch_manifest(const char *url, eng_ota_candidate_t *out)
{
    const char *error = NULL;
    int64_t length = 0;
    esp_http_client_handle_t client = http_open(url, &length, &error);
    if (client == NULL) {
        return error;
    }
    char *body = malloc(ENG_OTA_MANIFEST_MAX + 1);
    int total = 0;
    while (body != NULL && total <= ENG_OTA_MANIFEST_MAX) {
        const int r = esp_http_client_read(client, body + total, ENG_OTA_MANIFEST_MAX + 1 - total);
        if (r <= 0) {
            break;
        }
        total += r;
    }
    const bool complete = body != NULL && esp_http_client_is_complete_data_received(client);
    http_close(client);
    if (body == NULL) {
        return ENG_TEXT("Out of memory.");
    }
    const esp_app_desc_t *app = esp_app_get_description();
    const bool valid = complete && total <= ENG_OTA_MANIFEST_MAX &&
                       eng_ota_manifest_parse(body, (size_t)total, url, ALLOW_HTTP, app->project_name,
                                              CONFIG_IDF_TARGET, (uint32_t)eng_ota_slot_size(), out);
    free(body);
    return valid ? NULL : ENG_TEXT("Invalid update information on the server.");
}

static void do_check(void)
{
    char url[ENG_OTA_URL_MAX];
    manifest_url(url, sizeof(url));
    if (url[0] == '\0') {
        fail(ENG_TEXT("No update server set."));
        return;
    }
    if (strncmp(url, "https://", 8) == 0 && !clock_valid()) {
        fail(ENG_TEXT("Waiting for the clock (needed for HTTPS)."));
        return;
    }
    eng_ota_candidate_t latest;
    const char *error = fetch_manifest(url, &latest);
    if (error != NULL) {
        fail(error);
        return;
    }
    const char *running = esp_app_get_description()->version;
    /* A later generation is only announced: it needs a complete installation. */
    const bool usb = latest.generation > ENG_OTA_GENERATION && eng_ota_version_newer(latest.version, running);
    eng_ota_candidate_t c = latest;
    bool same_generation = latest.generation == ENG_OTA_GENERATION;
    if (!same_generation) {
        /* The last firmware of this generation, if the server still offers one. */
        char gen_url[ENG_OTA_URL_MAX];
        if (eng_ota_generation_url(url, ENG_OTA_GENERATION, gen_url, sizeof(gen_url)) &&
            fetch_manifest(gen_url, &c) == NULL && c.generation == ENG_OTA_GENERATION) {
            same_generation = true;
        } else {
            ESP_LOGI(TAG, "No update file for generation %u", (unsigned)ENG_OTA_GENERATION);
        }
    }
    const bool newer = same_generation && eng_ota_version_newer(c.version, running);
    take();
    last_check_us = esp_timer_get_time();
    st.available = newer;
    candidate = c;
    snprintf(st.latest_version, sizeof(st.latest_version), "%s", same_generation ? c.version : "");
    snprintf(st.notes, sizeof(st.notes), "%s", newer ? c.notes : (usb ? latest.notes : ""));
    st.latest_size = same_generation ? c.size : 0;
    st.usb_only = usb;
    snprintf(st.usb_version, sizeof(st.usb_version), "%s", usb ? latest.version : "");
    snprintf(st.install_url, sizeof(st.install_url), "%s", usb ? latest.install_url : "");
    st.phase = ENG_OTA_IDLE;
    snprintf(st.message, sizeof(st.message), "%s",
             newer ? ENG_TEXT("A newer firmware is available.")
             : usb ? ENG_TEXT("A newer firmware is available. It can only be installed over USB.")
                   : ENG_TEXT("This firmware is up to date."));
    give();
    post_phase(ENG_OTA_IDLE);
    ESP_LOGI(TAG, "Server has version %s (generation %u), running %s (generation %u)%s%s", latest.version,
             (unsigned)latest.generation, running, (unsigned)ENG_OTA_GENERATION,
             newer ? ": update available" : "", usb ? ": complete installation over USB needed" : "");
}

/* ---- writing ------------------------------------------------------------------ */

static const char *check_head(const uint8_t *head)
{
    const esp_image_header_t *image = (const esp_image_header_t *)head;
    const esp_app_desc_t *desc = (const esp_app_desc_t *)(head + DESC_OFFSET);
    eng_ota_image_info_t info;
    memcpy(&info, head + DESC_OFFSET + sizeof(esp_app_desc_t), sizeof(info));
    if (image->magic != ESP_IMAGE_HEADER_MAGIC || desc->magic_word != ESP_APP_DESC_MAGIC_WORD) {
        return ENG_TEXT("This is not a firmware file.");
    }
    if (image->chip_id != CONFIG_IDF_FIRMWARE_CHIP_ID) {
        return ENG_TEXT("This firmware is for another chip.");
    }
    const esp_app_desc_t *running = esp_app_get_description();
    if (strncmp(desc->project_name, running->project_name, sizeof(desc->project_name)) != 0) {
        return ENG_TEXT("This firmware is for another project.");
    }
    if (memcmp(desc->app_elf_sha256, running->app_elf_sha256, sizeof(desc->app_elf_sha256)) == 0) {
        return ENG_TEXT("This firmware is already installed.");
    }
    const uint32_t generation = eng_ota_image_generation(&info);
    if (generation != ENG_OTA_GENERATION) {
        ESP_LOGW(TAG, "Image has update generation %u, this firmware %u", (unsigned)generation,
                 (unsigned)ENG_OTA_GENERATION);
        return ENG_TEXT("This firmware cannot be installed by update. Install it completely over USB.");
    }
    return NULL;
}

static void writer_abort(void)
{
    if (w.active) {
        esp_ota_abort(w.handle);
        psa_hash_abort(&w.hash);
        w.active = false;
    }
}

/* Called with the operation slot claimed. Returns an English error or NULL. */
static const char *writer_begin(size_t size)
{
    const char *reason = guard ? guard() : NULL;
    if (reason != NULL) {
        return reason;
    }
    w.part = esp_ota_get_next_update_partition(NULL);
    if (w.part == NULL) {
        return ENG_TEXT("This device has no update slot.");
    }
    if (size > w.part->size) {
        return ENG_TEXT("The firmware is too large for the update slot.");
    }
    if (psa_crypto_init() != PSA_SUCCESS) {
        return ENG_TEXT("Out of memory.");
    }
    w.hash = psa_hash_operation_init();
    if (psa_hash_setup(&w.hash, PSA_ALG_SHA_256) != PSA_SUCCESS) {
        return ENG_TEXT("Out of memory.");
    }
    /* Sequential writes erase sector by sector instead of the whole slot up front. */
    if (esp_ota_begin(w.part, OTA_WITH_SEQUENTIAL_WRITES, &w.handle) != ESP_OK) {
        psa_hash_abort(&w.hash);
        return ENG_TEXT("The firmware could not be written.");
    }
    w.head_len = 0;
    w.active = true;
    take();
    st.total = (uint32_t)size;
    give();
    ESP_LOGI(TAG, "Writing update to %s (%u bytes)", w.part->label, (unsigned)size);
    return NULL;
}

static const char *writer_write(const uint8_t *data, size_t len)
{
    if (w.head_len < HEAD_LEN) {
        const size_t n = len < HEAD_LEN - w.head_len ? len : HEAD_LEN - w.head_len;
        memcpy(w.head + w.head_len, data, n);
        w.head_len += n;
        if (w.head_len == HEAD_LEN) {
            const char *error = check_head(w.head);
            if (error != NULL) {
                return error;
            }
        }
    }
    take();
    const uint32_t done = st.done;
    give();
    if (done + len > w.part->size) {
        return ENG_TEXT("The firmware is too large for the update slot.");
    }
    if (psa_hash_update(&w.hash, data, len) != PSA_SUCCESS || esp_ota_write(w.handle, data, len) != ESP_OK) {
        return ENG_TEXT("The firmware could not be written.");
    }
    take();
    st.done += (uint32_t)len;
    give();
    return NULL;
}

/* Checks the image, selects it and restarts. `sha256` may be NULL. */
static const char *writer_finish(const uint8_t *sha256)
{
    uint8_t digest[32];
    size_t digest_len = 0;
    const bool hashed = psa_hash_finish(&w.hash, digest, sizeof(digest), &digest_len) == PSA_SUCCESS &&
                        digest_len == sizeof(digest);
    if (w.head_len < HEAD_LEN) {
        writer_abort();
        return ENG_TEXT("This is not a firmware file.");
    }
    if (!hashed || (sha256 != NULL && memcmp(digest, sha256, sizeof(digest)) != 0)) {
        esp_ota_abort(w.handle);
        w.active = false;
        return ENG_TEXT("The downloaded firmware is damaged.");
    }
    w.active = false;
    const esp_err_t err = esp_ota_end(w.handle); /* verifies the image; consumes the handle */
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Image check failed: %s", esp_err_to_name(err));
        return ENG_TEXT("The firmware is invalid.");
    }
    esp_app_desc_t desc;
    if (esp_ota_get_partition_description(w.part, &desc) != ESP_OK) {
        return ENG_TEXT("The firmware is invalid.");
    }
    const char *reason = guard ? guard() : NULL;
    if (reason != NULL) {
        return reason;
    }
    if (esp_ota_set_boot_partition(w.part) != ESP_OK) {
        return ENG_TEXT("The firmware could not be written.");
    }
    ESP_LOGI(TAG, "Firmware %s installed in %s; restarting", desc.version, w.part->label);
    set_phase(ENG_OTA_RESTARTING, ENG_TEXT("Update installed. Restarting…"));
    eng_system_restart(2000);
    return NULL;
}

/* ---- install from the server ---------------------------------------------------- */

static void do_install(void)
{
    take();
    const eng_ota_candidate_t c = candidate;
    give();
    const char *error = writer_begin(c.size);
    if (error != NULL) {
        fail(error);
        return;
    }
    if (strncmp(c.url, "https://", 8) == 0 && !clock_valid()) {
        writer_abort();
        fail(ENG_TEXT("Waiting for the clock (needed for HTTPS)."));
        return;
    }
    int64_t length = 0;
    esp_http_client_handle_t client = http_open(c.url, &length, &error);
    if (client == NULL) {
        writer_abort();
        fail(error);
        return;
    }
    uint8_t *buf = malloc(CHUNK);
    if (buf == NULL || (length > 0 && length != (int64_t)c.size)) {
        error = buf ? ENG_TEXT("Invalid update information on the server.") : ENG_TEXT("Out of memory.");
    }
    uint32_t received = 0;
    while (error == NULL && received < c.size) {
        const int r = esp_http_client_read(client, (char *)buf, CHUNK);
        if (r <= 0) {
            error = ENG_TEXT("Download interrupted.");
            break;
        }
        if (received + (uint32_t)r > c.size) {
            error = ENG_TEXT("The downloaded firmware is damaged.");
            break;
        }
        error = writer_write(buf, (size_t)r);
        received += (uint32_t)r;
    }
    free(buf);
    http_close(client);
    if (error != NULL) {
        writer_abort();
        fail(error);
        return;
    }
    error = writer_finish(c.sha256);
    if (error != NULL) {
        fail(error);
    }
}

/* ---- tasks ---------------------------------------------------------------------- */

static void check_task(void *arg)
{
    (void)arg;
    do_check();
    vTaskDelete(NULL);
}

static void install_task(void *arg)
{
    (void)arg;
    do_install();
    vTaskDelete(NULL);
}

static esp_err_t spawn(TaskFunction_t fn, const char *name)
{
    if (eng_task_create(fn, name, TASK_STACK, NULL, 4, NULL) != pdPASS) {
        fail(ENG_TEXT("Out of memory."));
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t eng_ota_check(void)
{
    char url[ENG_OTA_URL_MAX];
    manifest_url(url, sizeof(url));
    if (url[0] == '\0' || !claim(ENG_OTA_CHECKING)) {
        return ESP_ERR_INVALID_STATE;
    }
    return spawn(check_task, "eng_ota_check");
}

esp_err_t eng_ota_install(const char *version)
{
    take();
    const bool match = st.available && version != NULL && strcmp(version, candidate.version) == 0;
    give();
    if (!match) {
        return ESP_ERR_NOT_FOUND;
    }
    if (!claim(ENG_OTA_DOWNLOADING)) {
        return ESP_ERR_INVALID_STATE;
    }
    return spawn(install_task, "eng_ota_install");
}

/* ---- write API -------------------------------------------------------------------- */

esp_err_t eng_ota_write_begin(size_t size)
{
    if (!claim(ENG_OTA_RECEIVING)) {
        return ESP_ERR_INVALID_STATE;
    }
    const char *error = writer_begin(size);
    if (error != NULL) {
        fail(error);
        return size > eng_ota_slot_size() ? ESP_ERR_INVALID_SIZE : ESP_ERR_INVALID_STATE;
    }
    return ESP_OK;
}

esp_err_t eng_ota_write(const void *data, size_t len)
{
    if (!w.active) {
        return ESP_ERR_INVALID_STATE;
    }
    const char *error = writer_write(data, len);
    if (error != NULL) {
        writer_abort();
        fail(error);
        return ESP_ERR_INVALID_ARG;
    }
    return ESP_OK;
}

esp_err_t eng_ota_write_end(bool commit)
{
    if (!w.active) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!commit) {
        writer_abort();
        fail(ENG_TEXT("Update cancelled."));
        return ESP_OK;
    }
    const char *error = writer_finish(NULL);
    if (error != NULL) {
        fail(error);
        return ESP_ERR_INVALID_ARG;
    }
    return ESP_OK;
}

/* ---- status ------------------------------------------------------------------------ */

void eng_ota_get_status(eng_ota_status_t *out)
{
    char url[ENG_OTA_URL_MAX];
    manifest_url(url, sizeof(url));
    take();
    *out = st;
    out->configured = url[0] != '\0';
    out->last_check_age_s = last_check_us ? (int32_t)((esp_timer_get_time() - last_check_us) / 1000000) : -1;
    give();
    out->generation = ENG_OTA_GENERATION;
}

uint32_t eng_ota_generation(void)
{
    return ENG_OTA_GENERATION;
}

void eng_ota_set_guard(eng_ota_guard_t g)
{
    guard = g;
}

void eng_ota_set_health_check(eng_ota_health_check_t check)
{
    health_check = check;
}

/* ---- boot confirmation, automatic checks ------------------------------------------- */

static void read_boot_state(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    esp_ota_img_states_t state;
    st.pending_verify = running && esp_ota_get_state_partition(running, &state) == ESP_OK &&
                        state == ESP_OTA_IMG_PENDING_VERIFY;
    const esp_partition_t *invalid = esp_ota_get_last_invalid_partition();
    esp_app_desc_t desc;
    if (invalid != NULL && esp_ota_get_partition_description(invalid, &desc) == ESP_OK) {
        snprintf(st.rejected_version, sizeof(st.rejected_version), "%s", desc.version);
    }
#ifdef CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
    st.rollback = true;
#endif
}

static void confirm_boot(void)
{
    take();
    const bool pending = st.pending_verify;
    give();
    if (!pending) {
        return;
    }
    const char *version = esp_app_get_description()->version;
    if (health_check != NULL && !health_check()) {
        ESP_LOGE(TAG, "Health check failed; rejecting firmware %s", version);
        esp_ota_mark_app_invalid_rollback_and_reboot();
        return; /* only reached without a previous firmware */
    }
    if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
        take();
        st.pending_verify = false;
        give();
        ESP_LOGI(TAG, "Firmware %s confirmed", version);
    }
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    if (id == ENG_EVENT_SYSTEM_STABLE) {
        stable_since_us = esp_timer_get_time();
        confirm_boot();
    } else if (id == ENG_EVENT_SETTING_CHANGED) {
        const eng_event_setting_t *s = data;
        if (strcmp(s->module, MODULE) == 0 && strcmp(s->key, "url") == 0) {
            take(); /* another server: forget the old result */
            st.available = false;
            st.latest_version[0] = '\0';
            st.notes[0] = '\0';
            st.usb_only = false;
            st.usb_version[0] = '\0';
            st.install_url[0] = '\0';
            last_check_us = 0;
            last_attempt_us = 0;
            if (st.phase == ENG_OTA_FAILED) {
                st.phase = ENG_OTA_IDLE;
                st.message[0] = '\0';
            }
            give();
        }
    }
}

static void on_timer(void *arg)
{
    (void)arg;
    if (!eng_hw_active()) {
        return; /* maker mode not set up: no automatic update checks */
    }
    const int64_t interval = check_interval_s();
    const int64_t now = esp_timer_get_time();
    if (interval == 0 || stable_since_us == 0 || now - stable_since_us < FIRST_CHECK_DELAY_S * 1000000LL) {
        return;
    }
    char url[ENG_OTA_URL_MAX];
    manifest_url(url, sizeof(url));
    if (url[0] == '\0' || (strncmp(url, "https://", 8) == 0 && !clock_valid())) {
        return;
    }
    take();
    const int64_t last = last_check_us, attempt = last_attempt_us;
    give();
    const bool due = (last == 0 || now - last >= interval * 1000000LL) &&
                     (attempt == 0 || now - attempt >= RETRY_AFTER_S * 1000000LL);
    if (due) {
        last_attempt_us = now;
        eng_ota_check();
    }
}

/* ---- module ------------------------------------------------------------------------- */

static esp_err_t ota_init(void)
{
    lock = xSemaphoreCreateMutex();
    if (lock == NULL) {
        return ESP_ERR_NO_MEM;
    }
    read_boot_state();
    if (st.pending_verify) {
        ESP_LOGI(TAG, "New firmware; confirmed once the system is stable");
    }
    if (st.rejected_version[0]) {
        ESP_LOGW(TAG, "Firmware %s was rejected", st.rejected_version);
    }
    esp_err_t err = eng_settings_register(MODULE, settings, ENG_ARRAY_SIZE(settings));
    /* Boot confirmation runs even when the module is switched off. */
    if (err == ESP_OK) {
        err = esp_event_handler_register(ENG_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    }
    return err;
}

static esp_err_t ota_start(void)
{
    if (esp_ota_get_next_update_partition(NULL) == NULL) {
        ESP_LOGW(TAG, "No update slot in the partition table");
    }
    const esp_timer_create_args_t args = {.callback = on_timer, .name = "eng_ota"};
    esp_err_t err = esp_timer_create(&args, &timer);
    if (err == ESP_OK) {
        err = esp_timer_start_periodic(timer, TIMER_PERIOD_US);
    }
    if (err == ESP_OK) {
        take();
        started = true;
        give();
    }
    return err;
}

static void ota_stop(void)
{
    if (timer) {
        esp_timer_stop(timer);
    }
    take();
    started = false;
    give();
}

static void ota_describe(eng_status_t *s)
{
    eng_ota_status_t o;
    eng_ota_get_status(&o);
    const esp_partition_t *running = esp_ota_get_running_partition();
    eng_status_add(s, "Firmware", "%s", esp_app_get_description()->version);
    eng_status_add(s, "Update generation", "%u", (unsigned)ENG_OTA_GENERATION);
    eng_status_add(s, "App slot", "%s", running ? running->label : "?");
    eng_status_add(s, "Rollback protection", "%s", o.rollback ? "on" : "off");
    eng_status_add(s, "Update server", "%s", o.configured ? "set" : "not set");
    if (o.available) {
        eng_status_add(s, "Update available", "%s", o.latest_version);
    }
    if (o.usb_only) {
        eng_status_add(s, "Installation over USB available", "%s", o.usb_version);
    }
}

static eng_module_t ota_module = {
    .name = "ota",
    .title = "Updates",
    .init = ota_init,
    .start = ota_start,
    .stop = ota_stop,
    .describe = ota_describe,
    .can_disable = true,
};
ENG_MODULE_REGISTER(ota_module);
