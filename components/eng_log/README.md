<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# eng_log

Debug log in the web interface: **Administration → Debug** shows the
ESP-IDF log live, so a device can be diagnosed over Wi-Fi without USB.
Requires `eng_web`.

- **Off by default.** Switch it on under Settings → Debug log → Enabled; it
  takes effect after a restart. When off, there is no Debug page, the memory
  is released and the log output is untouched.
- The log is captured from before `app_main()`, so the start-up messages are
  there. Bootloader output still needs the USB console.
- The USB console is unchanged; capturing never blocks or delays the
  program: when the page reads the buffer at that moment, the message is
  dropped and counted instead.
- Buffer: `CONFIG_ENG_LOG_LINES` lines (default 300, about 50 KiB; PSRAM when
  available), lines up to 159 characters, color codes removed.
- Page: Pause, Clear, Download (text file), Follow output; errors red,
  warnings yellow.

Log lines can contain network and file names; only logged-in users can read
them.
