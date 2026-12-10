#!/usr/bin/env python3
"""Pack generated PluginKit directories; combine OUTPUT.fpk PACKAGE_DIR... for schema 2."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import sys
from zipfile import ZIP_DEFLATED, ZipFile


LIMIT = 128 * 1024 * 1024
UNPACKED_LIMIT = 384 * 1024 * 1024
MODULE_LIMIT = 64 * 1024 * 1024
MANIFEST_LIMIT = 64 * 1024
ENTRY_LIMIT = 8192
MODULES = {"plugin.dll", "plugin.so", "plugin.dylib"}
NOTICES = {"LICENSE", "LICENSE.txt", "LICENSE-Lib-PluginKit.txt"}
# _hpk_package_target in PluginKit.cmake, pinned e33d3c2605a36565aea6474e2133b129ef48c77b.
TARGET_MODULES = {
    "windows-x86_64-msvc": "plugin.dll",
    "linux-x86_64-gnu": "plugin.so",
    "linux-aarch64-gnu": "plugin.so",
    "macos-x86_64": "plugin.dylib",
    "macos-arm64": "plugin.dylib",
    "android-arm64-v8a": "plugin.so",
    "android-x86_64": "plugin.so",
}
COMMON_KEYS = {"id", "version", "execution_modes", "extensions"}
ID = re.compile(r"[a-z0-9][a-z0-9_.-]{0,127}\Z")


def safe_path(name):
    """Use portable ZIP paths, including Windows device and alias restrictions."""
    try:
        length = len(name.encode("utf-8"))
    except (AttributeError, UnicodeError) as error:
        raise ValueError("Unsafe package path") from error
    if not name or length > 480 or any(c in name for c in '\\:<>"|?*') or any(
            ord(c) < 32 or ord(c) == 127 for c in name):
        raise ValueError(f"Unsafe package path: {name!r}")
    parts = name.split("/")
    if len(parts) > 24:
        raise ValueError("Package path exceeds 24 components")
    for part in parts:
        stem = part.split(".", 1)[0].rstrip(" ").lower()
        device = stem in {"con", "prn", "aux", "nul", "conin$", "conout$", "clock$"} or (
            stem[:3] in {"com", "lpt"} and stem[3:] in "0123456789¹²³" and len(stem[3:]) == 1)
        if not part or len(part.encode("utf-8")) > 255 or part.endswith((".", " ")) or device:
            raise ValueError(f"Unsafe package path component: {name!r}")
    return parts


def no_links(path):
    """lstat catches symlinks and every Windows reparse point (also pre-3.12 junctions)."""
    status = path.lstat()
    if stat.S_ISLNK(status.st_mode) or getattr(status, "st_file_attributes", 0) & 0x400:
        raise ValueError(f"Symbolic links and junctions are unsupported: {path}")
    return status


def checked_root(root):
    root = Path(root).absolute()
    # Check lexical ancestors before normalization so link/../dir cannot conceal a link.
    for path in reversed((root, *root.parents)):
        no_links(path)
    root = Path(os.path.abspath(root))
    if not root.is_dir():
        raise ValueError("Choose a generated plugin package directory")
    return root


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"Duplicate JSON key: {key}")
        result[key] = value
    return result


def json_depth(value, depth=0):
    if depth > 16:
        raise ValueError("plugin.json exceeds the JSON nesting limit (16)")
    if isinstance(value, dict):
        for child in value.values():
            json_depth(child, depth + 1)
    elif isinstance(value, list):
        for child in value:
            json_depth(child, depth + 1)


def json_bytes(value):
    return (json.dumps(value, ensure_ascii=False, allow_nan=False, indent=2) + "\n").encode("utf-8")


def read_manifest(path):
    if not 0 < path.stat().st_size <= MANIFEST_LIMIT:
        raise ValueError("plugin.json must be nonempty and at most 64 KiB")
    try:
        def invalid_constant(value):
            raise ValueError(f"Invalid JSON constant: {value}")
        manifest = json.loads(path.read_text(encoding="utf-8"), object_pairs_hook=unique_object,
                              parse_constant=invalid_constant)
        json_depth(manifest)
        # Reject escaped unpaired surrogates and floating point overflow as well.
        json_bytes(manifest)
    except (UnicodeError, RecursionError) as error:
        raise ValueError("plugin.json must contain bounded, valid UTF-8 JSON") from error
    return manifest


def validate_manifest(manifest):
    if not isinstance(manifest, dict):
        raise ValueError("plugin.json must contain an object")
    schema = manifest.get("schema_version")
    if type(schema) is not int or schema not in (1, 2):
        raise ValueError("schema_version must be integer 1 or 2")
    required = COMMON_KEYS | {"schema_version"} | ({"target", "cpp_abi"} if schema == 1 else {"artifacts"})
    if not required <= manifest.keys() or manifest.keys() - required - {"settings"}:
        raise ValueError(f"Unexpected or missing schema {schema} root keys")
    for field in ("id", "version"):
        if not isinstance(manifest[field], str) or not ID.fullmatch(manifest[field]):
            raise ValueError(f"Invalid plugin {field}")
    modes = manifest["execution_modes"]
    if (not isinstance(modes, list) or not 1 <= len(modes) <= 2 or
            any(not isinstance(mode, str) or mode not in {"in_process", "worker_process"} for mode in modes) or
            len(set(modes)) != len(modes)):
        raise ValueError("Invalid execution_modes")
    extensions = manifest["extensions"]
    if not isinstance(extensions, list) or not 1 <= len(extensions) <= 256:
        raise ValueError("Invalid extensions list")
    for extension in extensions:
        if (not isinstance(extension, dict) or "point" not in extension or
                extension.keys() - {"point", "metadata"} or not isinstance(extension["point"], str) or
                not ID.fullmatch(extension["point"]) or
                ("metadata" in extension and not isinstance(extension["metadata"], dict))):
            raise ValueError("Extensions require a point and optional metadata object")
    if "settings" in manifest and not isinstance(manifest["settings"], list):
        raise ValueError("settings must be an array of PluginKit declarations")
    if schema == 1:
        target = manifest["target"]
        artifacts = [{"target": target, "cpp_abi": manifest["cpp_abi"],
                      "module": TARGET_MODULES.get(target) if isinstance(target, str) else None}]
    else:
        artifacts = manifest["artifacts"]
    if not isinstance(artifacts, list) or not 1 <= len(artifacts) <= 64:
        raise ValueError("artifacts must contain 1 through 64 entries")
    identities, paths = set(), set()
    for artifact in artifacts:
        if not isinstance(artifact, dict) or set(artifact) != {"target", "cpp_abi", "module"}:
            raise ValueError("Each artifact requires exactly target, cpp_abi, and module")
        target, abi, module = (artifact[key] for key in ("target", "cpp_abi", "module"))
        if not isinstance(target, str) or target not in TARGET_MODULES:
            raise ValueError(f"Unknown PluginKit target: {target!r}")
        if not isinstance(abi, str) or not 1 <= len(abi) <= 256 or any(not 32 <= ord(c) <= 126 for c in abi):
            raise ValueError("cpp_abi must be nonempty printable ASCII, at most 256 bytes")
        if not isinstance(module, str):
            raise ValueError("Artifact module must be a path string")
        parts = safe_path(module)
        if parts[-1] != TARGET_MODULES[target] or (schema == 2 and (len(parts) < 3 or parts[0] != "modules")):
            raise ValueError(f"Module path does not match target {target}: {module}")
        if (target, abi) in identities or module.casefold() in paths:
            raise ValueError("Duplicate artifact target/cpp_abi or module path")
        identities.add((target, abi))
        paths.add(module.casefold())
    return artifacts


def inspect_package(root):
    root = checked_root(root)
    manifest_path = root / "plugin.json"
    if not stat.S_ISREG(no_links(manifest_path).st_mode):
        raise ValueError("Expected regular root plugin.json")
    manifest = read_manifest(manifest_path)
    artifacts = validate_manifest(manifest)
    modules = {artifact["module"] for artifact in artifacts}
    allowed_files = modules | NOTICES | {"plugin.json"}
    module_dirs = {"/".join(module.split("/")[:i]) for module in modules for i in range(1, len(module.split("/")))}
    files, directories, portable = {}, set(), {}
    pending = [root]
    while pending:
        directory = pending.pop()
        for item in sorted(directory.iterdir()):
            name = item.relative_to(root).as_posix()
            safe_path(name)
            key = name.casefold()
            if key in portable:
                raise ValueError(f"Duplicate portable package path: {name} and {portable[key]}")
            portable[key] = name
            if len(portable) > ENTRY_LIMIT:
                raise ValueError("Package exceeds 8192 files and directories")
            status = no_links(item)
            resource = name == "resources" or name.startswith("resources/")
            if stat.S_ISDIR(status.st_mode):
                if not resource and name not in module_dirs:
                    raise ValueError(f"Unexpected package directory: {name}")
                directories.add(name)
                pending.append(item)
            elif stat.S_ISREG(status.st_mode):
                if name not in allowed_files and not name.startswith("resources/"):
                    raise ValueError(f"Unexpected package entry: {name}")
                if status.st_size > (MODULE_LIMIT if name in modules else LIMIT):
                    raise ValueError(f"File exceeds {'64' if name in modules else '128'} MiB: {name}")
                if name in modules and status.st_size == 0:
                    raise ValueError(f"Native module is empty: {name}")
                files[name] = item
            else:
                raise ValueError(f"Expected a regular file or directory: {name}")
    if not modules <= files.keys():
        raise ValueError("Missing declared native module")
    check_limits(files, directories)
    return root, manifest, artifacts, files, directories


def check_limits(files, directories):
    sizes = [len(value) if isinstance(value, bytes) else value.stat().st_size for value in files.values()]
    if len(files) + len(directories) > ENTRY_LIMIT or sum(sizes) > UNPACKED_LIMIT or max(sizes, default=0) > LIMIT:
        raise ValueError("Package exceeds .fpk size or entry count limits")
    manifest = files["plugin.json"]
    if (len(manifest) if isinstance(manifest, bytes) else manifest.stat().st_size) > MANIFEST_LIMIT:
        raise ValueError("plugin.json exceeds 64 KiB")


def write_archive(output, roots, files, directories):
    output = Path(output).absolute()
    if output.suffix.lower() != ".fpk" or any(output.resolve().is_relative_to(root.resolve()) for root in roots):
        raise ValueError("Choose an .fpk output outside every package directory")
    for parent in reversed((output.parent, *output.parent.parents)):
        no_links(parent)
    check_limits(files, directories)
    with output.open("xb") as destination:
        try:
            with ZipFile(destination, "w", compression=ZIP_DEFLATED, allowZip64=False) as archive:
                for name in sorted(directories):
                    archive.writestr(name + "/", b"", compress_type=0)
                for name, source in sorted(files.items()):
                    if isinstance(source, bytes):
                        archive.writestr(name, source)
                    else:
                        no_links(source)
                        archive.write(source, name)
                    if destination.tell() > LIMIT:
                        raise ValueError("Compressed package exceeds 128 MiB")
            if destination.tell() > LIMIT:
                raise ValueError("Compressed package exceeds 128 MiB")
        except BaseException:
            destination.close()
            # output is the checked, exclusively created absolute destination above.
            output.unlink()
            raise


def package_files(root):
    """Return validated files, retained for callers of the original packer."""
    yield from inspect_package(root)[3].values()


def pack(root, output):
    """Pack a schema 1 or schema 2 package directory without changing its manifest."""
    root, _, _, files, directories = inspect_package(root)
    write_archive(output, [root], files, directories)


def shared_tree(files, directories):
    """Hash exact file bytes and preserve spelling, types, and empty directories."""
    shared_files = {name: path for name, path in files.items() if name in NOTICES or name.startswith("resources/")}
    hashes = {}
    for name, path in shared_files.items():
        digest = hashlib.sha256()
        with path.open("rb") as stream:
            for chunk in iter(lambda: stream.read(128 * 1024), b""):
                digest.update(chunk)
        hashes[name] = (path.stat().st_size, digest.digest())
    shared_dirs = {name for name in directories if name == "resources" or name.startswith("resources/")}
    return shared_files, shared_dirs, hashes


def combine(output, package_dirs):
    """Combine generated directories with equal common metadata and shared content."""
    if len(package_dirs) < 2:
        raise ValueError("combine requires at least two generated package directories")
    roots, artifacts, files, directories = [], [], {}, set()
    common = shared_signature = None
    for package_dir in package_dirs:
        root, manifest, entries, package_files_, package_dirs_ = inspect_package(package_dir)
        roots.append(root)
        metadata = {key: value for key, value in manifest.items() if key in COMMON_KEYS | {"settings"}}
        # Serialized JSON distinguishes true from 1; object key order is insignificant.
        signature = json.dumps(metadata, sort_keys=True, ensure_ascii=False, allow_nan=False)
        shared_files, shared_dirs, hashes = shared_tree(package_files_, package_dirs_)
        if common is None:
            common = signature
            merged = metadata
            shared_signature = (shared_dirs, hashes)
            files.update(shared_files)
            directories.update(shared_dirs)
        elif signature != common:
            raise ValueError(f"Common plugin metadata differs in {root}")
        elif (shared_dirs, hashes) != shared_signature:
            raise ValueError(f"Shared resources or license notices differ in {root}; use identical trees and bytes")
        for entry in entries:
            index = len(artifacts) + 1
            name = f"modules/{entry['target']}/artifact{index}/{TARGET_MODULES[entry['target']]}"
            artifacts.append({"target": entry["target"], "cpp_abi": entry["cpp_abi"], "module": name})
            files[name] = package_files_[entry["module"]]
            directories.update({"modules", f"modules/{entry['target']}", f"modules/{entry['target']}/artifact{index}"})
    merged = {"schema_version": 2, **merged, "artifacts": artifacts}
    validate_manifest(merged)
    files["plugin.json"] = json_bytes(merged)
    write_archive(output, roots, files, directories)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    if len(sys.argv) > 1 and sys.argv[1] == "combine":
        parser.add_argument("command", choices=["combine"])
        parser.add_argument("output", type=Path)
        parser.add_argument("package_dirs", type=Path, nargs="+")
    else:
        parser.add_argument("package_dir", type=Path)
        parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        if hasattr(args, "command"):
            combine(args.output, args.package_dirs)
        else:
            pack(args.package_dir, args.output)
    except (ValueError, OSError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
