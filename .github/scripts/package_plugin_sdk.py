"""Package the FreeIDE plugin SDK from the CMake build used for the host app."""

import argparse
import json
from pathlib import Path
import re
import subprocess
from zipfile import ZIP_DEFLATED, ZipFile

from package_desktop import REPO_ROOT, read_app_version, require_file


TARGETS = {
    "windows-x86_64": ("windows-x86_64-msvc", "Release"),
    "android-arm64": ("android-arm64-v8a", "RelWithDebInfo"),
}
ANDROID_ABI = "arm64-v8a"
SDK_FILES = (
    "cpp-abi.txt",
    "freeide_contract_identity.h",
    "freeide_editor.h",
    "freeide_status_bar.h",
    "freeide_settings_page.h",
    "freeide_file_handler.h",
    "freeide_icon_theme.h",
    "freeide_project.h",
    "freeide_side_panel.h",
    "freeide_tool_window.h",
    "freeide_tool_focus.h",
    "freeide_terminal_preferences.h",
    "huxerui/pluginkit.h",
    "huxerui/pluginkit/contract.h",
    "huxerui/pluginkit/detail/abi.h",
    "huxerui/pluginkit/detail/extension.h",
    "huxerui/pluginkit/detail/invocation.h",
    "huxerui/pluginkit/detail/remote_view.h",
    "huxerui/pluginkit/detail/streams.h",
    "huxerui/pluginkit/detail/wire.h",
    "huxerui/pluginkit/plugin.h",
    "PluginKit.cmake",
    "PluginKitHostTool.cmake",
    "hpk.sources",
    "THIRD_PARTY_NOTICES-hpk.txt",
    "LICENSE-Lib-PluginKit.txt",
)
ANDROID_FILES = ("PluginKitAndroid.cmake", f"runtime/{ANDROID_ABI}/libhpk_runtime.so")


def read_cmake_cache(path):
    text = path.read_text(encoding="utf-8")
    return dict(re.findall(r"^([^#/\s:][^:\n]*):[^=\n]+=(.*)$", text, re.MULTILINE))


def find_host_build(preview, platform, version):
    _, config = TARGETS[platform]
    if platform == "windows-x86_64":
        # HuxerUI CLI 0.5.5 uses an SDK-specific parent directory for desktop builds.
        caches = preview.glob(".huxerui/build/*/windows/release/CMakeCache.txt")

        def matches_package(cache):
            return cache.get("HUXERUI_PACKAGE") == "ON"
    else:
        app = preview / "platform/android/app"
        caches = app.glob(f".cxx/{config}/*/{ANDROID_ABI}/CMakeCache.txt")
        # Gradle can leave multiple CMake trees behind. Match the native output
        # referenced by the integration plan generated for the release APK.
        plan_path = app / f"build/generated/huxerui/integration/release/{ANDROID_ABI}/app.json"
        plan = json.loads(require_file(plan_path).read_text(encoding="utf-8"))
        artifact = Path(plan.get("artifact", ""))
        if (plan.get("schema") != 1 or plan.get("target") != "FreeIDE"
                or plan.get("version") != version or artifact.name != "libFreeIDE.so"):
            raise RuntimeError(f"Invalid Android release app integration plan: {plan_path}")
        require_file(artifact)

        def matches_package(cache):
            return (cache.get("ANDROID_ABI") == ANDROID_ABI
                    and Path(cache.get("CMAKE_LIBRARY_OUTPUT_DIRECTORY", "")).resolve() == artifact.parent.resolve())

    matches = []
    for path in sorted(caches):
        cache = read_cmake_cache(path)
        if (cache.get("CMAKE_PROJECT_NAME") == "FreeIDE"
                and cache.get("CMAKE_PROJECT_VERSION") == version
                and cache.get("CMAKE_BUILD_TYPE") == config
                and Path(cache.get("CMAKE_HOME_DIRECTORY", "")).resolve() == preview.resolve()
                and matches_package(cache)):
            matches.append((path.parent, cache))
    if len(matches) != 1:
        paths = [str(path) for path, _ in matches]
        raise RuntimeError(f"Expected one {platform} app build at {config}, found {paths}")
    return matches[0]


