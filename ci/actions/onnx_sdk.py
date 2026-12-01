"""Prepare the CPU SDK for CMake from Microsoft's cross-platform NuGet package."""
import base64
import hashlib
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.request
import zipfile
from pathlib import Path

VERSION = "1.21.0"
URL = (f"https://api.nuget.org/v3-flatcontainer/microsoft.ml.onnxruntime/{VERSION}/"
       f"microsoft.ml.onnxruntime.{VERSION}.nupkg")
SHA512 = "PddxGk16sCyK0BudOE9OPo/ep9iPjq1RXPP+BSc29joQSyFo+ZzrDk3QrrcOYZw1aubdsdE/WMF7A+Kn/XoaHg=="


def prepare(package, platform, dest):
    with package.open("rb") as stream:
        if hashlib.file_digest(stream, "sha512").digest() != base64.b64decode(SHA512):
            raise ValueError("ONNX Runtime download checksum mismatch")
    with zipfile.ZipFile(package) as archive:
        def copy(name, path):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(archive.read(name))

        for name in archive.namelist():
            if name.startswith("build/native/include/") and name.endswith(".h"):
                copy(name, dest / "include" / Path(name).name)
        if not (dest / "include/onnxruntime_cxx_api.h").is_file():
            raise ValueError("Missing ONNX C++ headers")
        for name in ("LICENSE", "ThirdPartyNotices.txt"):
            copy(name, dest / name)
        prefix = f"runtimes/{platform}/native/"
        if platform.startswith("win-"):
            copy(prefix + "onnxruntime.dll", dest / "bin/onnxruntime.dll")
            copy(prefix + "onnxruntime.lib", dest / "lib/onnxruntime.lib")
        else:
            lib = dest / "lib/libonnxruntime.so"
            copy(prefix + lib.name, lib)
            dynamic = subprocess.check_output(["readelf", "-d", lib], text=True)
            soname = re.search(r"\(SONAME\).*\[(libonnxruntime\.so(?:\.\d+)*)\]", dynamic)[1]
            if soname != lib.name:
                lib.rename(lib.with_name(soname))
                lib.symlink_to(soname)


if __name__ == "__main__":
    platform, dest = sys.argv[1:]
    with tempfile.TemporaryDirectory() as tmp:
        package = Path(tmp) / "ort.nupkg"
        with urllib.request.urlopen(URL, timeout=120) as response, package.open("wb") as stream:
            shutil.copyfileobj(response, stream)
        prepare(package, platform, Path(dest))
