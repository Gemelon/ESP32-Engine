/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <string.h>

#include "eng_ota_policy.h"

static int failures;

#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
            ++failures;                                                \
        }                                                              \
    } while (0)

static const char *HASH = "0123456789abcdef0123456789abcdef0123456789ABCDEF0123456789abcdef";
static const char *MANIFEST = "https://updates.example.org/dev/firmware.json";

static bool parse(const char *json, eng_ota_candidate_t *c)
{
    return eng_ota_manifest_parse(json, strlen(json), MANIFEST, false, "eng_minimal", "esp32s3", 0x180000, c);
}

static void manifest_with(char *buf, size_t len, const char *project, const char *target, const char *version,
                          const char *url, const char *size, const char *hash)
{
    snprintf(buf, len,
             "{\"project\":\"%s\",\"target\":\"%s\",\"version\":\"%s\",\"url\":\"%s\",\"size\":%s,"
             "\"sha256\":\"%s\",\"notes\":\"Fixes\",\"extra\":[1,2]}",
             project, target, version, url, size, hash);
}

static void test_versions(void)
{
    uint32_t p[3];
    CHECK(eng_ota_version_parse("1.2.3", p) && p[0] == 1 && p[1] == 2 && p[2] == 3);
    CHECK(eng_ota_version_parse("0.0.0", p));
    CHECK(!eng_ota_version_parse("1.2", p));
    CHECK(!eng_ota_version_parse("01.2.3", p));
    CHECK(!eng_ota_version_parse("1.2.3-rc1", p));
    CHECK(!eng_ota_version_parse("v1.2.3", p));
    CHECK(!eng_ota_version_parse("1.2.99999999999", p));
    CHECK(eng_ota_version_parse_running("v1.2.3-4-gabcdef-dirty", p) && p[2] == 3);
    CHECK(eng_ota_version_parse_running("1.2.3+build", p));
    CHECK(!eng_ota_version_parse_running("1.2.3x", p));

    CHECK(eng_ota_version_newer("0.2.0", "0.1.9"));
    CHECK(eng_ota_version_newer("0.1.10", "0.1.9"));
    CHECK(eng_ota_version_newer("1.0.0", "v0.9.0-3-gabc"));
    CHECK(!eng_ota_version_newer("0.1.0", "0.1.0"));
    CHECK(!eng_ota_version_newer("0.1.0", "0.2.0"));
    CHECK(!eng_ota_version_newer("0.1.0", "0.1.0-dirty"));
    CHECK(eng_ota_version_newer("0.1.0", "abc1234"));   /* unknown running version */
    CHECK(!eng_ota_version_newer("bad", "0.1.0"));
}

static void test_urls(void)
{
    CHECK(eng_ota_url_valid("https://updates.example.org/firmware.json", false));
    CHECK(eng_ota_url_valid("https://192.168.0.5:8443/dev/firmware.json", false));
    CHECK(!eng_ota_url_valid("http://192.168.0.5/firmware.json", false));
    CHECK(eng_ota_url_valid("http://192.168.0.5/firmware.json", true));
    CHECK(!eng_ota_url_valid("ftp://x.org/firmware.json", true));
    CHECK(!eng_ota_url_valid("https://user:pw@x.org/firmware.json", false));
    CHECK(!eng_ota_url_valid("https://x.org", false));
    CHECK(!eng_ota_url_valid("https:///firmware.json", false));
    CHECK(!eng_ota_url_valid("https://x.org/a b.json", false));
    CHECK(!eng_ota_url_valid("https://x.org/a/../b.json", false));
    CHECK(!eng_ota_url_valid("https://x.org/a#x", false));

    char out[ENG_OTA_URL_MAX];
    CHECK(eng_ota_image_url(MANIFEST, "eng_minimal-0.2.0.bin", false, out, sizeof(out)) &&
          strcmp(out, "https://updates.example.org/dev/eng_minimal-0.2.0.bin") == 0);
    CHECK(eng_ota_image_url(MANIFEST, "https://updates.example.org/other/fw.bin", false, out, sizeof(out)));
    CHECK(!eng_ota_image_url(MANIFEST, "https://evil.example.org/fw.bin", false, out, sizeof(out)));
    CHECK(!eng_ota_image_url(MANIFEST, "https://updates.example.org.evil.com/fw.bin", false, out, sizeof(out)));
    CHECK(!eng_ota_image_url(MANIFEST, "http://updates.example.org/fw.bin", true, out, sizeof(out)));
    CHECK(!eng_ota_image_url(MANIFEST, "../fw.bin", false, out, sizeof(out)));
    CHECK(!eng_ota_image_url(MANIFEST, ".hidden", false, out, sizeof(out)));
}

