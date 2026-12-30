"""Cross-build using Python 3.10+ and Zig 0.14.1. No system libuvc or SDK needed."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tarfile
import urllib.request

ROOT = Path(__file__).resolve().parent
os.chdir(ROOT)
cache = Path(".deps")
cache.mkdir(exist_ok=True)
Path("build").mkdir(exist_ok=True)
zig = os.getenv("ZIG", "zig")
sources = {
    "libuvc.tgz": ("https://codeload.github.com/libuvc/libuvc/tar.gz/v0.0.9",
                   "825775b21b8558ac2afcbc2561ab1e5081898c9b0296673fcaa7cabb6e94078e"),
    "libusb.tgz": ("https://codeload.github.com/libusb/libusb/tar.gz/v1.0.29",
                   "7c2dd39c0b2589236e48c93247c986ae272e27570942b4163cb00a060fcf1b74"),
    "stb_image_write.h": ("https://raw.githubusercontent.com/nothings/stb/f58f558c120e9b32c217290b80bad1a0729fbb2c/stb_image_write.h",
                          "cbd5f0ad7a9cf4468affb36354a1d2338034f2c12473cf1a8e32053cb6914a05"),
}
for name, (url, sha) in sources.items():
    file = cache / name
    if not file.exists():
        with urllib.request.urlopen(url, timeout=90) as r:
            raw = r.read()
        if hashlib.sha256(raw).hexdigest() != sha:
            raise ValueError(name)
        file.write_bytes(raw)
    if hashlib.sha256(file.read_bytes()).hexdigest() != sha:
        raise ValueError("Unexpected SHA-256 for " + name)
    dest = cache / file.stem
    if name.endswith(".tgz") and not dest.exists():
        with tarfile.open(file) as tf:
            for member in tf:
                if not member.isfile():
                    continue
                path = dest.joinpath(*Path(member.name).parts[1:])
                if not path.resolve().is_relative_to(dest.resolve()):
                    raise ValueError(member.name)
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(tf.extractfile(member).read())

usb = cache / "libusb/libusb"
uvc = cache / "libuvc"
cfg = Path("build/config.h")
cfg.write_text("""#define DEFAULT_VISIBILITY __attribute__((visibility("default")))
#define ENABLE_LOGGING 1
#define HAVE_ASM_TYPES_H 1
#define HAVE_CLOCK_GETTIME 1
#define HAVE_NFDS_T 1
#define HAVE_PIPE2 1
#define HAVE_SYS_TIME_H 1
#define HAVE_EVENTFD 1
#define HAVE_TIMERFD 1
#define HAVE_PTHREAD_SETNAME_NP 1
#define PLATFORM_POSIX 1
#define PRINTF_FORMAT(a,b) __attribute__((format(printf,a,b)))
#define _GNU_SOURCE 1
""")
header = Path("build/libuvc/libuvc_config.h")
header.parent.mkdir(exist_ok=True)
template = (uvc / "include/libuvc/libuvc_config.h.in").read_text()
for var, value in zip(["", "_MAJOR", "_MINOR", "_PATCH"], ["0.0.9", "0", "0", "9"]):
    template = template.replace("@libuvc_VERSION" + var + "@", value)
header.write_text(template.replace("#cmakedefine LIBUVC_HAS_JPEG 1", ""))
libs = [usb / (n + ".c") for n in ("core", "descriptor", "hotplug", "io", "strerror", "sync",
         "os/events_posix", "os/threads_posix", "os/linux_netlink", "os/linux_usbfs")]
libs += [uvc / "src" / (n + ".c") for n in ("ctrl", "ctrl-gen", "device", "diag", "frame", "init", "stream", "misc")]
if "--test" in sys.argv:
    binary = "build/test.exe" if os.name == "nt" else "build/test"
    subprocess.run([zig, "cc", "-O2", "-I.deps", "test.c", "-o", binary], check=True)
    subprocess.run([binary], check=True)
else:
    subprocess.run([zig, "cc", "-target", "aarch64-linux-musl", "-static", "-O2", "-s",
                    "-std=gnu11", "-Ibuild", "-I.deps", "-I" + str(usb), "-I" + str(uvc / "include"),
                    "-DLIBUVC_NUM_TRANSFER_BUFS=8", "-DLIBUVC_PACKETS_PER_TRANSFER_MAX=16",
                    "main.c", *libs, "-o", "build/frame-uvc"], check=True)
