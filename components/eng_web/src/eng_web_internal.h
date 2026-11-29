/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "eng_web.h"

#define ENG_WEB_MODULE "web"
#define ENG_WEB_CSRF_HEADER "X-Requested-With"
#define ENG_WEB_CSRF_VALUE "eng-web"

/* Authentication (eng_web_auth.c) */
esp_err_t eng_web_auth_init(void);
bool eng_web_auth_login_required(void);
bool eng_web_auth_check(httpd_req_t *req);
size_t eng_web_auth_session_count(void);
void eng_web_auth_clear(void);
esp_err_t eng_web_auth_register_routes(void);

/* Built-in API (eng_web_api.c) */
esp_err_t eng_web_api_register_routes(void);

/* Sections and pages (eng_web.c) */
size_t eng_web_section_count(void);
const eng_web_section_t *eng_web_section_at(size_t index);
size_t eng_web_page_count(void);
const eng_web_page_t *eng_web_page_at(size_t index);
