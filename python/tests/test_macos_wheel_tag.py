import os
from pathlib import Path
import runpy
import unittest
from unittest import mock

from setuptools import Distribution
from setuptools.command.bdist_wheel import bdist_wheel


with mock.patch("setuptools.setup"):
    PlatformWheel = runpy.run_path(str(Path(__file__).resolve().parents[1] / "setup.py"))["PlatformWheel"]


class MacOSWheelTagTests(unittest.TestCase):
    def test_tags_follow_bundled_libraries(self):
        cases = [
            (["x86_64"], "x86_64"),
            (["arm64"], "arm64"),
            (["x86_64 arm64"], "universal2"),
            (["x86_64 arm64", "arm64"], "arm64"),
        ]
        for library_architectures, expected in cases:
            with self.subTest(library_architectures=library_architectures):
                environment = {"DPP_NATIVE_LIBRARY": "native.dylib"}
                if len(library_architectures) == 2:
                    environment["DPP_LIBUSB_LIBRARY"] = "libusb.dylib"
                with mock.patch.dict(os.environ, environment, clear=True), \
                     mock.patch.object(bdist_wheel, "get_tag", return_value=("cp311", "cp311", "macosx_12_0_universal2")), \
                     mock.patch("subprocess.check_output", side_effect=library_architectures):
                    tag = PlatformWheel(Distribution()).get_tag()
                self.assertEqual(tag, ("py3", "none", "macosx_12_0_" + expected))

    def test_incompatible_libraries_fail(self):
        environment = {"DPP_NATIVE_LIBRARY": "native.dylib", "DPP_LIBUSB_LIBRARY": "libusb.dylib"}
        with mock.patch.dict(os.environ, environment, clear=True), \
             mock.patch.object(bdist_wheel, "get_tag", return_value=("cp311", "cp311", "macosx_11_0_universal2")), \
             mock.patch("subprocess.check_output", side_effect=["arm64", "x86_64"]):
            with self.assertRaisesRegex(ValueError, "no supported architecture in common"):
                PlatformWheel(Distribution()).get_tag()

    def test_non_macos_platform_is_unchanged(self):
        with mock.patch.object(bdist_wheel, "get_tag", return_value=("cp311", "cp311", "linux_x86_64")), \
             mock.patch("subprocess.check_output") as lipo:
            tag = PlatformWheel(Distribution()).get_tag()
        self.assertEqual(tag, ("py3", "none", "linux_x86_64"))
        lipo.assert_not_called()


if __name__ == "__main__":
    unittest.main()
