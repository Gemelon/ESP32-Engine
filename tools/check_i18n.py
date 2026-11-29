#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0
"""Checks that every user-visible English text has a translation.

Collects texts from the web interface (t('...') calls and data-t elements)
and from C sources (setting labels and help, module and page titles, status
labels and word values, error messages, storage messages), then compares
them with the catalogs.

    python tools/check_i18n.py                      # engine texts vs. German
    python tools/check_i18n.py --project examples/minimal/main \\
        --catalog examples/minimal/main/i18n/demo_de.json

Exit code 1 when texts are missing.
"""

import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ENGINE_CATALOG = ROOT / "components/eng_i18n/i18n/engine_de.json"

# Fixed words the interface shows from engine data.
BUILTIN_WORDS = [
    # module states
    "registered", "unavailable", "failed", "blocked", "disabled", "initialized", "running", "stopped",
    # built-in pages and sections
    "Overview", "Settings", "System", "Administration",
    # texts built at run time from variables
    "Internal storage", "SD card", "Internal memory", "Waiting for the SD card.",
    "SD card error; trying to reconnect.", "Request failed",
    # titles of built-in skins
    "Default", "Dark",
]

STRING = r'"(?:[^"\\]|\\.)*"'


def c_unescape(literal):
    return bytes(literal[1:-1], "utf-8").decode("unicode_escape").encode("latin-1").decode("utf-8")


def js_unescape(literal):
    body = literal[1:-1]
    return re.sub(r"\\(.)", r"\1", body)


def joined(text, start):
    """Joins adjacent C string literals starting at `start`."""
    parts = []
    pos = start
    while True:
        m = re.compile(r"\s*(" + STRING + ")").match(text, pos)
        if not m:
            break
        parts.append(c_unescape(m.group(1)))
        pos = m.end()
    return "".join(parts)


def from_c(path):
    text = path.read_text(encoding="utf-8")
    found = set()
    for m in re.finditer(r"\.(?:label|help|title)\s*=\s*(?=\")", text):
        found.add(joined(text, m.end()))
    for m in re.finditer(r"ENG_SETTING_[A-Z]+\(\s*" + STRING + r"\s*,", text):
        # label and help; each may be split into adjacent literals
        pos = m.end()
        for _ in range(2):
            lit = re.compile(r"\s*(?=\")").match(text, pos)
            if not lit:
                break
            value = joined(text, lit.end())
            found.add(value)
            end = re.compile(r"(?:\s*" + STRING + r")+\s*,").match(text, lit.end())
            if not end:
                break
            pos = end.end()
    for m in re.finditer(r"eng_status_add\(\s*\w+\s*,\s*(" + STRING + r")\s*,\s*(" + STRING + r")(.*?)\);", text, re.S):
        found.add(c_unescape(m.group(1)))
        fmt = c_unescape(m.group(2))
        if "%" not in fmt:
            found.add(fmt)
        # word values chosen with ?: such as  x ? "connected" : "not connected"
        for word in re.findall(r"\?\s*(" + STRING + r")\s*:\s*(" + STRING + ")", m.group(3)):
            found.update(c_unescape(w) for w in word)
    for m in re.finditer(r"add_error\([^;]*?(" + STRING + r")\s*\)\s*;", text, re.S):
        found.add(c_unescape(m.group(1)))
    for m in re.finditer(r"send_error\(\s*\w+\s*,\s*" + STRING + r"\s*,\s*(?=\")", text):
        found.add(joined(text, m.end()))
    for m in re.finditer(r"storage_set_state\([^;]*?(" + STRING + r")\s*\)\s*;", text, re.S):
        found.add(c_unescape(m.group(1)))
    for m in re.finditer(r"snprintf\(\s*message\s*,\s*sizeof\(message\)\s*,\s*(" + STRING + ")", text):
        msg = c_unescape(m.group(1))
        if "%" not in msg:
            found.add(msg)
    for m in re.finditer(r"ENG_TEXT\(\s*(?=\")", text):
        found.add(joined(text, m.end()))
    for m in re.finditer(r"(?:ap_modes|_options)\[\]\s*=\s*\{([^}]*)\}", text):
        found.update(c_unescape(s) for s in re.findall(STRING, m.group(1)))
    return {s for s in found if s.strip()}


def from_js(path):
    text = path.read_text(encoding="utf-8")
    found = set()
    for m in re.finditer(r"\bt\(\s*('(?:[^'\\]|\\.)*'|\"(?:[^\"\\]|\\.)*\")", text):
        found.add(js_unescape(m.group(1)))
    # t(cond ? 'a' : 'b') and similar: literals inside the first argument
    for m in re.finditer(r"\bt\(([^()]*\?[^()]*)\)", text):
        found.update(js_unescape(s) for s in re.findall(r"'(?:[^'\\]|\\.)*'", m.group(1)))
    # question strings assigned before confirm(t(question))
    for m in re.finditer(r"(?:question|message)\s*=\s*[^;]*;", text, re.S):
        found.update(js_unescape(s) for s in re.findall(r"'(?:[^'\\]|\\.)*'", m.group(0)))
    # ['Label', value] pairs passed to facts() (labels start with a capital)
    for m in re.finditer(r"\[\s*'([A-Z][^']*)'\s*,", text):
        found.add(m.group(1))
    # built-in page titles
    for m in re.finditer(r"title:\s*'([^']+)'", text):
        found.add(m.group(1))
    return {s for s in found if s.strip() and not s.startswith("/")}


def from_html(path):
    text = path.read_text(encoding="utf-8")
    found = set()
    for m in re.finditer(r"<(\w+)[^>]*\bdata-t\b[^>]*>([^<]+)</\1>", text):
        found.add(" ".join(m.group(2).split()))
    return found


def collect(dirs):
    texts = {}
    for base in dirs:
        for path in sorted(base.rglob("*")):
            if "build" in path.parts or "managed_components" in path.parts:
                continue
            if path.suffix == ".c":
                items = from_c(path)
            elif path.suffix == ".js":
                items = from_js(path)
            elif path.suffix == ".html":
                items = from_html(path)
            else:
                continue
            try:
                where = path.relative_to(ROOT)
            except ValueError:  # project folder outside the engine (submodule)
                where = path
            for item in items:
                texts.setdefault(item, where)
    return texts


def load(paths):
    merged = {}
    for p in paths:
        merged.update(json.loads(Path(p).read_text(encoding="utf-8")))
    return merged


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--project", action="append", default=[], help="extra source folder")
    parser.add_argument("--catalog", action="append", default=[], help="extra catalog")
    args = parser.parse_args()

    texts = collect([ROOT / "components"] + [Path(p).resolve() for p in args.project])
    for word in BUILTIN_WORDS:
        texts.setdefault(word, Path("tools/check_i18n.py"))
    catalog = load([ENGINE_CATALOG] + args.catalog)

    skip = {"ESP-IDF", "KiB", "B", "sd"}
    missing = sorted(t for t in texts if t not in catalog and t not in skip)
    for text in missing:
        print(f"missing: {text!r}  ({texts[text]})")
    unused = sorted(k for k in catalog if not k.startswith("_") and k not in texts)
    for key in unused:
        print(f"note: unused entry {key!r}")
    print(f"{len(texts)} texts, {len(missing)} missing, {len(unused)} unused")
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main())
