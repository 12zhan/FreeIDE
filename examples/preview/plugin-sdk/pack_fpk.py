#!/usr/bin/env python3
"""Pack a generated Lib-PluginKit package directory as a FreeIDE .fpk."""

import argparse
import json
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile


LIMIT = 128 * 1024 * 1024
MODULES = {"plugin.dll", "plugin.so", "plugin.dylib"}
NOTICES = {"LICENSE", "LICENSE.txt", "LICENSE-Lib-PluginKit.txt"}


def package_files(root):
    if root.is_symlink() or not root.is_dir():
        raise ValueError("Choose a generated plugin package directory")
    items = list(root.iterdir())
    names = {item.name for item in items}
    if "plugin.json" not in names or len(names & MODULES) != 1:
        raise ValueError("Expected root plugin.json and exactly one native module")
    for item in items:
        if item.is_symlink():
            raise ValueError(f"Symbolic links are unsupported: {item}")
        if item.name == "resources" and item.is_dir():
            yield from resource_files(item)
        elif item.name in MODULES | NOTICES | {"plugin.json"} and item.is_file():
            yield item
        else:
            raise ValueError(f"Unexpected package entry: {item}")


def resource_files(directory):
    for item in directory.iterdir():
        if item.is_symlink() or getattr(item, "is_junction", lambda: False)():
            raise ValueError(f"Symbolic links and junctions are unsupported: {item}")
        if item.is_dir():
            yield from resource_files(item)
        elif item.is_file():
            yield item
        else:
            raise ValueError(f"Expected a regular resource file: {item}")


def pack(root, output):
    if output.suffix.lower() != ".fpk" or output.resolve().is_relative_to(root.resolve()):
        raise ValueError("Choose an .fpk output outside the package directory")
    files = sorted(package_files(root))
    sizes = [path.stat().st_size for path in files]
    manifest = root / "plugin.json"
    if manifest.stat().st_size > 64 * 1024:
        raise ValueError("plugin.json exceeds 64 KiB")
    if any(path.name in MODULES and path.parent == root and size > 64 * 1024 * 1024
           for path, size in zip(files, sizes)):
        raise ValueError("Native module exceeds 64 MiB")
    if not isinstance(json.loads(manifest.read_text(encoding="utf-8")), dict):
        raise ValueError("plugin.json must contain an object")
    if len(files) > 8192 or max(sizes) > LIMIT or sum(sizes) > 384 * 1024 * 1024:
        raise ValueError("Package exceeds .fpk size or file count limits")
    with output.open("xb") as destination:
        try:
            with ZipFile(destination, "w", compression=ZIP_DEFLATED, allowZip64=False) as archive:
                for path in files:
                    archive.write(path, path.relative_to(root).as_posix())
            if destination.tell() > LIMIT:
                raise ValueError("Compressed package exceeds 128 MiB")
        except BaseException:
            destination.close()
            output.unlink()
            raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package_dir", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        pack(args.package_dir, args.output)
    except (ValueError, OSError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
