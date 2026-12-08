"""Package FreeIDE desktop artifacts (portable archives, installers, deb, rpm, AppImage)."""

import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import tarfile
import zipfile


REPO_ROOT = Path(__file__).resolve().parents[2]
PREVIEW_DIR = REPO_ROOT / "examples" / "preview"
PREVIEW_CMAKE = PREVIEW_DIR / "CMakeLists.txt"

PLATFORMS = ("linux-x86_64", "windows-x86_64", "macos-arm64")


def read_app_version():
    text = PREVIEW_CMAKE.read_text(encoding="utf-8")
    match = re.search(r"project\(\s*FreeIDE\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)\b", text)
    if not match:
        raise RuntimeError(f"Could not find FreeIDE VERSION in {PREVIEW_CMAKE}")
    return match.group(1)


def require_file(path):
    if not path.is_file() or path.stat().st_size == 0:
        raise RuntimeError(f"Missing or empty file: {path}")
    return path


def find_single(directory, pattern):
    matches = sorted(directory.rglob(pattern))
    files = [path for path in matches if path.is_file()]
    if len(files) != 1:
        raise RuntimeError(f"Expected 1 file matching {pattern} in {directory}, found {files}")
    return require_file(files[0])


def run_huxerui_package(platform, extra_args=()):
    cmd = ["huxerui", "package", platform, "--config", "release", *extra_args]
    print(f"+ {' '.join(cmd)} (cwd={PREVIEW_DIR})", flush=True)
    subprocess.run(cmd, cwd=PREVIEW_DIR, check=True)


def copy_legal_files(destination_dir):
    for name in ("LICENSE", "THIRD_PARTY_NOTICES"):
        src = require_file(REPO_ROOT / name)
        shutil.copy2(src, destination_dir / name)


def create_tar_xz(source_dir, archive_path, arc_prefix):
    archive_path.parent.mkdir(parents=True, exist_ok=True)
    with tarfile.open(archive_path, "w:xz") as tar:
        tar.add(source_dir, arcname=arc_prefix)
    require_file(archive_path)


def create_zip(source_dir, archive_path, arc_prefix):
    archive_path.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(archive_path, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as zf:
        for path in sorted(source_dir.rglob("*")):
            rel = path.relative_to(source_dir)
            arcname = str(Path(arc_prefix) / rel)
            if path.is_dir():
                continue
            zf.write(path, arcname)
    require_file(archive_path)


def package_linux(dist_dir, version):
    linux_dist = PREVIEW_DIR / "dist" / "linux"

    # 1. AppImage
    run_huxerui_package("linux", ["-f", "appimage"])
    appimage = find_single(linux_dist, "*.AppImage")
    target_appimage = dist_dir / f"FreeIDE-{version}-linux-x86_64.AppImage"
    shutil.copy2(appimage, target_appimage)
    target_appimage.chmod(target_appimage.stat().st_mode | 0o111)

    # Portable tar.xz from the staged AppDir produced during AppImage packaging
    appdir_candidates = [
        PREVIEW_DIR / ".huxerui" / "package" / "linux" / "release" / "staging",
        PREVIEW_DIR / ".huxerui" / "package" / "linux" / "release" / "AppDir",
    ]
    staging = next((d for d in appdir_candidates if d.is_dir() and (d / "usr" / "bin" / "FreeIDE").is_file()), None)
    if staging is None:
        # Fallback: extract the AppImage we just built so the portable archive is guaranteed self-contained
        import tempfile
        with tempfile.TemporaryDirectory(prefix="freeide-portable-") as tmp:
            subprocess.run([str(target_appimage), "--appimage-extract"], cwd=tmp, check=True)
            extracted = Path(tmp) / "squashfs-root"
            require_file(extracted / "usr" / "bin" / "FreeIDE")
            copy_legal_files(extracted)
            create_tar_xz(extracted, dist_dir / f"FreeIDE-{version}-linux-x86_64.tar.xz", f"FreeIDE-{version}-linux-x86_64")
    else:
        copy_legal_files(staging)
        create_tar_xz(staging, dist_dir / f"FreeIDE-{version}-linux-x86_64.tar.xz", f"FreeIDE-{version}-linux-x86_64")

    # 2. deb
    run_huxerui_package("linux", ["-f", "deb"])
    deb = find_single(linux_dist, "*.deb")
    shutil.copy2(deb, dist_dir / f"FreeIDE-{version}-linux-amd64.deb")

    # 3. rpm
    run_huxerui_package("linux", ["-f", "rpm"])
    rpm = find_single(linux_dist, "*.rpm")
    shutil.copy2(rpm, dist_dir / f"FreeIDE-{version}-linux-x86_64.rpm")


def package_windows(dist_dir, version):
    win_dist = PREVIEW_DIR / "dist" / "windows"
    run_huxerui_package("windows")

    # 1. Windows EXE installer (WiX Burn Setup)
    setup_exe = find_single(win_dist, "*.exe")
    shutil.copy2(setup_exe, dist_dir / f"FreeIDE-{version}-windows-x86_64-setup.exe")

    # 2. Windows portable ZIP
    staging = PREVIEW_DIR / ".huxerui" / "package" / "windows" / "release" / "staging"
    if not (staging / "FreeIDE.exe").is_file():
        raise RuntimeError(f"Expected staged Windows portable directory at {staging}")
    copy_legal_files(staging)
    create_zip(staging, dist_dir / f"FreeIDE-{version}-windows-x86_64.zip", f"FreeIDE-{version}-windows-x86_64")


def package_macos(dist_dir, version):
    mac_dist = PREVIEW_DIR / "dist" / "macos"
    run_huxerui_package("macos")

    # 1. macOS DMG
    dmg = find_single(mac_dist, "*.dmg")
    shutil.copy2(dmg, dist_dir / f"FreeIDE-{version}-macos-arm64.dmg")

    # 2. macOS portable tar.xz (.app bundle)
    staging = PREVIEW_DIR / ".huxerui" / "package" / "macos" / "release" / "staging"
    app_bundle = staging / "FreeIDE.app"
    if not app_bundle.is_dir():
        raise RuntimeError(f"Expected staged FreeIDE.app at {app_bundle}")
    import tempfile
    with tempfile.TemporaryDirectory(prefix="freeide-macos-tar-") as tmp:
        bundle_root = Path(tmp) / f"FreeIDE-{version}-macos-arm64"
        bundle_root.mkdir(parents=True)
        shutil.copytree(app_bundle, bundle_root / "FreeIDE.app", symlinks=True)
        copy_legal_files(bundle_root)
        create_tar_xz(bundle_root, dist_dir / f"FreeIDE-{version}-macos-arm64.tar.xz", f"FreeIDE-{version}-macos-arm64")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("platform", choices=PLATFORMS)
    parser.add_argument("--dist", default=str(REPO_ROOT / "dist"))
    args = parser.parse_args()

    version = read_app_version()
    dist_dir = Path(args.dist)
    dist_dir.mkdir(parents=True, exist_ok=True)

    if args.platform == "linux-x86_64":
        package_linux(dist_dir, version)
    elif args.platform == "windows-x86_64":
        package_windows(dist_dir, version)
    elif args.platform == "macos-arm64":
        package_macos(dist_dir, version)

    print("Packaged artifacts:")
    for path in sorted(dist_dir.iterdir()):
        if path.is_file():
            digest = hashlib.file_digest(path.open("rb"), "sha256").hexdigest()
            print(f"  {path.name} ({path.stat().st_size} bytes, sha256={digest[:12]}...)")


if __name__ == "__main__":
    main()
