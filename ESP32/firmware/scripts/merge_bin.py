#!/usr/bin/env python3
"""Merge ESP32-S3 PlatformIO/ESP-IDF build artifacts into a single flashable .bin.

Reads exact flash offsets and flash settings dynamically from
`<build-dir>/flasher_args.json` so partition/bootloader offsets can never drift,
invokes the installed `esptool` (`merge-bin` or `merge_bin`, compatible with
both esptool v4 and v5), and validates the resulting merged image (size > 64 KiB
and ESP32-S3 bootloader magic byte 0xE9 at offset 0x0).

Stdlib only.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import pathlib
import shutil
import subprocess
import sys


DEFAULT_BUILD_DIR = (
    pathlib.Path(__file__).resolve().parent.parent
    / ".pio"
    / "build"
    / "seeed_xiao_esp32s3"
)
DEFAULT_OUTPUT_NAME = "eczas-xiao-esp32s3-merged.bin"
MIN_MERGED_SIZE = 65536
ESP_BOOTLOADER_MAGIC = 0xE9


def _parse_offset(offset_str: str) -> int:
    return int(offset_str.strip(), 0)


def _resolve_flash_file(build_dir: pathlib.Path, offset: int, rel_path: str) -> pathlib.Path:
    """Resolve an entry from flasher_args.json against a PlatformIO build dir."""
    direct = build_dir / rel_path
    if direct.is_file():
        return direct

    basename = pathlib.Path(rel_path).name
    flat = build_dir / basename
    if flat.is_file():
        return flat

    # PlatformIO flattens ESP-IDF output names in .pio/build/<env>/
    aliases: list[str] = []
    lower = rel_path.lower().replace("\\", "/")
    if "bootloader" in lower or offset == 0x0:
        aliases.append("bootloader.bin")
    if "partition" in lower or offset == 0x8000:
        aliases.extend(["partitions.bin", "partition-table.bin"])
    if offset >= 0x10000:
        aliases.append("firmware.bin")

    for name in aliases:
        candidate = build_dir / name
        if candidate.is_file():
            return candidate

    raise FileNotFoundError(
        f"Missing flash segment for offset 0x{offset:x}: tried '{rel_path}' "
        f"and {aliases} under '{build_dir}'"
    )


def load_flash_layout(
    build_dir: pathlib.Path,
) -> tuple[list[tuple[int, pathlib.Path]], dict[str, str], str]:
    """Load ordered (offset, file_path) segments and flash settings."""
    flasher_args = build_dir / "flasher_args.json"
    if flasher_args.is_file():
        data = json.loads(flasher_args.read_text(encoding="utf-8"))
        flash_files = data.get("flash_files")
        if not isinstance(flash_files, dict) or not flash_files:
            raise ValueError(f"{flasher_args} has no 'flash_files' mapping")

        segments: list[tuple[int, pathlib.Path]] = []
        for off_str, rel_path in flash_files.items():
            offset = _parse_offset(off_str)
            resolved = _resolve_flash_file(build_dir, offset, str(rel_path))
            segments.append((offset, resolved))
        segments.sort(key=lambda item: item[0])

        raw_settings = data.get("flash_settings") or {}
        settings = {
            "flash_mode": str(raw_settings.get("flash_mode") or "dio"),
            "flash_freq": str(raw_settings.get("flash_freq") or "80m"),
            "flash_size": str(raw_settings.get("flash_size") or "8MB"),
        }
        return segments, settings, str(flasher_args)

    # Fallback only if flasher_args.json was not generated
    fallback_spec = [
        (0x0, "bootloader.bin"),
        (0x8000, "partitions.bin"),
        (0x20000, "firmware.bin"),
    ]
    segments = [
        (off, _resolve_flash_file(build_dir, off, name))
        for off, name in fallback_spec
    ]
    settings = {"flash_mode": "dio", "flash_freq": "80m", "flash_size": "8MB"}
    return segments, settings, "fallback ESP32-S3 defaults (0x0/0x8000/0x20000)"


def _run_probe(cmd: list[str]) -> tuple[int, str]:
    try:
        proc = subprocess.run(
            cmd,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            check=False,
        )
        return proc.returncode, proc.stdout
    except OSError:
        return 127, ""


def find_esptool_cmd() -> list[str]:
    """Locate an executable esptool command (CLI, PlatformIO package, or python -m)."""
    candidates: list[list[str]] = []

    for exe in ("esptool", "esptool.py"):
        found = shutil.which(exe)
        if found:
            candidates.append([found])

    pio_home = pathlib.Path(os.environ.get("PLATFORMIO_CORE_DIR", pathlib.Path.home() / ".platformio"))
    penv_pythons = [
        pio_home / "penv" / "bin" / "python",
        pio_home / "penv" / "bin" / "python3",
        pio_home / "penv" / "Scripts" / "python.exe",
    ]
    pio_python = next((str(p) for p in penv_pythons if p.is_file()), sys.executable)

    tool_script = pio_home / "packages" / "tool-esptoolpy" / "esptool.py"
    if tool_script.is_file():
        candidates.append([pio_python, str(tool_script)])
        if pio_python != sys.executable:
            candidates.append([sys.executable, str(tool_script)])

    if pio_python != sys.executable:
        candidates.append([pio_python, "-m", "esptool"])
    candidates.append([sys.executable, "-m", "esptool"])

    for cmd in candidates:
        rc, _ = _run_probe(cmd + ["version"])
        if rc == 0:
            return cmd

    raise RuntimeError(
        "Could not locate a working esptool installation. "
        "Install with `pip install esptool` or run inside a PlatformIO environment."
    )


def detect_merge_syntax(esptool_cmd: list[str]) -> tuple[str, bool]:
    """Detect whether installed esptool uses `merge-bin` (v5) or `merge_bin` (v4)."""
    for subcmd in ("merge-bin", "merge_bin"):
        rc, out = _run_probe(esptool_cmd + [subcmd, "--help"])
        if rc == 0:
            use_hyphen_flags = "--flash-mode" in out
            return subcmd, use_hyphen_flags
    return "merge_bin", False


def validate_merged_binary(path: pathlib.Path) -> tuple[int, str]:
    """Verify merged binary size (> 64 KiB) and ESP32-S3 0xE9 magic at offset 0."""
    if not path.is_file():
        raise RuntimeError(f"Merged binary was not created: {path}")

    size = path.stat().st_size
    if size <= MIN_MERGED_SIZE:
        raise RuntimeError(
            f"Merged binary is unexpectedly small: {size} bytes (expected > {MIN_MERGED_SIZE})"
        )

    with path.open("rb") as f:
        magic = f.read(1)
        if not magic or magic[0] != ESP_BOOTLOADER_MAGIC:
            got = f"0x{magic[0]:02X}" if magic else "EOF"
            raise RuntimeError(
                f"Invalid ESP32-S3 bootloader magic at offset 0x0: got {got}, expected 0xE9"
            )
        f.seek(0)
        digest = hashlib.sha256()
        while True:
            chunk = f.read(65536)
            if not chunk:
                break
            digest.update(chunk)

    return size, digest.hexdigest()


def merge_firmware(
    build_dir: pathlib.Path,
    output_path: pathlib.Path,
    chip: str = "esp32s3",
) -> None:
    segments, settings, source_desc = load_flash_layout(build_dir)
    esptool_cmd = find_esptool_cmd()
    subcmd, use_hyphen_flags = detect_merge_syntax(esptool_cmd)

    flag_mode = "--flash-mode" if use_hyphen_flags else "--flash_mode"
    flag_freq = "--flash-freq" if use_hyphen_flags else "--flash_freq"
    flag_size = "--flash-size" if use_hyphen_flags else "--flash_size"

    output_path.parent.mkdir(parents=True, exist_ok=True)

    cmd = esptool_cmd + [
        "--chip",
        chip,
        subcmd,
        "-o",
        str(output_path),
        flag_mode,
        settings["flash_mode"],
        flag_freq,
        settings["flash_freq"],
        flag_size,
        settings["flash_size"],
    ]
    for offset, seg_path in segments:
        cmd.extend([f"0x{offset:x}", str(seg_path)])

    print(f"[merge_bin] Layout source : {source_desc}")
    print(
        f"[merge_bin] Flash settings: mode={settings['flash_mode']} "
        f"freq={settings['flash_freq']} size={settings['flash_size']}"
    )
    for offset, seg_path in segments:
        print(f"[merge_bin]   0x{offset:06x} -> {seg_path} ({seg_path.stat().st_size} B)")
    print(f"[merge_bin] Running       : {' '.join(cmd)}")

    subprocess.run(cmd, check=True)

    size, sha256 = validate_merged_binary(output_path)
    print(
        f"[merge_bin] OK: {output_path} ({size} bytes, magic=0xE9, sha256={sha256})"
    )


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Create and validate merged ESP32-S3 firmware binary at offset 0x0."
    )
    parser.add_argument(
        "--build-dir",
        type=pathlib.Path,
        default=DEFAULT_BUILD_DIR,
        help="PlatformIO build directory (default: ESP32/firmware/.pio/build/seeed_xiao_esp32s3)",
    )
    parser.add_argument(
        "--output",
        type=pathlib.Path,
        default=None,
        help=f"Output merged .bin path (default: <build-dir>/{DEFAULT_OUTPUT_NAME})",
    )
    parser.add_argument(
        "--chip",
        default="esp32s3",
        help="Target ESP chip for esptool (default: esp32s3)",
    )
    args = parser.parse_args(argv)

    build_dir = args.build_dir.resolve()
    output_path = (args.output if args.output is not None else build_dir / DEFAULT_OUTPUT_NAME).resolve()

    merge_firmware(build_dir=build_dir, output_path=output_path, chip=args.chip)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as exc:
        print(f"[merge_bin] ERROR: {exc}", file=sys.stderr)
        sys.exit(1)
