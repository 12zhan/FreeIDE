"""Exercise the packaged Windows CLI with a locally built example on a fresh CI runner."""

import json
import shutil
from pathlib import Path
import subprocess
import sys
import tempfile

from package_desktop import REPO_ROOT, read_app_version, require_file
from package_plugin_sdk import TARGETS, find_host_build


PLATFORM = "windows-x86_64"
EXAMPLE = "freeide.example.side-panel"
BROWSE_URL = "https://github.com/Free-IDE"


def command(executable, *args, expected_code=0, language="en"):
    run = subprocess.run(
        [str(executable), "--lang", language, *args], cwd=executable.parent,
        stdin=subprocess.DEVNULL, capture_output=True, encoding="utf-8", timeout=90,
    )
    if run.returncode != expected_code:
        raise RuntimeError(f"{args!r} exited {run.returncode}, expected {expected_code}: {run.stderr.strip()}")
    return run.stdout


def build_fixtures(directory):
    host_build, cache = find_host_build(REPO_ROOT, PLATFORM, read_app_version())
    _, config = TARGETS[PLATFORM]
    cmake = cache["CMAKE_COMMAND"]
    subprocess.run([cmake, "--build", str(host_build), "--config", config, "--target", "FreeIDE-plugin-sdk"], check=True)

    sdk = host_build / "plugin-sdk" / "FreeIDE" / config
    build = directory / "plugin-build"
    example = REPO_ROOT / "plugins/side_panel"
    subprocess.run([
        cmake, "-S", str(example), "-B", str(build), "-G", cache["CMAKE_GENERATOR"],
        f"-DCMAKE_BUILD_TYPE={config}", f"-DHuxerUI_DIR={cache['HuxerUI_DIR']}", f"-DFREEIDE_PLUGIN_SDK={sdk}",
        *[f"-D{key}={cache[key]}" for key in (
            "CMAKE_CXX_COMPILER", "CMAKE_GENERATOR_PLATFORM", "CMAKE_GENERATOR_TOOLSET", "CMAKE_MAKE_PROGRAM",
            "CMAKE_TOOLCHAIN_FILE",
        ) if cache.get(key)],
    ], check=True)
    subprocess.run([cmake, "--build", str(build), "--config", config, "--target", "freeide-side-panel-package"], check=True)

    package = build / "packages/freeide-side-panel" / config
    packer = REPO_ROOT / "plugin-sdk/pack_fpk.py"
    manifest_path = require_file(package / "plugin.json")
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    assert manifest["id"] == EXAMPLE
    version = manifest["version"]
    legacy = directory / "legacy.fpk"
    manifest_path.write_text(json.dumps(dict(manifest, id=EXAMPLE + ".legacy")) + "\n", encoding="utf-8")
    subprocess.run([sys.executable, str(packer), str(package), str(legacy)], check=True)
    manifest_path.write_text(json.dumps(manifest) + "\n", encoding="utf-8")

    # A non-host variant must never be selected or loaded on Windows.
    foreign = directory / "foreign-package"
    shutil.copytree(package, foreign)
    foreign_manifest = dict(manifest, target="android-arm64-v8a", cpp_abi="foreign-test-abi")
    (foreign / "plugin.json").write_text(json.dumps(foreign_manifest) + "\n", encoding="utf-8")
    (foreign / "plugin.dll").unlink()
    (foreign / "plugin.so").write_bytes(b"foreign module must not be loaded")
    no_match = directory / "foreign-only.fpk"
    subprocess.run([sys.executable, str(packer), str(foreign), str(no_match)], check=True)

    initial = directory / "侧面板.FPK"
    subprocess.run([sys.executable, str(packer), "combine", str(initial), str(package), str(foreign)], check=True)

    # The example's binary exports extension factories. Its version is manifest metadata.
    major, minor, patch = map(int, version.split("."))
    update_version = f"{major}.{minor}.{patch + 1}"
    manifest["version"] = update_version
    manifest_path.write_text(json.dumps(manifest, ensure_ascii=False) + "\n", encoding="utf-8")
    foreign_manifest["version"] = update_version
    (foreign / "plugin.json").write_text(json.dumps(foreign_manifest) + "\n", encoding="utf-8")
    update = directory / "侧面板 update.fpk"
    subprocess.run([sys.executable, str(packer), "combine", str(update), str(package), str(foreign)], check=True)
    return str(initial), version, str(update), update_version, str(legacy), str(no_match)


def main():
    staging = REPO_ROOT / ".huxerui/package/windows/release/staging"
    executable = require_file(staging / "FreeIDE.exe")
    assert "用法" in command(executable, "help", language="zh")
    for guide in ("help", "agent"):
        help_text = command(executable, guide)
        assert "plugin list" in help_text and "plugin browse" in help_text
        assert "plugin install <file.fpk> --yes" in help_text and "plugin update <file.fpk> --yes" in help_text
        assert "plugin search" not in help_text
    assert command(executable, "plugin", "browse").strip() == BROWSE_URL
    command(executable, "plugin", "search", EXAMPLE, expected_code=2)
    for action in ("install", "update"):
        command(executable, "plugin", action, EXAMPLE, "--yes", expected_code=2)
        command(executable, "plugin", action, f"{BROWSE_URL}/remote.fpk", "--yes", expected_code=2)

    with tempfile.TemporaryDirectory() as directory:
        directory = Path(directory)
        initial, version, update, update_version, legacy, no_match = build_fixtures(directory)
        assert EXAMPLE not in command(executable, "plugin", "list")
        command(executable, "plugin", "install", no_match, "--yes", expected_code=1)
        command(executable, "plugin", "update", update, "--yes", expected_code=1)
        command(executable, "plugin", "install", initial, expected_code=2)
        assert EXAMPLE not in command(executable, "plugin", "list")
        assert command(executable, "plugin", "install", initial, "--yes").strip() == f"{EXAMPLE}\t{version}"
        assert command(executable, "plugin", "install", legacy, "--yes").strip() == f"{EXAMPLE}.legacy\t{version}"
        installed = f"{EXAMPLE}\t{version}\tenabled"
        assert installed in command(executable, "plugin", "list").splitlines()

        command(executable, "plugin", "install", update, "--yes", expected_code=1)
        command(executable, "plugin", "update", update, expected_code=2)
        command(executable, "plugin", "update", initial, "--yes", expected_code=1)
        assert installed in command(executable, "plugin", "list").splitlines()
        assert f"{EXAMPLE}\t{update_version}" in command(executable, "plugin", "update", update, "--yes").splitlines()
        assert f"{installed}\tpending:{update_version}" in command(executable, "plugin", "list").splitlines()
    print("Plugin browse, explicit approval, local installation, and pending update persistence passed")


if __name__ == "__main__":
    main()
