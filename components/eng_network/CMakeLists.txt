# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0

idf_component_register(
    SRCS "src/eng_network.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_event
    PRIV_REQUIRES eng_core esp_wifi esp_netif esp_timer
    WHOLE_ARCHIVE
)
