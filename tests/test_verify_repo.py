# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Regression tests for reading historical Git blobs."""

import sys
import tempfile
import unittest
from contextlib import ExitStack
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import verify_repo  # noqa: E402


class ReadBlobsTest(unittest.TestCase):
    def setUp(self):
        contexts = ExitStack()
        self.addCleanup(contexts.close)
        directory = contexts.enter_context(tempfile.TemporaryDirectory())
        contexts.enter_context(patch.object(verify_repo, "ROOT", Path(directory)))
        verify_repo.git("init", "--quiet")

    def write_blob(self, data):
        return verify_repo.git("hash-object", "-w", "--stdin", data=data).decode("ascii").strip()

    def test_reads_binary_and_empty_blobs_in_order(self):
        binary = b"\x7fELF\n\0\xff"
        binary_oid = self.write_blob(binary)
        empty_oid = self.write_blob(b"")
        blobs = list(verify_repo.read_blobs([("binary", binary_oid), ("empty", empty_oid), ("alias", binary_oid)]))
        expected = [("binary", binary_oid, binary), ("empty", empty_oid, b""), ("alias", binary_oid, binary)]
        self.assertEqual(blobs, expected)

    def test_rejects_missing_blob(self):
        with self.assertRaisesRegex(ValueError, "missing: expected a Git blob"):
            list(verify_repo.read_blobs([("missing", "0" * 40)]))


if __name__ == "__main__":
    unittest.main()
