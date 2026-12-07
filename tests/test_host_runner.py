# Copyright (c) 2026 Jiraiya43
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""CI regression for host execution inventory, incremental builds and the ARM test graph."""

import json
import re
import subprocess
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
REPORTS = ROOT / "artifacts/validation-host"
BUILD = ROOT / "tests/build-host/normal"

# Freeze the upstream 1938944 inventory, not the lists that generate the candidate's Make rules.
HOST_CHECKS = """
aa-frame played-acks session-phone parsers alps-spp media-recall
kombi-phone kombi-display kombi-graph kombi-guide kombi-client kombi-nav kombi-golden kombi-most kombi-offer
bmw-guidance usb-accessory usb-bridge usb-loop evo-gps gps-wire-oracle evo-capture
evo-elf spp-snapshot supervisor evo-ilm video-presentation evo-input car-vehicle evo-control peek-timing volume-state
sdr-g20 evo-sdr evo-wlan evo-reboot evo-mic car-mic audio-routes car-audio spawn-attr popup-peek hold-machine
child-reaper idrive-touch vtable-check posted-task idrive-lookups pending-restart guard-file phone-audio-recall
log-profile kept-log log-copy update-package update-release docs rhmi-ids update-install update-flow pb volume-pill
aa-messages tcp-server no-inherit wifi-link wireless-phone wireless-listen crash-handler fd-hygiene security-fs
""".split()
ARM_CHECKS = """
media-recall update-package update-install update-flow evo-reboot audio-routes played-acks car-audio car-mic pb
spawn-attr hmiapp-load hold-machine evo-gps car-vehicle spp-snapshot evo-elf supervisor usb-accessory usb-bridge
usb-loop wifi-link kombi-phone kombi-display kombi-graph kombi-guide kombi-client kombi-nav kombi-golden kombi-most
kombi-offer no-inherit sdr-g20 session-phone wireless-phone session-silence video-presentation evo-input wireless-lifecycle
""".split()


def require(condition, message):
    if not condition:
        raise SystemExit("FAIL host runner: " + message)


def make(label, *args):
    result = subprocess.run(
        ["make", "--no-print-directory", "--output-sync=target", *args],
        cwd=ROOT,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        check=False,
    )
    (REPORTS / (label + ".log")).write_text(result.stdout)
    if result.returncode:
        print(result.stdout)
        raise SystemExit(result.returncode)
    return result.stdout


def inventory(output):
    checks = Counter(re.findall(r"^HOST-CHECK (.+)$", output, re.M))
    require(checks == Counter(HOST_CHECKS), f"completed inventory differs: {dict(checks)}")
    skips = Counter(
        line.strip() for line in output.splitlines() if line.startswith("SKIP") or "live part skipped" in line
    )
    return {"checks": dict(sorted(checks.items())), "skips": dict(sorted(skips.items()))}


def arm_graph():
    output = make("arm-dry-run", "-Bn", "test-arm-all")
    outputs = Counter(re.findall(r"-o (tests/\S+)", output))
    expected = Counter("tests/test-" + name + "-arm" for name in ARM_CHECKS)
    expected.update(["tests/fake-vmostclient-arm.so", "tests/fake-libasound-arm.so", "tests/lm-cli-stub.so"])
    require(outputs == expected, f"ARM test output inventory differs: {dict(outputs)}")
    require(outputs["tests/test-media-recall-arm"] == 1, "ARM media recipe is missing or not reachable")
    print(f"PASS ARM dry-run: {len(outputs)} test/fixture outputs, including media; nothing compiled")


def incremental_builds():
    obj = BUILD / "obj/base/tests/test_aa_frame.o"
    original = obj.stat().st_mtime_ns
    flags = (BUILD / "config").read_text().splitlines()[2]
    changed_flags = "HOST_FLAGS=" + flags + " -DENTRY_AAD_HOST_CONFIG_REGRESSION=1"
    make("changed-flags", "-j4", "test-frame-host", changed_flags)
    changed = obj.stat().st_mtime_ns
    require(changed != original, "changing flags did not rebuild the frame object")
    make("changed-compiler", "-j4", "test-frame-host", changed_flags, "HOST_CXX=c++")
    require(obj.stat().st_mtime_ns != changed, "changing the compiler did not rebuild the frame object")
    print("PASS host config: flag and compiler changes rebuild objects")


def main():
    REPORTS.mkdir(parents=True, exist_ok=True)
    arm_graph()
    serial = inventory(make("serial", "-j1", "test-host", "HOST_CACHE=ccache"))
    objects = {path: path.stat().st_mtime_ns for path in BUILD.rglob("*.o")}
    require(bool(objects), "serial suite produced no reusable objects")
    parallel = inventory(make("parallel", "-j4", "test-host", "HOST_CACHE=ccache"))
    require(serial == parallel, "serial and parallel executed checks or skips differ")
    require(
        all(path.stat().st_mtime_ns == stamp for path, stamp in objects.items()),
        "identical compiler/flags rebuilt objects",
    )
    fixture = Path.home() / "entrynav2/rootfs/opt/app/usr/BTMedia/evolution/stack/lib/libevo_btappl.so"
    if not fixture.is_file():
        require(
            serial["skips"].get("SKIP test-spp-snapshot: no copy of the car system") == 1,
            "missing firmware fixture did not produce the expected skip",
        )
    report = {"serial": serial, "parallel": parallel, "reused_objects": len(objects)}
    (REPORTS / "inventory.json").write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(report, indent=2))
    print(f"PASS host runner: {len(serial['checks'])} identical checks and skips; {len(objects)} objects reused")
    incremental_builds()


if __name__ == "__main__":
    main()
