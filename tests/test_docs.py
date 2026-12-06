# Copyright (c) 2026 Jiraiya43
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The French installation guide follows the English one: the same commands, in the same order, the version included.

docs/INSTALLATION.md is the reference; docs/INSTALLATION.fr.md translates its text. Only the explanations differ, so
a command changed on one side and forgotten on the other (a version number, a path) fails here. The menu entries the
English guide names in italics must be iDrive's English texts (hmiapp/make_db.py), or the menu's English rows.
"""

import ast
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ENGLISH = ROOT / "docs/INSTALLATION.md"
FRENCH = ROOT / "docs/INSTALLATION.fr.md"
BLOCK = re.compile(r"^```sh\n(.*?)^```", re.M | re.S)
CODE = re.compile(r"^```.*?^```|`[^`\n]*`", re.M | re.S)  # code blocks and spans: their * are not italics
ITALIC = re.compile(r"(?<![*\w])\*([^*\n]+)\*(?![*\w])")
# Names in italics that are not menu rows: iDrive's own menus and buttons.
IDRIVE_NAMES = {"Media", "Android Auto"}


def blocks(path):
    return BLOCK.findall(path.read_text(encoding="utf-8"))


def english_texts():
    source = (ROOT / "hmiapp/make_db.py").read_text(encoding="utf-8")
    for node in ast.walk(ast.parse(source)):
        if isinstance(node, ast.Assign) and any(getattr(t, "id", "") == "TEXTS" for t in node.targets):
            return set(ast.literal_eval(node.value).values())
    raise SystemExit("FAIL docs: TEXTS not found in hmiapp/make_db.py")


def main():
    failures = []
    english, french = blocks(ENGLISH), blocks(FRENCH)
    if not english:
        failures.append("no sh block in docs/INSTALLATION.md")
    if len(english) != len(french):
        failures.append(f"{len(english)} sh blocks in English, {len(french)} in French")
    for number, (en, fr) in enumerate(zip(english, french), 1):
        if en != fr:
            failures.append(f"sh block {number} differs:\n--- English\n{en}--- French\n{fr}")
    texts = english_texts()
    text = CODE.sub("", ENGLISH.read_text(encoding="utf-8"))
    for name in sorted(set(ITALIC.findall(text))):
        if name not in texts and name not in IDRIVE_NAMES:
            failures.append(f"menu entry *{name}* is not one of iDrive's English texts (hmiapp/make_db.py)")
    if failures:
        for failure in failures:
            print(f"FAIL docs: {failure}")
        return 1
    print(f"PASS docs: the French installation guide has the English one's {len(english)} command blocks, menu entries")
    return 0


if __name__ == "__main__":
    sys.exit(main())
