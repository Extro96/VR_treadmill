"""Plan or prepare private sector backups for the ESP32 bench."""

import argparse
import hashlib
import json
from pathlib import Path
import shlex


FLASH_SIZE = 4 * 1024 * 1024
SECTOR_SIZE = 4096
FLASH_OPTIONS = ["--flash-mode", "dio", "--flash-freq", "40m", "--flash-size", "4MB"]
IMAGE_OFFSETS = (0x1000, 0x8000, 0x10000)


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def read_plan(build):
    flash_args = (build / "flash_args").read_bytes()
    flasher_args = (build / "flasher_args.json").read_bytes()
    settings = json.loads(flasher_args)
    args = shlex.split(flash_args.decode("utf-8"))
    if args[: len(FLASH_OPTIONS)] != FLASH_OPTIONS or len(args) != len(FLASH_OPTIONS) + 6:
        raise ValueError("Unexpected flash_args for the 4 MiB bench")
    image_args = args[len(FLASH_OPTIONS) :]
    files = dict(zip(image_args[::2], image_args[1::2], strict=True))
    if files != settings["flash_files"] or settings["extra_esptool_args"]["chip"] != "esp32":
        raise ValueError("flash_args and flasher_args.json disagree on the ESP32 images")

    offsets = sorted((int(offset, 16), name) for offset, name in files.items())
    if tuple(offset for offset, _ in offsets) != IMAGE_OFFSETS:
        raise ValueError("Unexpected offsets for the single-app bench")

    images = []
    previous_end = 0
    for address, filename in offsets:
        path = (build / filename).resolve(strict=True)
        if not path.is_relative_to(build):
            raise ValueError("Image is outside the build directory")
        data = path.read_bytes()
        end = address + ((len(data) + SECTOR_SIZE - 1) // SECTOR_SIZE) * SECTOR_SIZE
        if not data or address < previous_end or end > FLASH_SIZE:
            raise ValueError("Empty, overlapping or out-of-range flash image")
        if address == 0x8000 and end != address + SECTOR_SIZE:
            raise ValueError("The partition table must fit in one sector before NVS")
        images.append(
            {
                "offset": f"{address:#x}",
                "length": end - address,
                "image": filename,
                "image_length": len(data),
                "image_sha256": sha256(data),
            }
        )
        previous_end = end
    return images, sha256(flash_args), sha256(flasher_args)


def changed_ranges(before, after):
    start = None
    for index in range(0, len(before), SECTOR_SIZE):
        stop = index + SECTOR_SIZE
        if before[index:stop] != after[index:stop]:
            if start is None:
                start = index
        elif start is not None:
            yield start, index
            start = None
    if start is not None:
        yield start, len(before)


def prepare(build, backup, expected_hash, output, readback):
    baseline = backup.read_bytes()
    baseline_hash = sha256(baseline)
    if len(baseline) != FLASH_SIZE or baseline_hash != expected_hash.casefold():
        raise ValueError("Full backup size or SHA-256 does not match")

    images, flash_args_hash, flasher_args_hash = read_plan(build)
    fragments = []
    for image in images:
        address = int(image["offset"], 16)
        length = image["length"]
        before = baseline[address : address + length]
        spans = [(0, length)]
        if readback is not None:
            after = (readback / f"after-{address:#x}.bin").read_bytes()
            if len(after) != length:
                raise ValueError(f"Readback length differs at {address:#x}")
            spans = list(changed_ranges(before, after))
        for start, end in spans:
            offset = f"{address + start:#x}"
            fragments.append((offset, before[start:end]))

    output.mkdir()
    restore = []
    for offset, data in fragments:
        name = f"restore-{offset}.bin"
        (output / name).write_bytes(data)
        restore.append({"offset": offset, "file": name, "length": len(data), "sha256": sha256(data)})
    manifest = {
        "backup_sha256": baseline_hash,
        "flash_args_sha256": flash_args_hash,
        "flasher_args_sha256": flasher_args_hash,
        "based_on_readback": readback is not None,
        "images": images,
        "restore": restore,
    }
    (output / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(f"Prepared {len(restore)} restore range(s). Keep the directory private.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="Separate ESP32 bench build directory")
    parser.add_argument("backup", type=Path, nargs="?", help="Private full flash readback")
    parser.add_argument("output", type=Path, nargs="?", help="New private directory under work/")
    parser.add_argument("--sha256", help="Known SHA-256 of the original full backup")
    parser.add_argument("--readback", type=Path, help="Private after-0xOFFSET.bin readbacks")
    parser.add_argument("--plan-only", action="store_true", help="Print image sector ranges without opening a backup")
    args = parser.parse_args()
    if args.plan_only and any((args.backup, args.output, args.sha256, args.readback)):
        parser.error("--plan-only accepts only the build directory")
    if not args.plan_only and not all((args.backup, args.output, args.sha256)):
        parser.error("backup, output and --sha256 are required to prepare rollback fragments")
    try:
        build = args.build.resolve(strict=True)
        if args.plan_only:
            images, flash_args_hash, flasher_args_hash = read_plan(build)
            print(json.dumps({
                "images": images,
                "flash_args_sha256": flash_args_hash,
                "flasher_args_sha256": flasher_args_hash,
            }, indent=2))
        else:
            prepare(build, args.backup, args.sha256, args.output, args.readback)
    except (OSError, ValueError, KeyError) as error:
        parser.exit(1, f"Cannot prepare rollback: {error}\n")


if __name__ == "__main__":
    main()
