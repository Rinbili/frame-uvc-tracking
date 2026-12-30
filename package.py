"""Bundle the static Linux build, deployment tools and complete rebuild sources."""
from pathlib import Path
import hashlib
import os
import struct
import zipfile

os.chdir(Path(__file__).resolve().parent)
dist = Path("dist")
dist.mkdir(exist_ok=True)
binary = Path("build/frame-uvc").read_bytes()
if binary[:6] != b"\x7fELF\x02\x01" or struct.unpack_from("<H", binary, 18)[0] != 183:
    raise ValueError("Expected an ARM64 Linux ELF binary")
phoff = struct.unpack_from("<Q", binary, 32)[0]
entsize, count = struct.unpack_from("<HH", binary, 54)
if any(struct.unpack_from("<I", binary, phoff+i*entsize)[0] in (2, 3) for i in range(count)):
    raise ValueError("Expected a static build")

def read(path):
    return Path(path).read_bytes().replace(b"\r\n", b"\n")

def checksum(data, name):
    return hashlib.sha256(data).hexdigest() + "  " + name + "\n"

name = "FrameUVC-1.0.0-rc1-SteamFrame-arm64.zip"
with zipfile.ZipFile(dist / name, "w", zipfile.ZIP_DEFLATED) as z:
    def add(path, data):
        info = zipfile.ZipInfo("FrameUVC/" + path)
        info.create_system = 3
        info.external_attr = (0o100755 if path in ("frame-uvc", "source/setup/manage.sh", "source/setup/usb-rule.sh") else 0o100644) << 16
        z.writestr(info, data, compress_type=zipfile.ZIP_DEFLATED)
    add("frame-uvc", binary)
    add("SHA256SUMS",checksum(binary,"frame-uvc").encode())
    add("README.md",read("README.md"))
    add("docs/setup.png",Path("docs/setup.png").read_bytes())
    add("source/docs/setup.png",Path("docs/setup.png").read_bytes())
    for f in ["build.py", "package.py", "main.c", "mouth.h", "discovery.h", "test.c", "README.md"]:
        add("source/" + f,read(f))
    for f in sorted(Path("setup").iterdir()):
        if f.suffix in {".cs", ".manifest", ".sh", ".md", ".py", ".png"}:
            add("source/" + f.as_posix(), f.read_bytes() if f.suffix == ".png" else read(f))
    for f in ["libusb.tgz","libuvc.tgz","stb_image_write.h"]:
        add("source/.deps/" + f, Path(".deps",f).read_bytes())
    add("licenses/libusb-LGPL-2.1.txt", read(".deps/libusb/COPYING"))
    add("licenses/libuvc-BSD.txt", read(".deps/libuvc/LICENSE.txt"))
    add("licenses/stb.txt", read(".deps/stb_image_write.h").split(b"ALTERNATIVE A")[-1])
    add("licenses/musl.txt",read("musl-COPYRIGHT"))
    add("source/musl-COPYRIGHT",read("musl-COPYRIGHT"))
with zipfile.ZipFile(dist/name) as z:
    assert z.testzip() is None
hashline = checksum((dist/name).read_bytes(),name)
(dist/(name+".sha256")).write_bytes(hashline.encode())
print(hashline,checksum(binary,"frame-uvc"))
