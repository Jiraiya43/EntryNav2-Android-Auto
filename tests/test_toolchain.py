# Copyright (c) 2026 Jiraiya43
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Exercise the toolchain wrapper's mounts and user mapping without running Docker."""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DOCKER = """
import json
import os
import sys
from pathlib import Path

args = sys.argv[1:]
with Path(os.environ["DOCKER_LOG"]).open("a") as log:
    log.write(json.dumps(args) + "\\n")
if args[0] == "info":
    if os.environ.get("DOCKER_INFO_FAIL"):
        print("Docker unavailable", file=sys.stderr)
        sys.exit(1)
    print(os.environ["DOCKER_SECURITY"])
elif "entrynav2-sdk:4.7" in args:
    work = Path(next(arg.removesuffix(":/work") for arg in args if arg.endswith(":/work")))
    for name in ("entry-aad", "aa-supervisor", "hmiapp/libEntryAad.so"):
        path = work / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text("fake artifact\\n")
"""


class ToolchainWrapperTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.project = self.root / "project"
        for directory in ("toolchain", "core", "platform", "hmiapp", "tools"):
            (self.project / directory).mkdir(parents=True)
        for name in ("Makefile", "VERSION"):
            (self.project / name).write_text("fixture\n")
        self.wrapper = self.project / "toolchain/tc.sh"
        shutil.copyfile(ROOT / "toolchain/tc.sh", self.wrapper)
        self.log = self.root / "docker.jsonl"
        docker = self.root / "docker"
        docker.write_text(f"#!{sys.executable}\n{DOCKER}")
        docker.chmod(0o755)
        fake_id = self.root / "id"
        fake_id.write_text('#!/bin/sh\ncase "$1" in\n  -u) echo 1234 ;;\n  -g) echo 2345 ;;\n  *) exit 1 ;;\nesac\n')
        fake_id.chmod(0o755)
        self.env = {
            **os.environ,
            "PATH": f"{self.root}{os.pathsep}{os.environ['PATH']}",
            "DOCKER_LOG": str(self.log),
            "DOCKER_SECURITY": '["name=seccomp"]',
            "HU_ROOTFS": str(self.root / "missing"),
        }
        self.env.pop("DOCKER_INFO_FAIL", None)

    def run_wrapper(self, *args):
        return subprocess.run(
            ["bash", str(self.wrapper), *args], cwd=self.root, env=self.env, capture_output=True, text=True
        )

    def calls(self):
        return [json.loads(line) for line in self.log.read_text().splitlines()]

    def firmware(self):
        rootfs = self.root / "firmware copy"
        (rootfs / "lib").mkdir(parents=True)
        (rootfs / "lib/ld-linux-armhf.so.3").touch()
        (self.root / "firmware-link").symlink_to(rootfs, target_is_directory=True)
        self.env["HU_ROOTFS"] = "firmware-link"
        return rootfs

    def test_rootful_mounts_canonical_firmware_read_only(self):
        rootfs = self.firmware()
        result = self.run_wrapper("make", "all")
        self.assertEqual(result.returncode, 0, result.stderr)
        run = self.calls()[-1]
        self.assertEqual(run[run.index("-u") + 1], "1234:2345")
        self.assertIn(f"{rootfs}:/sysroot:ro", run)
        self.assertEqual(run[-3:], ["entrynav2-tc:4.7", "make", "all"])

    def test_rootless_uses_mapped_container_root(self):
        self.firmware()
        self.env["DOCKER_SECURITY"] = '["name=seccomp", "name=rootless"]'
        result = self.run_wrapper("make", "all")
        self.assertEqual(result.returncode, 0, result.stderr)
        run = self.calls()[-1]
        self.assertEqual(run[run.index("-u") + 1], "0:0")

    def test_missing_firmware_fails_before_docker_run(self):
        result = self.run_wrapper("make", "all")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Missing ARM loader", result.stderr)
        self.assertEqual([call[0] for call in self.calls()], ["info"])

    def test_sdk_uses_same_identity_for_build_and_link_without_firmware(self):
        self.env["DOCKER_SECURITY"] = '["name=rootless"]'
        result = self.run_wrapper("--sdk", "make", "-j2", "all")
        self.assertEqual(result.returncode, 0, result.stderr)
        runs = self.calls()[1:]
        self.assertEqual(len(runs), 2)
        for run in runs:
            self.assertEqual(run[run.index("-u") + 1], "0:0")
            self.assertIn("SYSROOT=/opt/sdk", run)
            self.assertFalse(any(":/sysroot" in arg for arg in run))
            self.assertIn("entrynav2-sdk:4.7", run)
        self.assertIn("sdk-link-check", runs[1])
        self.assertTrue((self.project / "artifacts/sdk/hmiapp/libEntryAad.so").is_file())
        self.assertEqual(list((self.project / "artifacts/sdk").glob(".work.*")), [])

    def test_docker_info_failure_is_not_treated_as_rootful(self):
        self.firmware()
        self.env["DOCKER_INFO_FAIL"] = "1"
        result = self.run_wrapper("make", "all")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Docker unavailable", result.stderr)
        self.assertEqual([call[0] for call in self.calls()], ["info"])


if __name__ == "__main__":
    unittest.main()
