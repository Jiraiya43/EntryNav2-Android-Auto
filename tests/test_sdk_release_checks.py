# Copyright (c) 2026 Jiraiya43
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The release verifier must not report success before checking the plugin ABI."""

import contextlib
import io
import json
import sys
import tempfile
import unittest
from hashlib import sha256
from pathlib import Path
from unittest.mock import call, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import package_release  # noqa: E402
import verify_wireless  # noqa: E402


class ReleasePluginCheckTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        for name, _ in verify_wireless.RELEASE_PROGRAMS:
            (self.root / name).write_bytes(b"program fixture")
        self.plugin = self.root / "hmiapp/libEntryAad.so"
        self.plugin.parent.mkdir()
        self.plugin.write_bytes(b"plugin fixture")
        self.report = self.root / "artifacts/wireless-validation.json"

    def test_invalid_plugin_prevents_success_report(self):
        with (
            patch.object(verify_wireless, "ROOT", self.root),
            patch.object(verify_wireless, "check_help"),
            patch.object(
                verify_wireless,
                "check_arm_elf",
                side_effect=[(None, [], []), (None, [], []), SystemExit("FAIL: invalid plugin")],
            ) as check,
            contextlib.redirect_stdout(io.StringIO()) as output,
        ):
            with self.assertRaisesRegex(SystemExit, "invalid plugin"):
                verify_wireless.main()
            check.assert_has_calls([call(self.root / "hmiapp/libEntryAad.so", shared=True)])
        self.assertFalse(self.report.exists())
        self.assertNotIn("PASS", output.getvalue())

    def validate(self):
        with (
            patch.object(verify_wireless, "ROOT", self.root),
            patch.object(verify_wireless, "check_help"),
            patch.object(verify_wireless, "check_arm_elf", return_value=(None, [], [])) as check,
            contextlib.redirect_stdout(io.StringIO()),
        ):
            verify_wireless.main()
            check.assert_has_calls([call(self.root / "hmiapp/libEntryAad.so", shared=True)])

    def test_valid_plugin_is_fingerprinted_and_packaged(self):
        self.validate()
        report = json.loads(self.report.read_text())
        self.assertEqual(
            report["binaries"]["hmiapp/libEntryAad.so"]["sha256"], sha256(self.plugin.read_bytes()).hexdigest()
        )
        self.assertEqual(report["hardware_test"], "NOT RUN")
        with patch.object(package_release, "ROOT", self.root):
            files = package_release.validated_binaries()
        self.assertEqual(files[f"{package_release.PLUGIN}/libEntryAad.so"], self.plugin.read_bytes())

    def test_rebuilt_plugin_is_rejected_by_packaging(self):
        self.validate()
        self.plugin.write_bytes(b"rebuilt plugin")
        with (
            patch.object(package_release, "ROOT", self.root),
            self.assertRaisesRegex(SystemExit, "hmiapp/libEntryAad.so differs"),
        ):
            package_release.validated_binaries()

    def test_report_without_plugin_fingerprint_is_rejected(self):
        self.validate()
        report = json.loads(self.report.read_text())
        del report["binaries"]["hmiapp/libEntryAad.so"]
        self.report.write_text(json.dumps(report))
        with (
            patch.object(package_release, "ROOT", self.root),
            self.assertRaisesRegex(SystemExit, "hmiapp/libEntryAad.so differs"),
        ):
            package_release.validated_binaries()


if __name__ == "__main__":
    unittest.main()
