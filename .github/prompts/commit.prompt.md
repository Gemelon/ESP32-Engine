---
description: Check, commit and push the current changes of the ESP32 Engine
agent: agent
---

<!-- SPDX-FileCopyrightText: 2026 Thomas Stoll
     SPDX-License-Identifier: Apache-2.0 -->

Commit and push the current changes of this repository. Follow
[AGENTS.md](../../AGENTS.md) and work through these steps in order. Stop and
report when a step fails; never skip one silently.

## 1. Look at the changes

- Run `git status` and `git diff --stat` (including untracked files).
- If there is nothing to commit, say so and stop.
- Make sure the current branch is `main` (or the branch the user named).

## 2. Keep private and generated files out

None of these may be staged or committed, even if `.gitignore` misses them:
`ota_publish.cmake`, `sdkconfig`, `sdkconfig.old`, `build/`,
`managed_components/`, `dependencies.lock`, `*.bin`, `*.elf`, `*.pem`,
`*.key`, `.env*`, `.vscode/`. Also scan the diff for passwords, private keys,
tokens, server user names and host names that do not belong in a public
repository. If you find any, stop and tell me which file and line.

## 3. Run the checks

Run the checks from AGENTS.md that the changes touch:

- C code in `components/` → build and run the host tests in `tests/host`
  (see its README).
- Visible texts, `i18n/` or web files → `python tools/check_i18n.py`.
- Any component, Kconfig, CMake or board file → `idf.py build` in
  `examples/minimal`; it must finish without warnings.
- Documentation only → no build needed.

If a check fails, show the error and stop. Do not flash hardware.

## 4. Update the changelog

Add one line per user-visible change under `## Unreleased` in
`CHANGELOG.md`, in the existing style (`` `component`: what changed ``).
Removed or changed public API needs a migration note. Pure refactoring,
tests or typo fixes need no entry.

## 5. Write the commit

- Split into several commits only if the changes are clearly unrelated;
  otherwise one commit.
- Message in English: first line `<component>: <what>` in imperative mood,
  at most 72 characters (e.g. `eng_web: add start page setting`; use
  `docs:`, `tools:`, `boards:`, `examples:` or `engine:` for other areas).
  After a blank line, a short body that explains why.
- Show me the file list and the message(s) and wait for my OK before
  committing.

## 6. Push

- `git commit`, then `git push`.
- If the push is rejected because the remote is ahead: `git pull --rebase`,
  run the checks of step 3 again if files changed, then push. On a merge
  conflict, stop and show the conflicting files.
- Do not create tags here; releases use `/release`.

Finish with one line: commit hash, message and branch that was pushed.
