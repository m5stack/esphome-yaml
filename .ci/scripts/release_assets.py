#!/usr/bin/env python3
"""Gather per-config build artifacts into one flat release directory.

Each downloaded artifact directory holds a build.json written by
firmware_ci.py collect; file names there are already final release names.
"""

from __future__ import annotations

import argparse
import json
import shutil
from datetime import datetime, timezone
from pathlib import Path

REQUIRED_KINDS = ("factory", "ota", "elf")


def package(args: argparse.Namespace) -> None:
    input_dir = Path(args.input_dir)
    output_dir = Path(args.output_dir)
    builds = sorted(input_dir.glob("*/build.json"))
    if not builds:
        raise SystemExit(f"No build.json found under {input_dir}")

    if output_dir.exists():
        shutil.rmtree(output_dir)
    output_dir.mkdir(parents=True)

    firmware = []
    names: dict[str, str] = {}
    errors = []
    for build_json in builds:
        meta = json.loads(build_json.read_text(encoding="utf-8"))
        missing = [kind for kind in REQUIRED_KINDS if kind not in meta["files"]]
        if missing:
            errors.append(f"{meta['config']}: missing {', '.join(missing)}")
            continue
        if meta.get("esphome_version") != args.version:
            errors.append(
                f"{meta['config']}: built with ESPHome {meta.get('esphome_version')}, "
                f"expected {args.version}"
            )
        for item in meta["files"].values():
            if item["name"] in names:
                errors.append(f"{item['name']}: produced by {names[item['name']]} and {meta['config']}")
                continue
            names[item["name"]] = meta["config"]
            shutil.copy2(build_json.parent / item["name"], output_dir / item["name"])
        firmware.append(meta)

    if errors:
        raise SystemExit("Release packaging failed:\n  " + "\n  ".join(errors))

    firmware.sort(key=lambda meta: meta["asset"])
    checksums = [
        f"{item['sha256']}  {item['name']}"
        for meta in firmware
        for item in sorted(meta["files"].values(), key=lambda item: item["name"])
    ]
    (output_dir / "SHA256SUMS").write_text("\n".join(checksums) + "\n", encoding="utf-8")

    manifest = {
        "esphome_version": args.version,
        "esphome_image": args.image,
        "source_revision": args.revision,
        "generated_at": datetime.now(timezone.utc).isoformat(timespec="seconds"),
        "firmware": [
            {key: meta.get(key) for key in (
                "asset", "title", "config", "device_name", "chip",
                "project_name", "project_version", "framework", "framework_version",
            )} | {"files": meta["files"]}
            for meta in firmware
        ],
    }
    (output_dir / "release-manifest.json").write_text(
        json.dumps(manifest, indent=2) + "\n", encoding="utf-8"
    )

    notes = [
        f"Automated draft firmware build for ESPHome {args.version}.",
        "",
        f"Source commit: {args.commit_url}" if args.commit_url else "",
        "",
        "| Device | Chip | Project version | Config | Files |",
        "| --- | --- | --- | --- | --- |",
    ]
    for meta in firmware:
        notes.append(
            f"| {meta['title']} | {meta.get('chip') or ''} | {meta.get('project_version') or ''} "
            f"| `{meta['config']}` | `{meta['asset']}.*` |"
        )
    notes += [
        "",
        "`*.factory.bin` flashes a blank device at offset 0x0; `*.ota.bin` is for OTA updates.",
        "`*.elf.xz` holds the debug symbols of the same build. To decode a crash backtrace:",
        "",
        "```sh",
        "xz -dk <asset>.elf.xz",
        "xtensa-esp32s3-elf-addr2line -pfiaC -e <asset>.elf 0x42001234 0x4037abcd",
        "```",
        "",
        "Use the `riscv32-esp-elf-` toolchain for RISC-V chips (ESP32-C3/C6/H2/P4).",
    ]
    (output_dir.parent / "release-notes.md").write_text("\n".join(notes) + "\n", encoding="utf-8")

    if args.github_output:
        with Path(args.github_output).open("a", encoding="utf-8") as output:
            output.write(f"firmware_count={len(firmware)}\n")
            output.write(f"notes_file={output_dir.parent / 'release-notes.md'}\n")

    print(f"Prepared ESPHome {args.version} release: {len(firmware)} firmware")
    for name in sorted(names):
        print(f"  {name}")


def parser() -> argparse.ArgumentParser:
    result = argparse.ArgumentParser()
    result.add_argument("--input-dir", required=True)
    result.add_argument("--output-dir", required=True)
    result.add_argument("--version", required=True)
    result.add_argument("--image", default="")
    result.add_argument("--revision", default="")
    result.add_argument("--commit-url", default="")
    result.add_argument("--github-output", default="")
    return result


def main() -> None:
    package(parser().parse_args())


if __name__ == "__main__":
    main()
