#!/usr/bin/env python3
"""Install a non-overwriting, relative C6 reference link in an existing S3 repo."""

import argparse
import os
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("s3_root", type=Path)
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()
    source = Path(__file__).resolve().parents[1] / "coop_handoff"
    root = args.s3_root.expanduser().resolve()
    if not root.is_dir():
        parser.error("S3 project directory must already exist")
    c6_root = source.parents[1]
    if root == c6_root or c6_root in root.parents:
        parser.error("destination must be outside the C6 repository")
    for name in ("README.md", "PLAN.md", "S3_GUIDE.md", "C6_FIRMWARE", "C6_APPS", "C6_DOCS"):
        if not (source / name).exists():
            parser.error(f"missing or broken handoff entry: {name}")
    link = root / "c6-coop-reference"
    if link.is_symlink() and link.resolve() == source.resolve():
        print(f"OK: {link} -> {os.readlink(link)}")
        return
    if os.path.lexists(link):
        parser.error(f"refusing to overwrite existing entry: {link}")
    target = os.path.relpath(source, root)
    if args.dry_run:
        print(f"WOULD CREATE: {link} -> {target}")
        return
    link.symlink_to(target, target_is_directory=True)
    print(f"CREATED: {link} -> {target}")


if __name__ == "__main__":
    main()
