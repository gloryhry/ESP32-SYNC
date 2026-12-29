"""Check the selected package before opening the serial port."""
import pathlib
import sys
from package_firmware import read_json, sha256


def verify(path, board, profile):
    manifest = read_json(path / "manifest.json")
    config = read_json(path / "sdkconfig.json")
    app = "esp32_sync" if profile == "production" else "esp32_sync_ap_probe"
    if (manifest["target"], manifest["board"], manifest["profile"], manifest["project"]) != (
            "esp32c3", board, profile, app):
        raise ValueError("Wrong target, board or profile")
    if [b for b in ("core", "supermini") if config.get("SYNC_BOARD_" + b.upper())] != [board]:
        raise ValueError("Board differs from build configuration")
    expected = {"bootloader.bin": 0, "partition-table.bin": 0x8000, app + ".bin": 0x10000}
    for item in manifest["files"]:
        if item.get("overwrites_nvs"):
            continue
        name = item["file"]
        if expected.pop(name) != int(item["offset"], 0) or sha256(path / name) != item["sha256"]:
            raise ValueError(f"Invalid offset or checksum for {name}")
    if expected:
        raise ValueError("Missing image entries")


if __name__ == "__main__":
    try:
        verify(pathlib.Path(sys.argv[1]), *sys.argv[2:])
    except (KeyError, OSError, ValueError) as exc:
        sys.exit(f"Package rejected: {exc}")
