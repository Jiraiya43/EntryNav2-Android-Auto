# Copyright (c) 2026 Jiraiya43
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The roundabout exit the service writes on the cluster follows iDrive's language in every language of the app.

platform/idrive_language.hpp gives iDrive's number to each language hmiapp/make_db.py writes a text file for (LANGS),
and platform/kombi_display.cpp (exitWord) gives each of them its word, but for the ones left in English on purpose.
A language added to the app must get its number there and its word decided; tests/test_kombi_display.cpp checks the
words themselves.
"""

import ast
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
# English by choice: the English ones, and Russian, whose texts in the app are English (no Cyrillic in them).
ENGLISH = {"kLanguageEnglishUk", "kLanguageEnglishUs", "kLanguageRussian"}


def app_languages():
    source = (ROOT / "hmiapp/make_db.py").read_text(encoding="utf-8")
    for node in ast.walk(ast.parse(source)):
        if isinstance(node, ast.Assign) and any(getattr(t, "id", "") == "LANGS" for t in node.targets):
            return set(ast.literal_eval(node.value))
    raise SystemExit("FAIL languages: LANGS not found in hmiapp/make_db.py")


def function_body(path, signature):
    text = (ROOT / path).read_text(encoding="utf-8")
    start = text.find(signature)
    if start < 0:
        raise SystemExit(f"FAIL languages: {signature} not found in {path}")
    return text[start : text.index("\n}\n", start)]


def main():
    failures = []
    app = app_languages()
    names = dict(
        re.findall(r'case (k\w+):\s*return "([^"]+)";', function_body("platform/idrive_language.hpp", "languageName("))
    )
    for lang in sorted(app - set(names.values())):
        failures.append(f"{lang}: the app has texts in it, platform/idrive_language.hpp no number for it")
    for lang in sorted(set(names.values()) - app):
        failures.append(f"{lang}: named in platform/idrive_language.hpp, but the app has no texts in it")
    words = function_body("platform/kombi_display.cpp", "const char* exitWord(")
    for constant in sorted(names):
        if constant not in ENGLISH and f"case aa::{constant}:" not in words:
            failures.append(f"{names[constant]}: no roundabout exit word in platform/kombi_display.cpp (exitWord)")
    for constant in sorted(ENGLISH):
        if f"case aa::{constant}:" in words:
            failures.append(f"{names.get(constant, constant)}: listed here as English, given a word in exitWord")
    if failures:
        for failure in failures:
            print(f"FAIL languages: {failure}")
        return 1
    print(f"PASS languages: the cluster's roundabout exit has a word for each of the app's {len(app)} languages")
    return 0


if __name__ == "__main__":
    sys.exit(main())
