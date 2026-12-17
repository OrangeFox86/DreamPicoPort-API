import os
import shutil
import subprocess
from pathlib import Path

from setuptools import Distribution, setup
from setuptools.command.bdist_wheel import bdist_wheel
from setuptools.command.build_py import build_py


ROOT = Path(__file__).resolve().parent.parent


def revision_from_env(name):
    revision = os.environ[name]
    if len(revision) != 40 or any(c not in "0123456789abcdef" for c in revision.lower()):
        raise ValueError(f"{name} must be a full commit hash")
    return revision


class PlatformDistribution(Distribution):
    def has_ext_modules(self):
        return True


class PlatformWheel(bdist_wheel):
    def get_tag(self):
        _, _, platform = super().get_tag()
        if platform.startswith("macosx_"):
            libraries = [os.environ["DPP_NATIVE_LIBRARY"]]
            if os.environ.get("DPP_LIBUSB_LIBRARY"):
                libraries.append(os.environ["DPP_LIBUSB_LIBRARY"])
            architectures = {"arm64", "x86_64"}
            for library in libraries:
                architectures.intersection_update(
                    subprocess.check_output(["lipo", "-archs", library], text=True).split()
                )
            if architectures == {"arm64", "x86_64"}:
                architecture = "universal2"
            elif len(architectures) == 1:
                architecture = next(iter(architectures))
            else:
                raise ValueError("The bundled macOS libraries have no supported architecture in common")
            prefix, major, minor, _ = platform.split("_", 3)
            platform = f"{prefix}_{major}_{minor}_{architecture}"
        return "py3", "none", platform


class BuildPython(build_py):
    def run(self):
        super().run()
        native = Path(os.environ["DPP_NATIVE_LIBRARY"]).resolve(strict=True)
        revision = revision_from_env("DPP_LIBUSB_REVISION")
        source_revision = revision_from_env("DPP_SOURCE_REVISION")
        destination = Path(self.build_lib) / "dream_pico_port_api"
        for stale in destination.glob("libusb-1.0.*"):
            stale.unlink()
        shutil.copy2(native, destination / native.name)
        if os.environ.get("DPP_LIBUSB_LIBRARY"):
            libusb = Path(os.environ["DPP_LIBUSB_LIBRARY"]).absolute()
            if not libusb.is_file():
                raise FileNotFoundError(libusb)
            shutil.copy2(libusb, destination / libusb.name)
        shutil.copy2(ROOT / "LICENSE", destination / "LICENSE")
        shutil.copy2(ROOT / "ext/libusb-cmake/libusb/COPYING", destination / "LICENSE.libusb")
        shutil.copy2(ROOT / "ext/libusb-cmake/libusb/AUTHORS", destination / "AUTHORS.libusb")
        (destination / "LIBUSB_SOURCE.txt").write_text(
            "The bundled libusb source is available at:\n"
            f"https://github.com/libusb/libusb-cmake/tree/{revision}/libusb\n",
            encoding="utf-8",
        )
        (destination / "DREAMPICOPORT_SOURCE.txt").write_text(
            "The corresponding DreamPicoPort source is available at:\n"
            f"https://github.com/OrangeFox86/DreamPicoPort-API/tree/{source_revision}\n",
            encoding="utf-8",
        )


setup(
    name="dream_pico_port_api",
    version=(ROOT / "VERSION").read_text(encoding="utf-8").strip(),
    description="Python bindings for the DreamPicoPort host API",
    python_requires=">=3.7",
    packages=["dream_pico_port_api"],
    distclass=PlatformDistribution,
    cmdclass={"bdist_wheel": PlatformWheel, "build_py": BuildPython},
)
