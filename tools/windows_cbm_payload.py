#!/usr/bin/env python3
"""Stage and verify the release CBM-MFT Windows asset set."""
import argparse
import hashlib
import json
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def inventory():
    manifest = json.loads((ROOT/'installer/windows-cbm-payload.json').read_text(encoding="utf-8"))
    if manifest["schema"] != 1:
        raise ValueError("Unsupported Windows CBM payload manifest")
    return manifest["files"]


def verify(name, content, expected):
    if (len(content) != expected["bytes"] or
            hashlib.sha256(content).hexdigest() != expected["sha256"]):
        raise ValueError(f"CBM payload mismatch: {name}")


def read_mac_archive(source, files):
    payload = {}
    with zipfile.ZipFile(source) as archive:
        for name,expected in files.items():
            matches = [entry for entry in archive.infolist()
                       if entry.filename.endswith('/Contents/Resources/'+name)]
            if len(matches) != 1 or matches[0].file_size != expected["bytes"]:
                raise ValueError(f"Missing, duplicate or wrong-sized CBM archive asset: {name}")
            payload[name] = archive.read(matches[0])
    return payload


def stage(source, destination, from_mac_zip=False):
    files = inventory()
    payload = (read_mac_archive(source,files) if from_mac_zip else
               {name:(source/name).read_bytes() for name in files})
    for name, data in payload.items():
        verify(name, data, files[name])
        current = destination/name
        if current.exists() or current.is_symlink():
            verify(name, current.read_bytes(), files[name])
    for name, data in payload.items():
        current = destination/name
        if not current.exists():
            current.parent.mkdir(parents=True, exist_ok=True)
            with current.open("xb") as file:
                file.write(data)
        verify(name, current.read_bytes(), files[name])


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("inputs", type=Path, help="directory with the pinned CBM-MFT and licenses files")
    cli.add_argument("stage", type=Path, help="this Windows build's staging directory")
    cli.add_argument("--from-mac-zip", action="store_true", help="initialize the kit from a verified macOS release package")
    args = cli.parse_args()
    stage(args.inputs,args.stage,args.from_mac_zip)
    print(f"WINDOWS_CBM_STAGE_PASS {len(inventory())}")
