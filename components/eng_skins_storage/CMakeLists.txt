# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0

# Glue between eng_skins and eng_storage: skin folders from SD / internal memory.
idf_component_register(
    SRCS "src/eng_skins_storage.c"
    PRIV_REQUIRES eng_core eng_skins eng_storage
    WHOLE_ARCHIVE
)
