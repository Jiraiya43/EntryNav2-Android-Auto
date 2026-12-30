# Copyright (c) 2026 Jiraiya43
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Run the ARM regression checks under QEMU, with the libraries of the copy of the car's system. Nothing else.

Build them first: bash toolchain/tc.sh make all test-arm-all. Logs and a summary go to artifacts/validation-pc.
"""

import json
import os
import subprocess
import sys
from hashlib import sha256
from pathlib import Path
from time import monotonic

ROOT = Path(__file__).resolve().parents[1]
SYSROOT = Path(os.environ.get("HU_ROOTFS") or Path.home() / "entrynav2/rootfs").resolve()
QEMU = [
    "qemu-arm",
    "-L",
    str(SYSROOT),
    "-E",
    "LD_LIBRARY_PATH=/opt/hmi/lib:/usr/local/lib:/usr/lib:/lib",
    "-E",
    "LD_BIND_NOW=1",
]
# Name, program (from the repository root), arguments, and what its output must hold (None: a PASS line or " OK").
CASES = [
    ("pb", "tests/test-pb-arm", [], None),
    ("sdr-g20", "tests/test-sdr-g20-arm", [], None),
    ("elf", "tests/test-evo-elf-arm", [], None),
    ("spp-snapshot", "tests/test-spp-snapshot-arm", [], None),
    ("kombi-phone", "tests/test-kombi-phone-arm", [], None),
    ("kombi-display", "tests/test-kombi-display-arm", [], None),
    ("kombi-graph", "tests/test-kombi-graph-arm", [], None),
    ("kombi-guide", "tests/test-kombi-guide-arm", [], None),
    ("kombi-client", "tests/test-kombi-client-arm", [], None),
    ("kombi-nav", "tests/test-kombi-nav-arm", [], None),
    ("kombi-golden", "tests/test-kombi-golden-arm", [], None),
    ("kombi-most", "tests/test-kombi-most-arm", [], None),
    ("kombi-offer", "tests/test-kombi-offer-arm", [], None),
    ("no-inherit", "tests/test-no-inherit-arm", [], None),
    ("usb-accessory", "tests/test-usb-accessory-arm", [], None),
    ("usb-bridge", "tests/test-usb-bridge-arm", [], None),
    ("usb-loop", "tests/test-usb-loop-arm", [], None),
    ("wifi-link", "tests/test-wifi-link-arm", [], None),
    ("session-silence", "tests/test-session-silence-arm", [], None),
    ("gps-native", "tests/test-evo-gps-arm", [], None),
    ("gps-someip", "tests/test-someip-gps-arm", [], None),
    ("gps-socket", "tests/test-someip-socket-arm", [], None),
    ("car-vehicle", "tests/test-car-vehicle-arm", [], None),
    ("car-sensors", "tests/test-car-sensors-arm", [], None),
    ("vehicle-id", "tests/test-vehicle-id-arm", [], None),
    ("video-presentation", "tests/test-video-presentation-arm", [], None),
    ("input", "tests/test-evo-input-arm", [str(ROOT / "tests/fake-vmostclient-arm.so")], None),
    ("audio-routes", "tests/test-audio-routes-arm", [], None),
    ("music-resume", "tests/test-music-resume-arm", [], None),
    ("mute-pause", "tests/test-mute-pause-arm", [], None),
    ("played-acks", "tests/test-played-acks-arm", [], None),
    ("rate-converter", "tests/test-rate-converter-arm", [], None),
    ("car-audio", "tests/test-car-audio-arm", [str(ROOT / "tests/fake-libasound-arm.so")], None),
    ("aux-source", "tests/test-aux-source-arm", [], None),
    ("carplay-source", "tests/test-carplay-source-arm", [], None),
    ("media-metadata", "tests/test-media-metadata-arm", [], None),
    ("media-recall", "tests/test-media-recall-arm", [], None),
    ("supervisor", "tests/test-supervisor-arm", [], None),
    ("update-package", "tests/test-update-package-arm", [], None),
    ("update-install", "tests/test-update-install-arm", [], None),
    ("update-flow", "tests/test-update-flow-arm", [], None),
    ("evo-reboot", "tests/test-evo-reboot-arm", [str(ROOT / "tests/fake-vmostclient-arm.so")], None),
    ("wireless-lifecycle", "tests/test-wireless-lifecycle-arm", [], None),
    ("session-phone", "tests/test-session-phone-arm", [str(ROOT / "tests/fixtures/session_phone.golden")], None),
    ("wireless-phone", "tests/test-wireless-phone-arm", [str(ROOT / "tests/fixtures/wireless_phone.golden")], None),
    ("hmi-load", "tests/test-hmiapp-load-arm", [str(ROOT / "hmiapp/libEntryAad.so")], None),
    ("hold-machine", "tests/test-hold-machine-arm", [], None),
    ("skip-hook", "tests/test-skip-hook-arm", [], None),
    ("voice-key", "tests/test-voice-key-arm", [], None),
    ("spawn-glibc", "tests/test-spawn-attr-arm", ["--hu-glibc"], None),
    # The developer tools: the recorder's parser on 32 bits, and evo-check's loading with every symbol bound.
    ("capture-selftest", "evo-capture", ["--selftest"], None),
    ("check-load", "evo-check", ["--help"], "--dbus-watch"),
]


def passed(result, expected):
    """True when the program exited 0 and printed what its case expects."""
    if result.returncode != 0:
        return False
    if expected is not None:
        return expected in result.stdout
    return "PASS" in result.stdout or result.stdout.rstrip().endswith(" OK")


# Cases that play sound on the clock take longer under QEMU (the music clock's real-time test).
TIMEOUTS = {"car-audio": 120}


def run_case(out, name, command, expected):
    start = monotonic()
    try:
        result = subprocess.run(
            command, cwd=ROOT, capture_output=True, text=True, errors="replace", timeout=TIMEOUTS.get(name, 60)
        )
        status = "PASS" if passed(result, expected) else f"FAIL (exit {result.returncode})"
        log = result.stdout + result.stderr
    except subprocess.TimeoutExpired as exc:
        status = "TIMEOUT"
        log = ((exc.stdout or b"") + (exc.stderr or b"")).decode(errors="replace")
    except OSError as exc:
        status, log = "FAIL", str(exc)
    elapsed = round(monotonic() - start, 2)
    path = out / f"{name}.log"
    path.write_text(f"{status} after {elapsed:.2f} s\n{log}")
    print(f"{status} ARM/QEMU {name} ({elapsed:.2f} s)" + (f": {path}" if status != "PASS" else ""), flush=True)
    return {"result": status, "seconds": elapsed}


def main():
    out = ROOT / "artifacts/validation-pc"
    out.mkdir(parents=True, exist_ok=True)
    report = {"vehicle_connected": False, "visual_result": "NOT TESTED", "tests": {}}
    for name, program, args, expected in CASES:
        path = ROOT / program
        entry = run_case(out, name, [*QEMU, str(path), *args], expected)
        if entry["result"] == "PASS":
            entry["binary_sha256"] = sha256(path.read_bytes()).hexdigest()
        report["tests"][name] = entry
    # The car's own LayerManagerControl, with a stub in place of the compositor (tests/lm_cli_stub.c).
    report["tests"]["lm-cli"] = run_case(out, "lm-cli", [sys.executable, "tests/test_real_lm_cli.py"], "PASS REAL HU")
    (out / "qemu.json").write_text(json.dumps(report, indent=2) + "\n")
    if any(entry["result"] != "PASS" for entry in report["tests"].values()):
        raise SystemExit(1)


if __name__ == "__main__":
    main()
