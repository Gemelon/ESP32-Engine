/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Glue component: language files "languages/<code>.json" from eng_storage,
 * SD card first, then internal memory.
 */

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "eng_core.h"
#include "eng_i18n.h"
#include "eng_storage.h"

#define DIR_NAME "languages"
#define LOCK_TIMEOUT pdMS_TO_TICKS(1000)

static void list_medium(eng_storage_medium_t m, eng_i18n_lang_cb_t cb, void *ctx)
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
            const size_t len = strlen(entry->d_name);
            if (len <= 5 || len - 5 > ENG_I18N_CODE_MAX || strcmp(entry->d_name + len - 5, ".json") != 0) {
                continue;
            }
            char code[ENG_I18N_CODE_MAX + 1];
            memcpy(code, entry->d_name, len - 5);
            code[len - 5] = '\0';
            for (char *c = code; *c; ++c) {
                if (*c >= 'A' && *c <= 'Z') {
                    *c = (char)(*c - 'A' + 'a'); /* FAT may report upper case */
                }
            }
            cb(code, ctx);
        }
        closedir(dir);
    }
    eng_storage_release(m);
}

static void list_files(eng_i18n_lang_cb_t cb, void *ctx)
{
    list_medium(ENG_STORAGE_SD, cb, ctx);
    list_medium(ENG_STORAGE_FLASH, cb, ctx);
}

static esp_err_t read_file(const char *code, size_t max_len, char **out, size_t *out_len)
{
    char rel[ENG_I18N_CODE_MAX + 16], path[96];
    eng_storage_medium_t m;
    snprintf(rel, sizeof(rel), DIR_NAME "/%s.json", code);
    esp_err_t err = eng_storage_find(rel, path, sizeof(path), &m);
    if (err != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }
    if ((err = eng_storage_acquire(m, LOCK_TIMEOUT)) != ESP_OK) {
        return err;
    }
    struct stat st;
    FILE *f = NULL;
    char *buf = NULL;
    if (stat(path, &st) != 0 || (f = fopen(path, "rb")) == NULL) {
        err = ESP_ERR_NOT_FOUND;
    } else if ((size_t)st.st_size > max_len) {
        err = ESP_ERR_INVALID_SIZE;
    } else if ((buf = malloc((size_t)st.st_size + 1)) == NULL) {
        err = ESP_ERR_NO_MEM;
    } else if (fread(buf, 1, (size_t)st.st_size, f) != (size_t)st.st_size) {
        err = ESP_FAIL;
    } else {
        buf[st.st_size] = '\0';
        *out = buf;
        *out_len = (size_t)st.st_size;
        buf = NULL;
        err = ESP_OK;
    }
    if (f) {
        fclose(f);
    }
    free(buf);
    eng_storage_release(m);
    return err;
}

static const eng_i18n_file_source_t source = {
    .list = list_files,
    .read = read_file,
};

static esp_err_t i18n_storage_init(void)
{
    eng_i18n_set_file_source(&source);
    return ESP_OK;
}

static const char *const deps[] = {"i18n", "storage", NULL};

static eng_module_t i18n_storage_module = {
    .name = "i18n_storage",
    .title = "Language files",
    .depends = deps,
    .init = i18n_storage_init,
};
ENG_MODULE_REGISTER(i18n_storage_module);
