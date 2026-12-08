#!/usr/bin/env python3
"""Batch-rename firmware artifacts and create release metadata."""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import shutil
from datetime import datetime, timezone
from pathlib import Path

FIRMWARE_SUFFIXES = (".factory.bin", ".ota.bin")


def release_version(requirements: Path) -> str:
    versions = []
    for raw_line in requirements.read_text(encoding="utf-8").splitlines():
        line = raw_line.split("#", 1)[0].strip()
        if line.startswith("esphome=="):
            versions.append(line.removeprefix("esphome=="))
    if len(versions) != 1:
        raise SystemExit(
            f"Expected exactly one exact ESPHome pin in {requirements}, found {versions}"
        )
    version = versions[0]
    if not re.fullmatch(r"[0-9A-Za-z][0-9A-Za-z._+-]*", version):
        raise SystemExit(f"Invalid ESPHome version: {version!r}")
    return version


def firmware_suffix(name: str) -> str | None:
    return next((suffix for suffix in FIRMWARE_SUFFIXES if name.endswith(suffix)), None)


def release_name(source: Path) -> str:
    suffix = firmware_suffix(source.name)
    if suffix is None:
        raise SystemExit(f"Unsupported firmware filename: {source}")

    stem = source.name[: -len(suffix)]
    marker = "-firmware"
    if not stem.endswith(marker):
        raise SystemExit(f"Firmware artifact is missing the {marker!r} marker: {source}")

    device = stem[: -len(marker)]
    if not device or not re.fullmatch(r"[0-9A-Za-z][0-9A-Za-z._-]*", device):
        raise SystemExit(f"Invalid release asset name derived from: {source}")

    return f"{device}{suffix}"


def source_metadata(source: Path) -> dict:
    metadata_path = source.parent / "build.json"
    if not metadata_path.is_file():
        return {}
    try:
        return json.loads(metadata_path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return {}


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as firmware:
        for chunk in iter(lambda: firmware.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def package(args: argparse.Namespace) -> None:
    input_dir = Path(args.input_dir)
    output_dir = Path(args.output_dir)
    if not input_dir.is_dir():
        raise SystemExit(f"Firmware artifact directory does not exist: {input_dir}")

    sources = sorted(
        path
        for path in input_dir.rglob("*")
        if path.is_file() and firmware_suffix(path.name) is not None
    )
    if not sources:
        raise SystemExit(f"No .factory.bin or .ota.bin files found under {input_dir}")

    if output_dir.exists():
        shutil.rmtree(output_dir)
    output_dir.mkdir(parents=True)

    outputs: dict[str, Path] = {}
    groups: dict[str, set[str]] = {}
    assets = []
    for source in sources:
        name = release_name(source)
        if name in outputs:
            raise SystemExit(f"Duplicate release asset {name}: {outputs[name]} and {source}")

        destination = output_dir / name
        shutil.copy2(source, destination)
        outputs[name] = source
        suffix = firmware_suffix(name)
        assert suffix is not None
        groups.setdefault(name[: -len(suffix)], set()).add(suffix)
        assets.append(
            {
                "name": name,
                "size": destination.stat().st_size,
                "sha256": sha256(destination),
                "config": source_metadata(source).get("config"),
            }
        )

    invalid_groups = {
        group: sorted(suffixes)
        for group, suffixes in groups.items()
        if suffixes != set(FIRMWARE_SUFFIXES)
    }
    if invalid_groups:
        raise SystemExit(f"Incomplete firmware asset groups: {invalid_groups}")

    checksum_lines = [f"{asset['sha256']}  {asset['name']}" for asset in assets]
    (output_dir / "SHA256SUMS").write_text(
        "\n".join(checksum_lines) + "\n", encoding="utf-8"
    )

    version = release_version(Path(args.requirements))
    manifest = {
        "esphome_version": version,
        "release_title": f"ESPHome {version} Draft",
        "source_revision": args.revision,
        "generated_at": datetime.now(timezone.utc).isoformat(),
        "firmware_count": len(groups),
        "asset_count": len(assets),
        "assets": assets,
    }
    (output_dir / "release-manifest.json").write_text(
        json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8"
    )

    if args.github_output:
        with Path(args.github_output).open("a", encoding="utf-8") as output:
            output.write(f"version={version}\n")
            output.write(f"firmware_count={len(groups)}\n")
            output.write(f"asset_count={len(assets)}\n")

    print(
        f"Prepared ESPHome {version} release assets: "
        f"{len(groups)} firmware pairs, {len(assets)} binaries"
    )
    for asset in assets:
        print(f"  {asset['name']} ({asset['size']} bytes)")


def parser() -> argparse.ArgumentParser:
    result = argparse.ArgumentParser()
    result.add_argument("--requirements", required=True)
    result.add_argument("--input-dir", required=True)
    result.add_argument("--output-dir", required=True)
    result.add_argument("--revision", default="")
    result.add_argument("--github-output", default="")
    return result


def main() -> None:
    package(parser().parse_args())


if __name__ == "__main__":
    main()