def read_metadata(sdk, platform, version, cache):
    target, config = TARGETS[platform]
    cpp_abi = require_file(sdk / "cpp-abi.txt").read_text(encoding="utf-8").strip()
    if not cpp_abi or len(cpp_abi.splitlines()) != 1:
        raise RuntimeError(f"Invalid C++ ABI stamp in {sdk}")

    cmake_version = Path(cache["HuxerUI_DIR"]) / "HuxerUIConfigVersion.cmake"
    package_version = re.search(r'^set\(PACKAGE_VERSION "([^"\n]+)"\)',
                                require_file(cmake_version).read_text(encoding="utf-8"), re.MULTILINE)
    if not package_version:
        raise RuntimeError(f"Could not read HuxerUI SDK version from {cmake_version}")

    metadata = {
        "schema": 1,
        "freeide_version": version,
        "target": target,
        "configuration": config,
        "cpp_abi": cpp_abi,
        "huxerui_version": package_version.group(1),
    }
    if platform == "android-arm64":
        ndk = cache.get("ANDROID_NDK") or cache.get("CMAKE_ANDROID_NDK")
        if not ndk and cache.get("CMAKE_TOOLCHAIN_FILE"):
            toolchain = Path(cache["CMAKE_TOOLCHAIN_FILE"]).resolve()
            if toolchain.name == "android.toolchain.cmake" and toolchain.parent.name == "cmake":
                ndk = str(toolchain.parents[2])
        if not ndk:
            raise RuntimeError("The Android build does not identify its NDK")
        ndk_properties = Path(ndk) / "source.properties"
        ndk_version = re.search(r"^Pkg\.Revision\s*=\s*(\S+)",
                                require_file(ndk_properties).read_text(encoding="utf-8"), re.MULTILINE)
        if not ndk_version or cache.get("ANDROID_STL") != "c++_shared":
            raise RuntimeError("The Android app build must use a versioned NDK and ANDROID_STL=c++_shared")
        metadata["android"] = {
            "abi": ANDROID_ABI,
            "ndk_version": ndk_version.group(1),
            "platform": cache["ANDROID_PLATFORM"],
            "stl": cache["ANDROID_STL"],
        }
    return metadata


def package_sdk(sdk, platform, version, cache, dist):
    # Desktop SDK tools run on their published platform, even when the app was
    # cross-compiled on another host. Android SDKs carry the build host's tool.
    tool = "hpk.exe" if platform == "windows-x86_64" or (sdk / "hpk.exe").is_file() else "hpk"
    files = SDK_FILES + (tool,) + (ANDROID_FILES if platform == "android-arm64" else ())
    inputs = {name: require_file(sdk / name) for name in files}
    if platform == "windows-x86_64":
        with inputs[tool].open("rb") as executable:
            if executable.read(2) != b"MZ":
                raise RuntimeError("The Windows plugin SDK requires the Windows prebuilt hpk.exe")
    fingerprint = inputs["hpk.sources"].read_text(encoding="utf-8").strip()
    if not re.fullmatch(r"[0-9a-f]{64}", fingerprint):
        raise RuntimeError("Invalid upstream hpk source fingerprint")
    for header in sorted((sdk / "huxerui").rglob("*.h")):
        inputs[header.relative_to(sdk).as_posix()] = require_file(header)
    inputs["LICENSE"] = require_file(REPO_ROOT / "LICENSE")
    if platform == "android-arm64":
        # libhpk_runtime.so incorporates the HuxerUI Android archive.
        inputs["LICENSE-HuxerUI.txt"] = require_file(Path(cache["HUXERUI_HOME"]) / "LICENSE")
    metadata = read_metadata(sdk, platform, version, cache)

    dist.mkdir(parents=True, exist_ok=True)
    name = f"FreeIDE-plugin-sdk-{version}-{platform}"
    archive = dist / f"{name}.zip"
    with ZipFile(archive, "w", compression=ZIP_DEFLATED) as sdk_zip:
        for member, path in sorted(inputs.items()):
            sdk_zip.write(path, f"{name}/{member}")
        sdk_zip.writestr(f"{name}/sdk.json", json.dumps(metadata, indent=2) + "\n")
    return archive


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("platform", choices=TARGETS)
    parser.add_argument("--dist", type=Path, default=REPO_ROOT / "dist")
    args = parser.parse_args()

    version = read_app_version()
    build_dir, cache = find_host_build(REPO_ROOT, args.platform, version)
    _, config = TARGETS[args.platform]
    print(f"Building FreeIDE-plugin-sdk in {build_dir} ({config})", flush=True)
    subprocess.run([cache["CMAKE_COMMAND"], "--build", str(build_dir), "--config", config,
                    "--target", "FreeIDE-plugin-sdk"], check=True)
    sdk = build_dir / "plugin-sdk" / "FreeIDE" / config
    archive = package_sdk(sdk, args.platform, version, cache, args.dist)
    print(f"Packaged {archive} ({archive.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