static void test_manifest(void)
{
    char json[1024];
    eng_ota_candidate_t c;
    manifest_with(json, sizeof(json), "eng_minimal", "esp32s3", "0.2.0", "eng_minimal-0.2.0.bin", "1048576", HASH);
    CHECK(parse(json, &c));
    CHECK(strcmp(c.version, "0.2.0") == 0 && c.size == 1048576 && c.sha256[0] == 0x01 && c.sha256[31] == 0xef);
    CHECK(strcmp(c.notes, "Fixes") == 0);
    CHECK(strcmp(c.url, "https://updates.example.org/dev/eng_minimal-0.2.0.bin") == 0);

    manifest_with(json, sizeof(json), "other", "esp32s3", "0.2.0", "a.bin", "100", HASH);
    CHECK(!parse(json, &c));
    manifest_with(json, sizeof(json), "eng_minimal", "esp32", "0.2.0", "a.bin", "100", HASH);
    CHECK(!parse(json, &c));
    manifest_with(json, sizeof(json), "eng_minimal", "esp32s3", "0.2", "a.bin", "100", HASH);
    CHECK(!parse(json, &c));
    manifest_with(json, sizeof(json), "eng_minimal", "esp32s3", "0.2.0", "a.bin", "0", HASH);
    CHECK(!parse(json, &c));
    manifest_with(json, sizeof(json), "eng_minimal", "esp32s3", "0.2.0", "a.bin", "1.5", HASH);
    CHECK(!parse(json, &c));
    manifest_with(json, sizeof(json), "eng_minimal", "esp32s3", "0.2.0", "a.bin", "99999999", HASH);
    CHECK(!parse(json, &c));
    manifest_with(json, sizeof(json), "eng_minimal", "esp32s3", "0.2.0", "a.bin", "100", "abc");
    CHECK(!parse(json, &c));
    manifest_with(json, sizeof(json), "eng_minimal", "esp32s3", "0.2.0", "a.bin", "100",
                  "zz23456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    CHECK(!parse(json, &c));
    manifest_with(json, sizeof(json), "eng_minimal", "esp32s3", "0.2.0", "https://evil.org/a.bin", "100", HASH);
    CHECK(!parse(json, &c));
    CHECK(!parse("[1,2,3]", &c));
    CHECK(!parse("{\"project\":", &c));
    CHECK(!eng_ota_manifest_parse("", 0, MANIFEST, false, "p", "t", 1, &c));
}

/* A valid manifest with `extra` appended inside the object. */
static bool parse_extra(const char *extra, eng_ota_candidate_t *c)
{
    char json[1024];
    snprintf(json, sizeof(json),
             "{\"project\":\"eng_minimal\",\"target\":\"esp32s3\",\"version\":\"2.0.0\","
             "\"url\":\"eng_minimal-2.0.0.bin\",\"size\":100,\"sha256\":\"%s\"%s}",
             HASH, extra);
    return parse(json, c);
}

static void test_generation(void)
{
    eng_ota_candidate_t c;
    CHECK(parse_extra("", &c) && c.generation == 1 && c.install_url[0] == '\0');
    CHECK(parse_extra(",\"generation\":2,\"install_url\":\"https://example.github.io/installer/\"", &c));
    CHECK(c.generation == 2 && strcmp(c.install_url, "https://example.github.io/installer/") == 0);
    CHECK(parse_extra(",\"generation\":65535", &c) && c.generation == 65535);
    CHECK(!parse_extra(",\"generation\":0", &c));
    CHECK(!parse_extra(",\"generation\":65536", &c));
    CHECK(!parse_extra(",\"generation\":1.5", &c));
    CHECK(!parse_extra(",\"generation\":\"2\"", &c));
    CHECK(!parse_extra(",\"install_url\":\"http://example.org/\"", &c));
    CHECK(!parse_extra(",\"install_url\":\"javascript:alert(1)\"", &c));
    CHECK(!parse_extra(",\"install_url\":5", &c));
    CHECK(parse_extra(",\"install_url\":\"\",\"layout\":\"0123456789abcdef\"", &c) && c.install_url[0] == '\0');

    eng_ota_image_info_t info = {.magic = ENG_OTA_IMAGE_INFO_MAGIC, .generation = 3, .info_version = 1};
    CHECK(eng_ota_image_generation(&info) == 3);
    info.generation = 0;
    CHECK(eng_ota_image_generation(&info) == 1);
    info.magic = 0x12345678;
    info.generation = 3;
    CHECK(eng_ota_image_generation(&info) == 1); /* no info block: generation 1 */
    CHECK(eng_ota_image_generation(NULL) == 1);

    char out[ENG_OTA_URL_MAX];
    CHECK(eng_ota_generation_url("https://x.org/a/EBCTester.json", 1, out, sizeof(out)) &&
          strcmp(out, "https://x.org/a/EBCTester-g1.json") == 0);
    CHECK(eng_ota_generation_url("https://x.org/p.json?k=1", 12, out, sizeof(out)) &&
          strcmp(out, "https://x.org/p-g12.json?k=1") == 0);
    CHECK(!eng_ota_generation_url("https://x.org/p.txt", 1, out, sizeof(out)));
    CHECK(!eng_ota_generation_url("https://x.org/.json", 1, out, sizeof(out)));
    CHECK(!eng_ota_generation_url("https://x.org/p.json", 0, out, sizeof(out)));
    CHECK(!eng_ota_generation_url("https://x.org/p.json", 1, out, 10));
}

int main(void)
{
    test_versions();
    test_urls();
    test_manifest();
    test_generation();
    if (failures == 0) {
        printf("ota_policy: all tests passed\n");
    }
    return failures == 0 ? 0 : 1;
}
