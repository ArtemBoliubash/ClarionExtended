# Copyright (c) 2026 The Claireon Contributors
# SPDX-License-Identifier: MIT
"""Packs the files a release needs into <out>/ClarionExtended-<version>.zip.

python Scripts/Utilities/package_release.py [--out Saved/Release] [--engine 5.7.0]
"""

import argparse
import json
import pathlib
import subprocess
import zipfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
FOLDERS = ("Source", "Content", "Config", "Resources")
FILES = ("LICENSE", "README.md")
# Tests of the inherited suite and their data need plugins a release does not have
SKIPPED = ("Content/FuzzBaseline/", "Source/Claireon/Tests/")
# Optional plugins that are not part of the engine
THIRD_PARTY = ("Untested", "BlueprintAssist")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", default="Saved/Release")
    parser.add_argument("--engine", help="EngineVersion of the descriptor, for example 5.7.0")
    args = parser.parse_args()

    descriptor = json.loads((ROOT / "ClarionExtended.uplugin").read_text(encoding="utf-8"))
    descriptor["Plugins"] = [p for p in descriptor["Plugins"] if p["Name"] not in THIRD_PARTY]
    if args.engine:
        descriptor["EngineVersion"] = args.engine

    # Only files git knows, so nothing local gets in
    tracked = subprocess.run(["git", "ls-files", *FOLDERS, *FILES], cwd=ROOT, check=True, capture_output=True, text=True).stdout.splitlines()
    files = [f for f in tracked if not f.startswith(SKIPPED) and not f.endswith(".gitkeep")]

    out = ROOT / args.out
    out.mkdir(parents=True, exist_ok=True)
    target = out / f"ClarionExtended-{descriptor['VersionName']}.zip"
    with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED) as archive:
        archive.writestr("ClarionExtended/ClarionExtended.uplugin", json.dumps(descriptor, indent="\t"))
        for name in files:
            archive.write(ROOT / name, f"ClarionExtended/{name}")
    print(f"{target}: {len(files) + 1} files, {target.stat().st_size / 1048576:.1f} MB")


if __name__ == "__main__":
    main()
