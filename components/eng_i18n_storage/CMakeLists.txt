# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0

# Glue between eng_i18n and eng_storage: language files from SD / internal memory.
idf_component_register(
    SRCS "src/eng_i18n_storage.c"
    PRIV_REQUIRES eng_core eng_i18n eng_storage
    WHOLE_ARCHIVE
)
