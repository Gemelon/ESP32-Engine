/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Glue component between eng_storage and eng_web: file manager page
 * ("Administration -> Files") and its API.
 */

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cJSON.h"
#include "eng_core.h"
#include "eng_storage.h"
#include "eng_storage_path.h"
#include "eng_web.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "eng_storage_web";

extern const uint8_t files_html_start[] asm("_binary_files_html_start");
extern const uint8_t files_html_end[] asm("_binary_files_html_end");
extern const uint8_t files_js_start[] asm("_binary_files_js_start");
extern const uint8_t files_js_end[] asm("_binary_files_js_end");
extern const uint8_t settings_html_start[] asm("_binary_storage_settings_html_start");
extern const uint8_t settings_html_end[] asm("_binary_storage_settings_html_end");
extern const uint8_t settings_js_start[] asm("_binary_storage_settings_js_start");
extern const uint8_t settings_js_end[] asm("_binary_storage_settings_js_end");

#define IO_CHUNK 4096
#define PATH_MAX_LEN 300
#define LOCK_TIMEOUT pdMS_TO_TICKS(3000)
#define MAX_ENTRIES 500

static volatile bool formatting[ENG_STORAGE_MEDIUM_COUNT];

/* ---- helpers ------------------------------------------------------------- */

static esp_err_t send_cjson(httpd_req_t *req, const char *status, cJSON *root)
{
    char *body = root ? cJSON_PrintUnformatted(root) : NULL;
    cJSON_Delete(root);
    if (body == NULL) {
        return eng_web_send_error(req, "500 Internal Server Error", "Out of memory.");
    }
    const esp_err_t err = eng_web_send_json(req, status, body);
    cJSON_free(body);
    return err;
}

/* Reads and URL-decodes one query parameter. */
static bool query_param(httpd_req_t *req, const char *key, char *out, size_t len)
{
    const size_t qlen = httpd_req_get_url_query_len(req);
    if (qlen == 0 || qlen > 1024) {
        return false;
    }
    char *query = malloc(qlen + 1);
    char *raw = malloc(len * 3 + 1);
    bool ok = false;
    if (query && raw && httpd_req_get_url_query_str(req, query, qlen + 1) == ESP_OK &&
        httpd_query_key_value(query, key, raw, len * 3 + 1) == ESP_OK) {
        ok = eng_storage_url_decode(raw, out, len);
    }
    free(query);
    free(raw);
    return ok;
}

static bool medium_param(httpd_req_t *req, eng_storage_medium_t *m)
{
    char name[8];
    return query_param(req, "m", name, sizeof(name)) && eng_storage_medium_from_name(name, m);
}

/* Normalizes `rel` and builds the absolute path. */
static bool resolve(eng_storage_medium_t m, const char *rel, char *norm, size_t norm_len, char *abs,
                    size_t abs_len)
{
    return eng_storage_path_normalize(rel ? rel : "", norm, norm_len) &&
           eng_storage_path(m, norm, abs, abs_len) == ESP_OK;
}

static esp_err_t storage_error(httpd_req_t *req, esp_err_t err)
{
    if (err == ESP_ERR_TIMEOUT) {
        return eng_web_send_error(req, "503 Service Unavailable", "Storage is busy. Try again.");
    }
    return eng_web_send_error(req, "409 Conflict", "Storage is not available.");
}

static esp_err_t errno_error(httpd_req_t *req, int e)
{
    switch (e) {
    case ENOENT: return eng_web_send_error(req, "404 Not Found", "Not found.");
    case EEXIST: return eng_web_send_error(req, "409 Conflict", "A file or folder with this name exists.");
    case ENOTEMPTY: return eng_web_send_error(req, "409 Conflict", "The folder is not empty.");
    case ENOSPC: return eng_web_send_error(req, "507 Insufficient Storage", "Storage is full.");
    default: return eng_web_send_error(req, "500 Internal Server Error", "The operation failed.");
    }
}

