import os
from pathlib import Path
import subprocess
import sys
import zipfile


def main():
    wheel = Path(sys.argv[1]).resolve()
    installed = Path(sys.argv[2]).resolve()
    if sys.platform == "win32":
        native = "dream_pico_port_api.dll"
    elif sys.platform == "darwin":
        native = "libdream_pico_port_api.dylib"
    else:
        native = "libdream_pico_port_api.so"

    with zipfile.ZipFile(wheel) as archive:
        names = archive.namelist()
        for filename in (native, "LICENSE", "LICENSE.libusb", "AUTHORS.libusb",
                         "LIBUSB_SOURCE.txt", "DREAMPICOPORT_SOURCE.txt"):
            assert "dream_pico_port_api/" + filename in names, filename
        assert not any(name.startswith("dream_pico_port_api/libusb-1.0.") for name in names), names
        metadata = archive.read(next(name for name in names if name.endswith(".dist-info/WHEEL"))).decode()
        assert "Root-Is-Purelib: false" in metadata
        assert "Tag: py3-none-" in metadata

    if sys.platform == "darwin":
        dependencies = subprocess.check_output(["otool", "-L", str(installed / "dream_pico_port_api" / native)], text=True)
        assert "libusb" not in dependencies.lower(), dependencies
        architectures = {"arm64", "x86_64"}
        for library in (installed / "dream_pico_port_api").glob("*.dylib"):
            architectures.intersection_update(
                subprocess.check_output(["lipo", "-archs", str(library)], text=True).split()
            )
        if architectures == {"arm64", "x86_64"}:
            architecture = "universal2"
        else:
            assert len(architectures) == 1, architectures
            architecture = next(iter(architectures))
        assert wheel.name.endswith("_" + architecture + ".whl"), wheel.name
        platform = wheel.name[:-4].rsplit("-", 1)[1]
        assert f"Tag: py3-none-{platform}\n" in metadata, metadata
    elif sys.platform.startswith("linux"):
        dependencies = subprocess.check_output(["readelf", "-d", str(installed / "dream_pico_port_api" / native)], text=True)
        assert "libusb" not in dependencies.lower(), dependencies

    env = os.environ.copy()
    env.pop("PYTHONPATH", None)
    env.pop("LD_LIBRARY_PATH", None)
    env.pop("DYLD_LIBRARY_PATH", None)
    workspace = str(Path.cwd().resolve()).lower()
    env["PATH"] = os.pathsep.join(
        entry for entry in env.get("PATH", "").split(os.pathsep)
        if not str(Path(entry).resolve()).lower().startswith(workspace)
    )
    script = """
import ctypes.util
from pathlib import Path
import sys
sys.path.insert(0, sys.argv[1])
import dream_pico_port_api
def no_system_library(*args):
    raise AssertionError("wheel attempted to use a system library")
ctypes.util.find_library = no_system_library
assert isinstance(dream_pico_port_api.DppDevice.count(), int)
assert Path(dream_pico_port_api._library._lib._name).resolve() == Path(dream_pico_port_api.__file__).parent / sys.argv[2]
if sys.platform == "win32":
    import ctypes
    ctypes.windll.kernel32.GetModuleHandleW.argtypes = [ctypes.c_wchar_p]
    ctypes.windll.kernel32.GetModuleHandleW.restype = ctypes.c_void_p
    assert not ctypes.windll.kernel32.GetModuleHandleW("libusb-1.0.dll")
"""
    subprocess.run([sys.executable, "-c", script, str(installed), native], env=env, check=True)


if __name__ == "__main__":
    main()
