/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Glue component: skin folders "skins/<name>/" from eng_storage, SD card
 * first, then internal memory.
 */

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "eng_core.h"
#include "eng_skins.h"
#include "eng_storage.h"

#define DIR_NAME "skins"
#define LOCK_TIMEOUT pdMS_TO_TICKS(1000)

typedef struct {
    FILE *f;
    eng_storage_medium_t medium;
} handle_t;

static void list_medium(eng_storage_medium_t m, eng_skins_name_cb_t cb, void *ctx)
{
    char path[64];
    if (eng_storage_path(m, DIR_NAME, path, sizeof(path)) != ESP_OK ||
        eng_storage_acquire(m, LOCK_TIMEOUT) != ESP_OK) {
        return;
    }
    DIR *dir = opendir(path);
    if (dir != NULL) {
        struct dirent *entry;
        while ((entry = readdir(dir)) != NULL) {
            char name[ENG_SKINS_NAME_MAX + 1];
            if (strlen(entry->d_name) > ENG_SKINS_NAME_MAX) {
                continue;
            }
            strlcpy(name, entry->d_name, sizeof(name));
            for (char *c = name; *c; ++c) {
                if (*c >= 'A' && *c <= 'Z') {
                    *c = (char)(*c - 'A' + 'a'); /* FAT may report upper case */
                }
            }
            char child[64 + ENG_SKINS_NAME_MAX + 2];
            struct stat st;
            const int n = snprintf(child, sizeof(child), "%s/%.*s", path, ENG_SKINS_NAME_MAX, entry->d_name);
            if (n > 0 && (size_t)n < sizeof(child) && stat(child, &st) == 0 && S_ISDIR(st.st_mode) && eng_skins_name_valid(name)) {
                cb(name, ctx);
            }
        }
        closedir(dir);
    }
    eng_storage_release(m);
}

static void list_skins(eng_skins_name_cb_t cb, void *ctx)
{
    list_medium(ENG_STORAGE_SD, cb, ctx);
    list_medium(ENG_STORAGE_FLASH, cb, ctx);
}

static void *open_file(const char *name, const char *rel, size_t *size)
{
    char sub[16 + ENG_SKINS_NAME_MAX + 140], path[300];
    eng_storage_medium_t m;
    snprintf(sub, sizeof(sub), DIR_NAME "/%s/%s", name, rel);
    if (eng_storage_find(sub, path, sizeof(path), &m) != ESP_OK ||
        eng_storage_acquire(m, LOCK_TIMEOUT) != ESP_OK) {
        return NULL;
    }
    handle_t *h = calloc(1, sizeof(*h));
    struct stat st;
    if (h == NULL || stat(path, &st) != 0 || (h->f = fopen(path, "rb")) == NULL) {
        free(h);
        eng_storage_release(m);
        return NULL;
    }
    h->medium = m;
    *size = (size_t)st.st_size;
    return h; /* the medium stays locked until close_file() */
}

static int read_file(void *handle, char *buf, size_t len)
{
    handle_t *h = handle;
    const size_t n = fread(buf, 1, len, h->f);
    return n == 0 && ferror(h->f) ? -1 : (int)n;
}

static void close_file(void *handle)
{
    handle_t *h = handle;
    fclose(h->f);
    eng_storage_release(h->medium);
    free(h);
}

static const eng_skins_file_source_t source = {
    .list = list_skins,
    .open = open_file,
    .read = read_file,
    .close = close_file,
};

static esp_err_t skins_storage_init(void)
{
    eng_skins_set_file_source(&source);
    return ESP_OK;
}

static const char *const deps[] = {"skins", "storage", NULL};

static eng_module_t skins_storage_module = {
    .name = "skins_storage",
    .title = "Skin files",
    .depends = deps,
    .init = skins_storage_init,
};
ENG_MODULE_REGISTER(skins_storage_module);