/* Parses {"m": "...", <key>: "..."} from the body. */
static cJSON *read_json(httpd_req_t *req, eng_storage_medium_t *m)
{
    char *body = NULL;
    if (eng_web_read_body(req, 1024, &body) != ESP_OK) {
        return NULL;
    }
    cJSON *root = cJSON_Parse(body);
    free(body);
    const cJSON *medium = cJSON_GetObjectItemCaseSensitive(root, "m");
    if (!cJSON_IsString(medium) || !eng_storage_medium_from_name(medium->valuestring, m)) {
        cJSON_Delete(root);
        return NULL;
    }
    return root;
}

static const char *json_str(const cJSON *root, const char *key)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, key);
    return cJSON_IsString(item) ? item->valuestring : NULL;
}

/* ---- GET /api/storage ------------------------------------------------------ */

static esp_err_t status_get(httpd_req_t *req)
{
    static const char *const titles[] = {"Internal memory", "SD card"};
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "formatAllowed", eng_storage_format_allowed());
    cJSON *media = cJSON_AddArrayToObject(root, "media");
    for (int m = 0; m < ENG_STORAGE_MEDIUM_COUNT; ++m) {
        eng_storage_info_t i;
        eng_storage_get_info((eng_storage_medium_t)m, &i);
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "id", eng_storage_medium_name((eng_storage_medium_t)m));
        cJSON_AddStringToObject(item, "title", titles[m]);
        cJSON_AddBoolToObject(item, "configured", i.configured);
        cJSON_AddBoolToObject(item, "present", i.present);
        cJSON_AddBoolToObject(item, "mounted", i.mounted);
        cJSON_AddBoolToObject(item, "needsFormat", i.needs_format);
        cJSON_AddBoolToObject(item, "formatting", formatting[m]);
        if (i.size_known) {
            cJSON_AddNumberToObject(item, "total", (double)i.total_bytes);
            cJSON_AddNumberToObject(item, "used", (double)i.used_bytes);
        }
        cJSON_AddStringToObject(item, "message", i.message);
        cJSON_AddItemToArray(media, item);
    }
    return send_cjson(req, "200 OK", root);
}

/* ---- GET /api/storage/list?m=&path= ---------------------------------------- */

static int compare_entries(const void *a, const void *b)
{
    const cJSON *x = *(const cJSON *const *)a;
    const cJSON *y = *(const cJSON *const *)b;
    const bool dx = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(x, "dir"));
    const bool dy = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(y, "dir"));
    if (dx != dy) {
        return dx ? -1 : 1;
    }
    return strcasecmp(cJSON_GetObjectItemCaseSensitive(x, "name")->valuestring,
                      cJSON_GetObjectItemCaseSensitive(y, "name")->valuestring);
}

