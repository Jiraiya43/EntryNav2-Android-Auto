# Copyright (c) 2026 Jiraiya43
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The menu's description (hmiapp/EntryAad.xml) gives every action, model, event and component its own id.

iDrive keeps one object per id: an action that shares its id with a model is lost. The *Android Auto sound* box had
action 31, the id of the start row's text model, and a press on it never reached the app (0.13.0-rc.20 and rc.21).
The descriptions in the car (BMW's own and the other apps' ones) never share an id between any two of them.

The two states that share their ids with models (12, help; 13, the blank state held under Android Auto) have done so
since the first version and both work in cars: they are the only exception, and no other one may be added.
The plugin's constants (hmiapp/rhmi_ids.hpp) must name the description's ids.
"""

import re
import runpy
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
XML = ROOT / "hmiapp/EntryAad.xml"
IDS = ROOT / "hmiapp/rhmi_ids.hpp"
STATES_SHARED_WITH_MODELS = {12, 13}


def ids_by_kind(root):
    kinds = {"action": [], "model": [], "event": [], "state": [], "component": []}
    for parent_tag, kind in (("actions", "action"), ("models", "model"), ("events", "event"), ("hmiStates", "state")):
        for parent in root.iter(parent_tag):
            kinds[kind] += [int(child.get("id")) for child in parent]
    for button in root.iter("entryButton"):
        kinds["component"].append(int(button.get("id")))
    for parent in root.iter("components"):
        kinds["component"] += [int(child.get("id")) for child in parent]
    return kinds


def main():
    root = ET.parse(XML).getroot()
    kinds = ids_by_kind(root)
    errors = []
    db = runpy.run_path(str(ROOT / "hmiapp/make_db.py"))
    texts = db["TEXTS"]
    for lang, labels in (("en", texts), ("tr", db["LANG_TEXTS"]["tr"])):
        label = labels.get(32)
        if not label or len(label) > 36:
            errors.append(f"{lang}: missing or long telematics GPS label (text 32)")
    for action, model, label in (
        (104, 105, "Car GPS via telematics (exp.)"),
        (19, 49, "Larger text and icons"),
    ):
        boxes = [b for b in root.iter("checkbox") if b.get("action") == str(action)]
        if len(boxes) != 1 or boxes[0].get("model") != str(model):
            errors.append(f"checkbox action {action}: missing or wrong model")
            continue
        text_model = boxes[0].get("textModel")
        labels = [m for m in root.iter("textIdModel") if m.get("id") == text_model]
        if len(labels) != 1 or texts.get(int(labels[0].get("textId"))) != label:
            errors.append(f"checkbox action {action}: wrong English label")
    for kind, ids in kinds.items():
        twice = sorted({i for i in ids if ids.count(i) > 1})
        if twice:
            errors.append(f"{kind} ids given twice: {twice}")
    names = list(kinds)
    for n, a in enumerate(names):
        for b in names[n + 1 :]:
            shared = set(kinds[a]) & set(kinds[b])
            if {a, b} == {"model", "state"}:
                shared -= STATES_SHARED_WITH_MODELS
            if shared:
                errors.append(f"{a} and {b} share ids {sorted(shared)}: iDrive keeps only one object per id")

    constants = dict(re.findall(r"^const unsigned (k\w+) = (\d+);", IDS.read_text(encoding="utf-8"), re.M))
    wanted = {
        "action": {k for k in constants if k.startswith("kAct")},
        "model": {k for k in constants if k.endswith("Model")},
        "event": {k for k in constants if k.startswith("kEv")},
        "state": {k for k in constants if k.endswith("State")},
    }
    for kind, names_of_kind in wanted.items():
        for name in sorted(names_of_kind):
            if int(constants[name]) not in kinds[kind]:
                errors.append(f"rhmi_ids.hpp {name} = {constants[name]}: no such {kind} in EntryAad.xml")
    actions = {int(constants[k]) for k in wanted["action"]}
    raw = {int(a.get("id")) for a in ET.parse(XML).getroot().iter("raAction")}
    if raw != actions:
        errors.append(f"raActions {sorted(raw)} but rhmi_ids.hpp handles {sorted(actions)}")

    if errors:
        for e in errors:
            print("FAIL rhmi ids:", e)
        return 1
    total = sum(len(v) for v in kinds.values())
    print(f"PASS rhmi ids: {total} ids in EntryAad.xml, none shared but states 12 and 13, constants match")
    return 0


if __name__ == "__main__":
    sys.exit(main())
