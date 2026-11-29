---
description: Release a new version of the ESP32 Engine (changelog, tag, push)
agent: agent
---

<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

Create a new release of this repository. Follow [AGENTS.md](../../AGENTS.md)
and the versioning rules in [docs/ARCHITECTURE.md](../../docs/ARCHITECTURE.md).
Stop and report when a step fails.

1. The working tree must be clean and `main` up to date with `origin`
   (`git status`, `git fetch`, `git status -sb`). If there are open changes,
   run `/commit` first.
2. Find the last tag (`git describe --tags --abbrev=0`; none means this is
   `v0.1.0`) and read `## Unreleased` in `CHANGELOG.md`.
3. Propose the next version with semantic versioning:
   - MAJOR: removed or changed public API or behavior (needs migration notes),
   - MINOR: new modules, functions, settings or options,
   - PATCH: fixes only.
   While the version is `0.x`, breaking changes raise MINOR instead.
   Show the proposed version and the changelog entries and wait for my OK.
4. Run all checks from AGENTS.md (host tests, `tools/check_i18n.py`,
   `idf.py build` in `examples/minimal` without warnings).
5. In `CHANGELOG.md`, rename `## Unreleased` to `## vX.Y.Z - YYYY-MM-DD`
   and add a new empty `## Unreleased` above it.
6. Commit `Release vX.Y.Z`, create an annotated tag
   `git tag -a vX.Y.Z -m "ESP32 Engine vX.Y.Z"`, then
   `git push` and `git push origin vX.Y.Z`.

Finish with the new version and a hint for projects:
`cd external/esp32-engine && git fetch --tags && git checkout vX.Y.Z`, then
commit the submodule change in the project.