static esp_err_t list_get(httpd_req_t *req)
{
    eng_storage_medium_t m;
    char rel[PATH_MAX_LEN] = "";
    char norm[PATH_MAX_LEN], abs[PATH_MAX_LEN + 32], child[PATH_MAX_LEN + 300];
    if (!medium_param(req, &m)) {
        return eng_web_send_error(req, "400 Bad Request", "Unknown storage.");
    }
    query_param(req, "path", rel, sizeof(rel));
    if (!resolve(m, rel, norm, sizeof(norm), abs, sizeof(abs))) {
        return eng_web_send_error(req, "400 Bad Request", "Invalid path.");
    }
    esp_err_t err = eng_storage_acquire(m, LOCK_TIMEOUT);
    if (err != ESP_OK) {
        return storage_error(req, err);
    }
    DIR *dir = opendir(abs);
    if (dir == NULL) {
        const int e = errno;
        eng_storage_release(m);
        return errno_error(req, e);
    }
    cJSON **items = calloc(MAX_ENTRIES, sizeof(*items));
    size_t count = 0;
    bool truncated = false;
    struct dirent *entry;
    while (items && (entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (count >= MAX_ENTRIES) {
            truncated = true;
            break;
        }
        struct stat st = {0};
        const int n = snprintf(child, sizeof(child), "%s/%s", abs, entry->d_name);
        const bool have = n > 0 && (size_t)n < sizeof(child) && stat(child, &st) == 0;
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "name", entry->d_name);
        const bool is_dir = have ? S_ISDIR(st.st_mode) : entry->d_type == DT_DIR;
        cJSON_AddBoolToObject(item, "dir", is_dir);
        if (have && !is_dir) {
            cJSON_AddNumberToObject(item, "size", (double)st.st_size);
        }
        if (have && st.st_mtime > 0) {
            cJSON_AddNumberToObject(item, "mtime", (double)st.st_mtime);
        }
        items[count++] = item;
    }
    closedir(dir);
    eng_storage_release(m);
    if (items == NULL) {
        return eng_web_send_error(req, "500 Internal Server Error", "Out of memory.");
    }
    qsort(items, count, sizeof(*items), compare_entries);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "path", norm);
    cJSON_AddBoolToObject(root, "truncated", truncated);
    cJSON *list = cJSON_AddArrayToObject(root, "entries");
    for (size_t i = 0; i < count; ++i) {
        cJSON_AddItemToArray(list, items[i]);
    }
    free(items);
    return send_cjson(req, "200 OK", root);
}

/* ---- GET /api/storage/download?m=&path= ------------------------------------ */

static void content_disposition(httpd_req_t *req, const char *name, char *buf, size_t len)
{
    /* RFC 5987: filename*=UTF-8''percent-encoded */
    size_t n = (size_t)snprintf(buf, len, "attachment; filename*=UTF-8''");
    static const char hex[] = "0123456789ABCDEF";
    for (const unsigned char *c = (const unsigned char *)name; *c && n + 4 < len; ++c) {
        const bool plain = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') ||
                           (*c >= '0' && *c <= '9') || *c == '.' || *c == '-' || *c == '_';
        if (plain) {
            buf[n++] = (char)*c;
        } else {
            buf[n++] = '%';
            buf[n++] = hex[*c >> 4];
            buf[n++] = hex[*c & 15];
        }
    }
    buf[n] = '\0';
    httpd_resp_set_hdr(req, "Content-Disposition", buf);
}

static esp_err_t download_get(httpd_req_t *req)
{
    eng_storage_medium_t m;
    char rel[PATH_MAX_LEN];
    char norm[PATH_MAX_LEN], abs[PATH_MAX_LEN + 32];
    if (!medium_param(req, &m) || !query_param(req, "path", rel, sizeof(rel)) ||
        !resolve(m, rel, norm, sizeof(norm), abs, sizeof(abs)) || norm[0] == '\0') {
        return eng_web_send_error(req, "400 Bad Request", "Invalid path.");
    }
    esp_err_t err = eng_storage_acquire(m, LOCK_TIMEOUT);
    if (err != ESP_OK) {
        return storage_error(req, err);
    }
    struct stat st;
    FILE *f = NULL;
    if (stat(abs, &st) != 0 || !S_ISREG(st.st_mode) || (f = fopen(abs, "rb")) == NULL) {
        eng_storage_release(m);
        return eng_web_send_error(req, "404 Not Found", "File not found.");
    }
    char *buf = malloc(IO_CHUNK);
    if (buf == NULL) {
        fclose(f);
        eng_storage_release(m);
        return eng_web_send_error(req, "500 Internal Server Error", "Out of memory.");
    }
    const char *name = strrchr(norm, '/');
    char header[400];
    content_disposition(req, name ? name + 1 : norm, header, sizeof(header));
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    err = ESP_OK;
    size_t n;
    while ((n = fread(buf, 1, IO_CHUNK, f)) > 0) {
        if ((err = httpd_resp_send_chunk(req, buf, (ssize_t)n)) != ESP_OK) {
            break;
        }
    }
    const bool read_error = ferror(f) != 0;
    fclose(f);
    free(buf);
    eng_storage_release(m);
    if (err != ESP_OK || read_error) {
        ESP_LOGW(TAG, "Download of %s aborted", norm);
        httpd_resp_send_chunk(req, NULL, 0);
        return ESP_FAIL; /* closes the connection: the client sees an incomplete file */
    }
    return httpd_resp_send_chunk(req, NULL, 0);
}

