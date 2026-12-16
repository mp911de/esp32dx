import contextlib
import importlib.util
import shutil
import time
from pathlib import Path

import mac_process

ROOT = Path(__file__).resolve().parent.parent
FLOPPY = "/edx-signal.img"
START_SECONDS = 60


def suite():
    specification = importlib.util.spec_from_file_location("device_suite", ROOT / "native/device-suite.py")
    module = importlib.util.module_from_spec(specification)
    specification.loader.exec_module(module)
    return module


def floppy(service, path):
    service.request("guest/media?drive=floppy" + (f"&path={path}" if path else ""), "POST")


@contextlib.contextmanager
def on_mac(build, image, folder, slow_card_ms=0):
    storage = folder / "storage"
    storage.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(image, storage / FLOPPY[1:])
    environment = {"ESP386_STORAGE": str(storage), "ESP386_BIOS": str(build / "bios.bin"),
                   "ESP386_VGA_BIOS": str(build / "vgabios.bin"), "ESP386_FLOPPY": str(storage / FLOPPY[1:])}
    if slow_card_ms:
        environment |= {"DYLD_INSERT_LIBRARIES": str(build / "libslow-card.dylib"), "SLOW_CARD_MS": str(slow_card_ms)}
    with mac_process.Mac(ROOT / "build/mac/esp386dx.elf", environment, folder / "device.log") as mac:
        yield mac.base, suite().Service(mac.base.removeprefix("http://").rstrip("/"))


@contextlib.contextmanager
def on_device(target, image):
    service = suite().Service(target)
    before = service.status()["system"]
    if (before.get("floppy") or {}).get("source"):
        raise SystemExit("FAIL drive A: of the Device is in use. Eject its floppy first.")
    service.upload(FLOPPY, image)
    try:
        floppy(service, FLOPPY)
        service.request("guest/reset", "POST")
        mac_process.until(lambda: service.status()["system"]["state"] == "preboot", "the Pre-boot screen did not appear",
                          START_SECONDS)
        mac_process.boot(f"http://{target}/", START_SECONDS)
        yield f"http://{target}/", service
    finally:
        floppy(service, None)
        service.request("guest/reset", "POST")
        time.sleep(1)
        service.request("files?path=" + FLOPPY, "DELETE")


def guest(target, build, image, folder, slow_card_ms=0):
    return on_device(target, image) if target else on_mac(build, image, folder, slow_card_ms)
