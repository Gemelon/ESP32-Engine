<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# GitHub Actions template

`firmware.yml` builds a project on every push and pull request. When `main`
has a `PROJECT_VER` without a GitHub release, it

1. creates release `v<version>` with `<project>-<version>.bin` (update),
   `<project>-<version>-full-install.bin` (complete installation at 0x0) and
   `<project>.json`,
2. publishes the same files to the update server (release channel) with
   `tools/publish_firmware.cmake`.

So every release matches exactly one update. Pushes without a new version
only build.

Before publishing, the build fetches `<project>.json` of the latest release
and checks the update generation (see
[`eng_ota`](../../components/eng_ota/README.md#update-generations)): a changed
partition table or bootloader setting without a new `ENG_OTA_GENERATION`
fails the build, also in pull requests.

## Setup in a project

1. The engine is a submodule in `external/esp32-engine`.
2. Copy `firmware.yml` to `.github/workflows/firmware.yml`.
3. Repository → Settings → Secrets and variables → Actions:

| Name | Kind | Value |
| --- | --- | --- |
| `OTA_SFTP_PRIVATE_KEY` | secret | private SSH key (the whole file) |
| `OTA_SFTP_KNOWN_HOSTS` | secret | line(s) from `ssh-keyscan <host>` |
| `OTA_SFTP_HOST` | secret | SFTP server |
| `OTA_SFTP_USER` | secret | user name |
| `OTA_SFTP_REMOTE_DIR` | secret | folder of the web site on the server |
| `OTA_SFTP_PORT` | secret, optional | default 22 |
| `OTA_PUBLIC_URL` | variable, optional | web address of that folder, for the final check |

The names are the same as in EBCTester, so existing secrets can be copied.