/* ---- POST /api/storage/upload?m=&path=<dir>&name=<file>&overwrite=1 --------- */

static esp_err_t upload_post(httpd_req_t *req)
{
    eng_storage_medium_t m;
    char dir_rel[PATH_MAX_LEN] = "", name[256], flag[4] = "0";
    char norm[PATH_MAX_LEN], dir_abs[PATH_MAX_LEN + 32];
    char target[PATH_MAX_LEN + 300], temp[PATH_MAX_LEN + 310];
    if (!medium_param(req, &m) || !query_param(req, "name", name, sizeof(name)) ||
        !eng_storage_name_valid(name)) {
        return eng_web_send_error(req, "400 Bad Request", "Invalid file name.");
    }
    query_param(req, "path", dir_rel, sizeof(dir_rel));
    query_param(req, "overwrite", flag, sizeof(flag));
    const bool overwrite = strcmp(flag, "1") == 0;
    if (!resolve(m, dir_rel, norm, sizeof(norm), dir_abs, sizeof(dir_abs)) ||
        snprintf(target, sizeof(target), "%s/%s", dir_abs, name) >= (int)sizeof(target) ||
        snprintf(temp, sizeof(temp), "%s.upload", target) >= (int)sizeof(temp)) {
        return eng_web_send_error(req, "400 Bad Request", "Invalid path.");
    }
    esp_err_t err = eng_storage_acquire(m, LOCK_TIMEOUT);
    if (err != ESP_OK) {
        return storage_error(req, err);
    }
    struct stat st;
    if (stat(target, &st) == 0 && (!overwrite || S_ISDIR(st.st_mode))) {
        eng_storage_release(m);
        return errno_error(req, EEXIST);
    }
    FILE *f = fopen(temp, "wb");
    char *buf = f ? malloc(IO_CHUNK) : NULL;
    if (buf == NULL) {
        const int e = errno;
        if (f) {
            fclose(f);
            unlink(temp);
        }
        eng_storage_release(m);
        return errno_error(req, f ? ENOMEM : e);
    }
    size_t remaining = req->content_len;
    int failure = 0;
    while (remaining > 0) {
        const int r = httpd_req_recv(req, buf, remaining < IO_CHUNK ? remaining : IO_CHUNK);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (r <= 0) {
            failure = EIO;
            break;
        }
        if (fwrite(buf, 1, (size_t)r, f) != (size_t)r) {
            failure = errno ? errno : ENOSPC;
            break;
        }
        remaining -= (size_t)r;
    }
    free(buf);
    if (fclose(f) != 0 && failure == 0) {
        failure = errno ? errno : EIO;
    }
    if (failure == 0) {
        if (overwrite) {
            unlink(target); /* FAT cannot rename over an existing file */
        }
        if (rename(temp, target) != 0) {
            failure = errno;
        }
    }
    if (failure != 0) {
        unlink(temp);
    }
    eng_storage_release(m);
    eng_storage_notify_changed(m);
    if (failure == EIO) {
        ESP_LOGW(TAG, "Upload of %s aborted", name);
        return ESP_FAIL;
    }
    if (failure != 0) {
        return errno_error(req, failure);
    }
    return eng_web_send_json(req, "201 Created", "{\"ok\":true}");
}

/* ---- POST mkdir / delete / rename ----------------------------------------- */

