# Copyright (c) 2026 Jiraiya43
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The installation guide names the menu entries as iDrive shows them in English.

The entries docs/INSTALLATION.md names in italics must be iDrive's English texts (hmiapp/make_db.py), or the menu's
English rows.
"""

import ast
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ENGLISH = ROOT / "docs/INSTALLATION.md"
CODE = re.compile(r"^```.*?^```|`[^`\n]*`", re.M | re.S)  # code blocks and spans: their * are not italics
ITALIC = re.compile(r"(?<![*\w])\*([^*\n]+)\*(?![*\w])")
# Names in italics that are not menu rows: iDrive's own menus, buttons and Bluetooth settings.
IDRIVE_NAMES = {"Media", "Android Auto", "Apps"}


def english_texts():
    source = (ROOT / "hmiapp/make_db.py").read_text(encoding="utf-8")
    for node in ast.walk(ast.parse(source)):
        if isinstance(node, ast.Assign) and any(getattr(t, "id", "") == "TEXTS" for t in node.targets):
            return set(ast.literal_eval(node.value).values())
    raise SystemExit("FAIL docs: TEXTS not found in hmiapp/make_db.py")


def main():
    failures = []
    texts = english_texts()
    text = CODE.sub("", ENGLISH.read_text(encoding="utf-8"))
    for name in sorted(set(ITALIC.findall(text))):
        if name not in texts and name not in IDRIVE_NAMES:
            failures.append(f"menu entry *{name}* is not one of iDrive's English texts (hmiapp/make_db.py)")
    if failures:
        for failure in failures:
            print(f"FAIL docs: {failure}")
        return 1
    print("PASS docs: the installation guide's menu entries are iDrive's English texts")
    return 0


if __name__ == "__main__":
    sys.exit(main())
