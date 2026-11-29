# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0

# Glue between eng_storage and eng_web: file manager page and API.
idf_component_register(
    SRCS "src/eng_storage_web.c"
    PRIV_REQUIRES eng_core eng_storage eng_web esp_http_server espressif__cjson
    EMBED_FILES "web/files.html" "web/files.js" "web/storage_settings.html" "web/storage_settings.js"
    WHOLE_ARCHIVE
)