static esp_err_t mkdir_post(httpd_req_t *req)
{
    eng_storage_medium_t m;
    cJSON *root = read_json(req, &m);
    char norm[PATH_MAX_LEN], abs[PATH_MAX_LEN + 32];
    if (root == NULL || !resolve(m, json_str(root, "path"), norm, sizeof(norm), abs, sizeof(abs)) ||
        norm[0] == '\0') {
        cJSON_Delete(root);
        return eng_web_send_error(req, "400 Bad Request", "Invalid folder name.");
    }
    cJSON_Delete(root);
    esp_err_t err = eng_storage_acquire(m, LOCK_TIMEOUT);
    if (err != ESP_OK) {
        return storage_error(req, err);
    }
    const int rc = mkdir(abs, 0775);
    const int e = errno;
    eng_storage_release(m);
    eng_storage_notify_changed(m);
    return rc == 0 ? eng_web_send_json(req, "201 Created", "{\"ok\":true}") : errno_error(req, e);
}

static esp_err_t delete_post(httpd_req_t *req)
{
    eng_storage_medium_t m;
    cJSON *root = read_json(req, &m);
    char norm[PATH_MAX_LEN], abs[PATH_MAX_LEN + 32];
    if (root == NULL || !resolve(m, json_str(root, "path"), norm, sizeof(norm), abs, sizeof(abs)) ||
        norm[0] == '\0') {
        cJSON_Delete(root);
        return eng_web_send_error(req, "400 Bad Request", "Invalid path.");
    }
    cJSON_Delete(root);
    esp_err_t err = eng_storage_acquire(m, LOCK_TIMEOUT);
    if (err != ESP_OK) {
        return storage_error(req, err);
    }
    struct stat st = {0};
    int rc = stat(abs, &st);
    if (rc == 0) {
        /* Folders only when empty: no recursive deletion. */
        rc = S_ISDIR(st.st_mode) ? rmdir(abs) : unlink(abs);
    }
    int e = errno;
    if (rc != 0 && e == EACCES && S_ISDIR(st.st_mode)) {
        e = ENOTEMPTY; /* FatFs reports a non-empty folder as EACCES */
    }
    eng_storage_release(m);
    eng_storage_notify_changed(m);
    return rc == 0 ? eng_web_send_json(req, "200 OK", "{\"ok\":true}") : errno_error(req, e);
}

static esp_err_t rename_post(httpd_req_t *req)
{
    eng_storage_medium_t m;
    cJSON *root = read_json(req, &m);
    char from_n[PATH_MAX_LEN], from[PATH_MAX_LEN + 32], to_n[PATH_MAX_LEN], to[PATH_MAX_LEN + 32];
    if (root == NULL || !resolve(m, json_str(root, "from"), from_n, sizeof(from_n), from, sizeof(from)) ||
        !resolve(m, json_str(root, "to"), to_n, sizeof(to_n), to, sizeof(to)) || from_n[0] == '\0' ||
        to_n[0] == '\0') {
        cJSON_Delete(root);
        return eng_web_send_error(req, "400 Bad Request", "Invalid name.");
    }
    cJSON_Delete(root);
    /* Moving a folder into itself would orphan it. */
    const size_t fl = strlen(from_n);
    if (strncmp(to_n, from_n, fl) == 0 && to_n[fl] == '/') {
        return eng_web_send_error(req, "400 Bad Request", "A folder cannot be moved into itself.");
    }
    esp_err_t err = eng_storage_acquire(m, LOCK_TIMEOUT);
    if (err != ESP_OK) {
        return storage_error(req, err);
    }
    struct stat st;
    int rc, e;
    if (stat(to, &st) == 0) {
        rc = -1;
        e = EEXIST;
    } else {
        rc = rename(from, to);
        e = errno;
    }
    eng_storage_release(m);
    return rc == 0 ? eng_web_send_json(req, "200 OK", "{\"ok\":true}") : errno_error(req, e);
}

/* ---- POST /api/storage/format {"m":"sd","confirm":true} ------------------ */

