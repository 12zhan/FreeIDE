"""Regression tests for SDK host build selection and archive contents."""

import json
from pathlib import Path
import sys
import tempfile
import unittest
from zipfile import ZipFile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / ".github" / "scripts"))

import package_plugin_sdk as sdk  # noqa: E402


class PackagePluginSdkTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.preview = self.root
        self.version = "1.2.3"

    def write(self, path, data):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(data, encoding="utf-8")

    def write_cache(self, build, config, **entries):
        cache = {
            "CMAKE_HOME_DIRECTORY": self.preview.as_posix(),
            "CMAKE_PROJECT_NAME": "FreeIDE",
            "CMAKE_PROJECT_VERSION": self.version,
            "CMAKE_BUILD_TYPE": config,
            **entries,
        }
        self.write(build / "CMakeCache.txt", "".join(f"{key}:STRING={value}\n" for key, value in cache.items()))

    def test_windows_selects_release_package_build_and_rejects_ambiguity(self):
        builds = self.preview / ".huxerui/build"
        release = builds / "home-key/windows/release"
        other = builds / "other-key/windows/release"
        self.write_cache(release, "Release", HUXERUI_PACKAGE="ON")
        self.write_cache(other, "Release", HUXERUI_PACKAGE="OFF")
        self.assertEqual(sdk.find_host_build(self.preview, "windows-x86_64", self.version)[0], release)
        self.write_cache(other, "Release", HUXERUI_PACKAGE="ON")
        with self.assertRaisesRegex(RuntimeError, "Expected one windows-x86_64 app build at Release"):
            sdk.find_host_build(self.preview, "windows-x86_64", self.version)

    def test_android_selects_native_build_used_for_release_apk(self):
        app = self.preview / "platform/android/app"
        for gradle_hash in ("active", "stale"):
            build = app / ".cxx/RelWithDebInfo" / gradle_hash / "arm64-v8a"
            output = app / "build/intermediates/cxx/RelWithDebInfo" / gradle_hash / "obj/arm64-v8a"
            self.write_cache(build, "RelWithDebInfo", ANDROID_ABI="arm64-v8a",
                             CMAKE_LIBRARY_OUTPUT_DIRECTORY=output.as_posix())
            self.write(output / "libFreeIDE.so", "native app")
            if gradle_hash == "active":
                active = build
                plan = {"schema": 1, "target": "FreeIDE", "version": self.version,
                        "artifact": (output / "libFreeIDE.so").as_posix()}
        self.write(app / "build/generated/huxerui/integration/release/arm64-v8a/app.json", json.dumps(plan))
        self.assertEqual(sdk.find_host_build(self.preview, "android-arm64", self.version)[0], active)

    def test_archives_include_matching_sdk_metadata_and_android_runtime(self):
        cpp_abi = "test-abi"
        fingerprint = "a" * 64
        huxerui_home = self.root / "huxerui"
        huxerui_dir = huxerui_home / "lib/cmake/HuxerUI"
        ndk = self.root / "ndk"
        self.write(huxerui_dir / "HuxerUIConfigVersion.cmake", 'set(PACKAGE_VERSION "0.5.5")\n')
        self.write(huxerui_home / "LICENSE", "HuxerUI license")
        self.write(ndk / "source.properties", "Pkg.Revision = 29.0.14206865\n")
        cache = {"HuxerUI_DIR": str(huxerui_dir), "HUXERUI_HOME": str(huxerui_home), "ANDROID_NDK": str(ndk),
                 "ANDROID_PLATFORM": "android-23", "ANDROID_STL": "c++_shared"}

        for platform, target, config, tool in (
                ("windows-x86_64", "windows-x86_64-msvc", "Release", "hpk.exe"),
                ("android-arm64", "android-arm64-v8a", "RelWithDebInfo", "hpk"),
                ("android-arm64", "android-arm64-v8a", "RelWithDebInfo", "hpk.exe")):
            with self.subTest(platform=platform, tool=tool):
                sdk_root = self.root / f"sdk-{platform}-{tool}"
                for member in sdk.SDK_FILES + sdk.ANDROID_FILES:
                    data = cpp_abi if member == "cpp-abi.txt" else fingerprint if member == "hpk.sources" else member
                    self.write(sdk_root / member, data)
                (sdk_root / tool).write_bytes(b"MZ\x00\x00" if tool == "hpk.exe" else b"\x7fELF")
                # Exported upstream headers need not all appear in SDK_FILES.
                self.write(sdk_root / "huxerui/pluginkit/extra.h", "extra upstream header")
                archive = sdk.package_sdk(sdk_root, platform, self.version, cache, self.root / "dist")
                prefix = f"FreeIDE-plugin-sdk-{self.version}-{platform}"
                self.assertEqual(archive.name, f"{prefix}.zip")
                with ZipFile(archive) as sdk_zip:
                    self.assertIsNone(sdk_zip.testzip())
                    files = {name.removeprefix(f"{prefix}/") for name in sdk_zip.namelist()}
                    expected = set(sdk.SDK_FILES) | {"LICENSE", "sdk.json", tool, "huxerui/pluginkit/extra.h"}
                    metadata = {"schema": 1, "freeide_version": self.version, "target": target,
                                "configuration": config, "cpp_abi": cpp_abi, "huxerui_version": "0.5.5"}
                    if platform == "android-arm64":
                        expected.update((*sdk.ANDROID_FILES, "LICENSE-HuxerUI.txt"))
                        metadata["android"] = {"abi": "arm64-v8a", "ndk_version": "29.0.14206865",
                                               "platform": "android-23", "stl": "c++_shared"}
                    self.assertEqual(files, expected)
                    self.assertTrue({"freeide_editor.h", "freeide_settings_page.h", "freeide_status_bar.h",
                                     "freeide_tool_window.h", "freeide_tool_focus.h", "freeide_terminal_preferences.h",
                                     "PluginKitHostTool.cmake", "hpk.sources", "THIRD_PARTY_NOTICES-hpk.txt",
                                     "huxerui/pluginkit/detail/remote_view.h"} <= files)
                    self.assertNotIn("pack_fpk.py", files)
                    self.assertEqual(sdk_zip.read(f"{prefix}/{tool}"), (sdk_root / tool).read_bytes())
                    self.assertEqual(sdk_zip.read(f"{prefix}/hpk.sources").decode(), fingerprint)
                    self.assertEqual(json.loads(sdk_zip.read(f"{prefix}/sdk.json")), metadata)

        self.write(sdk_root / "hpk.sources", "invalid fingerprint")
        with self.assertRaisesRegex(RuntimeError, "Invalid upstream hpk source fingerprint"):
            sdk.package_sdk(sdk_root, "android-arm64", self.version, cache, self.root / "dist")
        self.write(sdk_root / "hpk.sources", fingerprint)
        (sdk_root / "hpk.exe").write_bytes(b"\x7fELF")
        with self.assertRaisesRegex(RuntimeError, "requires the Windows prebuilt hpk.exe"):
            sdk.package_sdk(sdk_root, "windows-x86_64", self.version, cache, self.root / "dist")
        (sdk_root / "hpk.exe").write_bytes(b"MZ\x00\x00")

        self.write(sdk_root / sdk.ANDROID_FILES[-1], "")
        with self.assertRaisesRegex(RuntimeError, "Missing or empty file: .*libhpk_runtime.so"):
            sdk.package_sdk(sdk_root, "android-arm64", self.version, cache, self.root / "dist")


if __name__ == "__main__":
    unittest.main()
