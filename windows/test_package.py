# SPDX-License-Identifier: GPL-3.0-or-later
"""Regression tests for the Windows release inventory and path checks."""
from pathlib import Path
import tempfile
import unittest

from inventory import packages
from package import check_build_paths


class PackageTests(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.app = Path(work.name) / "app"
        self.app.mkdir()
        self.prefix = Path(work.name) / "msys64/ucrt64"

    def test_build_paths(self):
        dll = self.app / "example.dll"
        for path in (str(Path.home()), self.prefix.as_posix(), str(Path(__file__).resolve().parents[1])):
            for encoding in ("utf-8", "utf-16le"):
                with self.subTest(path=path, encoding=encoding):
                    dll.write_bytes(b"MZ\0" + path.encode(encoding) + b"\0")
                    with self.assertRaisesRegex(RuntimeError, r"example\.dll"):
                        check_build_paths(self.app, self.prefix)
        dll.write_bytes(b"MZ\0./src/main.cpp\0ucrt64/include/lv2/atom/forge.h")
        check_build_paths(self.app, self.prefix)

    def test_resource_only_package(self):
        record = self.prefix.parent / "var/lib/pacman/local/mingw-w64-ucrt-x86_64-sample-1.0"
        record.mkdir(parents=True)
        (record / "desc").write_text("%NAME%\nmingw-w64-ucrt-x86_64-sample\n\n%VERSION%\n1.0-1\n\n")
        (record / "files").write_text("%FILES%\nucrt64/bin/data/test.mo\nucrt64/share/qt6/qml/foo/test.qml\n")
        self.assertEqual(list(packages(self.prefix, self.app)), [])
        for name in ("data/test.mo", "qml/foo/test.qml"):
            path = self.app / name
            path.parent.mkdir(parents=True)
            path.touch()
        result, = packages(self.prefix, self.app)
        self.assertEqual(result[0], "sample")
        self.assertEqual(result[3], ["2 resource files"])


if __name__ == "__main__":
    unittest.main()