static void format_task(void *arg)
{
    const eng_storage_medium_t m = (eng_storage_medium_t)(intptr_t)arg;
    const esp_err_t err = eng_storage_format(m);
    ESP_LOGI(TAG, "Format of %s finished: %s", eng_storage_medium_name(m), esp_err_to_name(err));
    formatting[m] = false;
    vTaskDelete(NULL);
}

static esp_err_t format_post(httpd_req_t *req)
{
    if (!eng_storage_format_allowed()) {
        return eng_web_send_error(req, "403 Forbidden", "Formatting is disabled in the firmware.");
    }
    eng_storage_medium_t m;
    cJSON *root = read_json(req, &m);
    const bool confirmed = root && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "confirm"));
    cJSON_Delete(root);
    if (!confirmed) {
        return eng_web_send_error(req, "400 Bad Request", "Confirmation missing.");
    }
    eng_storage_info_t info;
    eng_storage_get_info(m, &info);
    if (!info.configured || (!info.mounted && !info.needs_format)) {
        return eng_web_send_error(req, "409 Conflict", "Nothing to format.");
    }
    if (formatting[m]) {
        return eng_web_send_error(req, "409 Conflict", "Formatting is already running.");
    }
    formatting[m] = true;
    /* Formatting a large card takes long; do not block the web server. */
    if (eng_task_create(format_task, "eng_format", 6144, (void *)(intptr_t)m, 4, NULL) != pdPASS) {
        formatting[m] = false;
        return eng_web_send_error(req, "500 Internal Server Error", "Out of memory.");
    }
    return eng_web_send_json(req, "202 Accepted", "{\"ok\":true}");
}

/* ---- module ------------------------------------------------------------------ */

static const eng_web_route_t routes[] = {
    {.uri = "/api/storage", .method = HTTP_GET, .handler = status_get, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/storage/list", .method = HTTP_GET, .handler = list_get, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/storage/download", .method = HTTP_GET, .handler = download_get, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/storage/upload", .method = HTTP_POST, .handler = upload_post, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/storage/mkdir", .method = HTTP_POST, .handler = mkdir_post, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/storage/delete", .method = HTTP_POST, .handler = delete_post, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/storage/rename", .method = HTTP_POST, .handler = rename_post, .access = ENG_WEB_ACCESS_PROTECTED},
    {.uri = "/api/storage/format", .method = HTTP_POST, .handler = format_post, .access = ENG_WEB_ACCESS_PROTECTED},
};

static eng_web_page_t page = {
    .id = "files",
    .title = "Files",
    .placement = ENG_WEB_PLACEMENT_TAB,
    .section = ENG_WEB_SECTION_ADMIN,
    .order = 150,
};

/* Formatting lives in the Storage card of the settings page, away from the
 * everyday file operations. */
static eng_web_page_t settings_page = {
    .id = "storage-settings",
    .title = "Storage",
    .placement = ENG_WEB_PLACEMENT_SETTINGS,
    .settings_group = "storage",
    .advanced = true,
};

static esp_err_t storage_web_init(void)
{
    page.html = files_html_start;
    page.html_len = (size_t)(files_html_end - files_html_start);
    page.js = files_js_start;
    page.js_len = (size_t)(files_js_end - files_js_start);
    settings_page.html = settings_html_start;
    settings_page.html_len = (size_t)(settings_html_end - settings_html_start);
    settings_page.js = settings_js_start;
    settings_page.js_len = (size_t)(settings_js_end - settings_js_start);
    esp_err_t err = eng_web_register_page(&page);
    if (err == ESP_OK && eng_storage_format_allowed()) {
        err = eng_web_register_page(&settings_page);
    }
    for (size_t i = 0; err == ESP_OK && i < ENG_ARRAY_SIZE(routes); ++i) {
        err = eng_web_register_route(&routes[i]);
    }
    return err;
}

static const char *const deps[] = {"storage", "web", NULL};

static eng_module_t storage_web_module = {
    .name = "storage_web",
    .title = "File manager",
    .depends = deps,
    .init = storage_web_init,
};
ENG_MODULE_REGISTER(storage_web_module);
