<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

# Programming manual

Source of `docs/ESP32-Engine_Programming_Manual_EN.pdf`.

| File | Content |
| --- | --- |
| `manual.src.html` | Cover, contents, list of included chapters |
| `src/10-concepts.html` | Part I – Concepts |
| `src/20-modules.html` | Part II – Writing modules |
| `src/30-reference.html` | Part III – Module reference |
| `src/40-release.html` | Part IV – Building and releasing |
| `src/90-appendix.html` | Appendix A–D |
| `manual.css` | Page layout and styles |
| `build.py` | Numbers headings, builds the contents, resolves cross references, writes the PDF |

## Build

```sh
pip install weasyprint
python docs/manual/build.py docs
```

Cross references are written `<a href="#ref:Chapter or section title">`;
the build stops on an unknown title. Other projects (for example the
EBCTester manuals) refer to chapters by title, so keep these titles stable:
Creating a project, Architecture, Settings service, Web interface
extensions, Maker mode, Web, Skins, Firmware updates, Update generations,
Boards, Releasing firmware.

Update the manual together with the module README files when an API,
setting or menuconfig option changes.
