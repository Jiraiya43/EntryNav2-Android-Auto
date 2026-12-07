# Copyright (c) 2026 Jiraiya43
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""The release verifier must not report success before checking the plugin ABI."""

import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import call, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import verify_wireless  # noqa: E402


class ReleasePluginCheckTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        for name, _ in verify_wireless.RELEASE_PROGRAMS:
            (self.root / name).write_bytes(b"program fixture")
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

    def test_valid_plugin_preserves_release_report(self):
        with (
            patch.object(verify_wireless, "ROOT", self.root),
            patch.object(verify_wireless, "check_help"),
            patch.object(verify_wireless, "check_arm_elf", return_value=(None, [], [])) as check,
            contextlib.redirect_stdout(io.StringIO()),
        ):
            verify_wireless.main()
            check.assert_has_calls([call(self.root / "hmiapp/libEntryAad.so", shared=True)])
        report = json.loads(self.report.read_text())
        self.assertEqual(set(report["binaries"]), {"entry-aad", "aa-supervisor"})
        self.assertEqual(report["hardware_test"], "NOT RUN")


if __name__ == "__main__":
    unittest.main()
