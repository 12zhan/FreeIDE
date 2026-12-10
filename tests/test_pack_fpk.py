"""Standalone .fpk packer tests; fake native bytes require no host SDK or compiler."""

import copy
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile


PACKER = Path(__file__).resolve().parents[1] / "plugin-sdk" / "pack_fpk.py"
SPEC = importlib.util.spec_from_file_location("pack_fpk", PACKER)
packer = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(packer)


class PackFpkTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.output = self.root / "result.fpk"

    def write(self, path, data):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data if isinstance(data, bytes) else data.encode("utf-8"))

    def manifest(self, target="windows-x86_64-msvc", abi="release-test:toolchain=1"):
        return {"schema_version": 1, "id": "example.plugin", "version": "1.2.3",
                "target": target, "cpp_abi": abi, "execution_modes": ["in_process"],
                "extensions": [{"point": "freeide.side-panels", "metadata": {"title": "Test"}}],
                "settings": []}

    def save_manifest(self, root, manifest):
        self.write(root / "plugin.json", json.dumps(manifest, ensure_ascii=False))

    def package(self, name="package", target="windows-x86_64-msvc", abi="release-test:toolchain=1"):
        root = self.root / name
        manifest = self.manifest(target, abi)
        self.save_manifest(root, manifest)
        self.write(root / packer.TARGET_MODULES[target], b"fake native module: " + target.encode())
        self.write(root / "resources/huxerui/resources.bin", b"fake HuxerUI resource index")
        self.write(root / "resources/raw/icon.png", b"fake PNG")
        self.write(root / "LICENSE-Lib-PluginKit.txt", b"PluginKit MIT notice\n")
        return root

    def multiplatform(self, targets=None):
        targets = targets or ["windows-x86_64-msvc", "android-arm64-v8a"]
        root = self.root / "multi"
        manifest = self.manifest()
        manifest.pop("target")
        manifest.pop("cpp_abi")
        manifest["schema_version"] = 2
        manifest["artifacts"] = []
        for index, target in enumerate(targets):
            module = f"modules/{target}/artifact{index}/" + packer.TARGET_MODULES[target]
            manifest["artifacts"].append({"target": target, "cpp_abi": f"abi-{index}", "module": module})
            self.write(root / module, b"fake module " + str(index).encode())
        self.save_manifest(root, manifest)
        return root, manifest

    def assert_rejected(self, root, pattern=None):
        with self.assertRaisesRegex(ValueError, pattern or "."):
            packer.pack(root, self.output)
        self.assertFalse(self.output.exists())

    def test_old_pack_function_preserves_schema1_manifest_and_root_module(self):
        root = self.package()
        original = (root / "plugin.json").read_bytes()
        packer.pack(root, self.output)
        with ZipFile(self.output) as archive:
            self.assertIsNone(archive.testzip())
            self.assertEqual(archive.read("plugin.json"), original)
            self.assertEqual(archive.read("plugin.dll"), (root / "plugin.dll").read_bytes())
            self.assertIn("resources/raw/icon.png", archive.namelist())
            self.assertIn("LICENSE-Lib-PluginKit.txt", archive.namelist())
            self.assertFalse(any(name.endswith(".fpk") for name in archive.namelist()))

    def test_schema2_contains_every_known_target_with_matching_native_names(self):
        root, manifest = self.multiplatform(list(packer.TARGET_MODULES))
        packer.pack(root, self.output)
        with ZipFile(self.output) as archive:
            names = archive.namelist()
            self.assertEqual(len(names), len(set(names)))
            self.assertEqual(json.loads(archive.read("plugin.json")), manifest)
            for entry in manifest["artifacts"]:
                self.assertEqual(archive.read(entry["module"]), (root / entry["module"]).read_bytes())
            self.assertFalse(set(names) & packer.MODULES)
            self.assertIsNone(archive.testzip())

    def test_combine_directories_emits_one_manifest_and_one_shared_tree(self):
        windows = self.package("windows")
        android = self.package("android", "android-arm64-v8a", "android-abi")
        packer.combine(self.output, [windows, android])
        with ZipFile(self.output) as archive:
            manifest = json.loads(archive.read("plugin.json"))
            self.assertEqual(manifest["schema_version"], 2)
            self.assertNotIn("target", manifest)
            self.assertNotIn("cpp_abi", manifest)
            self.assertEqual(manifest["settings"], [])
            self.assertEqual(len(manifest["artifacts"]), 2)
            for source, entry in zip([windows, android], manifest["artifacts"]):
                self.assertEqual(archive.read(entry["module"]),
                                 (source / packer.TARGET_MODULES[entry["target"]]).read_bytes())
            self.assertEqual(archive.namelist().count("resources/raw/icon.png"), 1)
            self.assertEqual(archive.namelist().count("LICENSE-Lib-PluginKit.txt"), 1)
            self.assertFalse(any(name.endswith((".fpk", ".zip")) for name in archive.namelist()))

    def test_combine_cli_and_legacy_cli_both_work(self):
        windows = self.package("windows")
        android = self.package("android", "android-x86_64")
        for arguments, output in (([windows, self.output], self.output),
                                  (["combine", self.root / "combined.fpk", windows, android],
                                   self.root / "combined.fpk")):
            with self.subTest(arguments=arguments):
                result = subprocess.run([sys.executable, str(PACKER), *map(str, arguments)],
                                        capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stderr)
                with ZipFile(output) as archive:
                    self.assertIsNone(archive.testzip())

    def test_multiple_abis_for_one_target_have_distinct_paths(self):
        first = self.package("first", abi="abi-a")
        second = self.package("second", abi="abi-b")
        packer.combine(self.output, [first, second])
        with ZipFile(self.output) as archive:
            entries = json.loads(archive.read("plugin.json"))["artifacts"]
            self.assertEqual([entry["cpp_abi"] for entry in entries], ["abi-a", "abi-b"])
            self.assertEqual(len({entry["module"] for entry in entries}), 2)

    def test_combine_accepts_schema2_directory_inputs(self):
        first, _ = self.multiplatform()
        # Match common metadata and omit shared trees from both inputs.
        second = self.root / "linux"
        self.save_manifest(second, self.manifest("linux-aarch64-gnu"))
        self.write(second / "plugin.so", b"fake linux module")
        packer.combine(self.output, [first, second])
        with ZipFile(self.output) as archive:
            self.assertEqual(len(json.loads(archive.read("plugin.json"))["artifacts"]), 3)

    def test_combine_rejects_different_common_metadata(self):
        for field, replacement in (("id", "other.plugin"), ("version", "2.0"),
                                   ("extensions", [{"point": "freeide.icon-themes"}]),
                                   ("execution_modes", ["worker_process"]),
                                   ("settings", [{"key": "value"}])):
            with self.subTest(field=field):
                first = self.package("first")
                second = self.package("second", "android-x86_64")
                changed = self.manifest("android-x86_64")
                changed[field] = replacement
                self.save_manifest(second, changed)
                with self.assertRaisesRegex(ValueError, "Common plugin metadata differs"):
                    packer.combine(self.output, [first, second])
                self.assertFalse(self.output.exists())

    def test_combine_metadata_order_is_irrelevant_but_boolean_and_number_differ(self):
        first = self.package("first")
        second = self.package("second", "android-x86_64")
        one = self.manifest()
        two = self.manifest("android-x86_64")
        one["extensions"][0]["metadata"] = {"value": True, "other": 2}
        two["extensions"][0]["metadata"] = {"other": 2, "value": 1}
        self.save_manifest(first, one)
        self.save_manifest(second, two)
        with self.assertRaisesRegex(ValueError, "metadata differs"):
            packer.combine(self.output, [first, second])
        two["extensions"][0]["metadata"]["value"] = True
        self.save_manifest(second, two)
        packer.combine(self.output, [first, second])

    def test_combine_rejects_different_resource_bytes_and_sets(self):
        first = self.package("first")
        for name, change in (("bytes", ("resources/raw/icon.png", b"changed PNG")),
                             ("new", ("resources/raw/additional.png", b"new PNG")),
                             ("notice", ("LICENSE-Lib-PluginKit.txt", b"different license")),
                             ("extra-notice", ("LICENSE", b"extra notice"))):
            with self.subTest(name=name):
                second = self.package(name, "android-x86_64")
                self.write(second / change[0], change[1])
                with self.assertRaisesRegex(ValueError, "Shared resources or license notices differ"):
                    packer.combine(self.output, [first, second])

    def test_combine_rejects_missing_resources_or_notices(self):
        first = self.package("first")
        second = self.root / "second"
        self.save_manifest(second, self.manifest("android-x86_64"))
        self.write(second / "plugin.so", b"fake Android module")
        with self.assertRaisesRegex(ValueError, "resources or license notices differ"):
            packer.combine(self.output, [first, second])

    def test_empty_resource_directories_are_preserved_and_compared(self):
        first = self.package("first")
        second = self.package("second", "android-x86_64")
        (first / "resources/empty").mkdir()
        with self.assertRaisesRegex(ValueError, "resources or license notices differ"):
            packer.combine(self.output, [first, second])
        (second / "resources/empty").mkdir()
        packer.combine(self.output, [first, second])
        with ZipFile(self.output) as archive:
            self.assertIn("resources/empty/", archive.namelist())
            self.assertEqual(archive.getinfo("resources/empty/").compress_type, 0)

    def test_duplicate_identity_and_duplicate_module_path_are_rejected(self):
        root, manifest = self.multiplatform()
        for changed in (dict(manifest["artifacts"][1], target=manifest["artifacts"][0]["target"],
                             cpp_abi=manifest["artifacts"][0]["cpp_abi"], module="modules/extra/plugin.dll"),
                        dict(manifest["artifacts"][1], target="windows-x86_64-msvc",
                             module=manifest["artifacts"][0]["module"])):
            with self.subTest(artifact=changed):
                current = copy.deepcopy(manifest)
                current["artifacts"][1] = changed
                self.save_manifest(root, current)
                self.assert_rejected(root, "Duplicate artifact")
        first, second = self.package("first"), self.package("second")
        with self.assertRaisesRegex(ValueError, "Duplicate artifact"):
            packer.combine(self.output, [first, second])

    def test_artifact_array_bounds_and_exact_fields(self):
        root, manifest = self.multiplatform()
        for entries in ([], manifest["artifacts"] * 33, [True], [{"target": "android-x86_64"}],
                        [dict(manifest["artifacts"][0], installer="install.sh")]):
            with self.subTest(entries=str(entries)[:100]):
                self.save_manifest(root, dict(manifest, artifacts=entries))
                self.assert_rejected(root)

    def test_64_artifacts_are_accepted(self):
        root, manifest = self.multiplatform(["android-x86_64"] * 64)
        packer.pack(root, self.output)
        with ZipFile(self.output) as archive:
            self.assertEqual(len(json.loads(archive.read("plugin.json"))["artifacts"]), 64)

    def test_schema2_root_is_exact_and_forbids_schema1_target_and_abi(self):
        root, manifest = self.multiplatform()
        for field, value in (("target", "android-x86_64"), ("cpp_abi", "abi"),
                             ("installer", "install.sh"), ("provides", [])):
            with self.subTest(field=field):
                self.save_manifest(root, dict(manifest, **{field: value}))
                self.assert_rejected(root, "root keys")
        missing = copy.deepcopy(manifest)
        del missing["version"]
        self.save_manifest(root, missing)
        self.assert_rejected(root, "root keys")

    def test_schema_must_be_an_integer_not_boolean_float_or_string(self):
        root = self.package()
        for schema in (True, False, 1.0, "2", 0, 3, None):
            with self.subTest(schema=schema):
                self.save_manifest(root, dict(self.manifest(), schema_version=schema))
                self.assert_rejected(root, "schema_version")

    def test_duplicate_json_keys_rejected_at_every_depth(self):
        root = self.package()
        original = json.dumps(self.manifest())
        for changed in (original.replace('"schema_version": 1', '"schema_version": 1, "schema_version": 1'),
                        original.replace('"title": "Test"', '"title": "Test", "title": "Other"')):
            with self.subTest(json=changed):
                self.write(root / "plugin.json", changed)
                self.assert_rejected(root, "Duplicate JSON key")

    def test_json_nonfinite_unicode_and_nesting_limits(self):
        root = self.package()
        for invalid in (b"\xff", "[]", '{"x": NaN}', '{"x": Infinity}', '{"x": 1e999}',
                        '{"x": "\\ud800"}', "[" * 40 + "0" + "]" * 40):
            with self.subTest(json=invalid):
                self.write(root / "plugin.json", invalid)
                self.assert_rejected(root)

    def test_target_vocabulary_module_suffix_and_safe_module_paths(self):
        root, manifest = self.multiplatform()
        for field, value in (("target", "linux-arm64"), ("target", True),
                             ("module", "modules/windows/plugin.so"), ("module", "plugin.dll"),
                             ("module", "modules/plugin.dll"), ("module", "modules/../plugin.dll"),
                             ("module", "/modules/x/plugin.dll"), ("module", "modules/x\\plugin.dll"),
                             ("module", "modules/NUL/plugin.dll"), ("module", "modules/x./plugin.dll"),
                             ("module", "modules/x /plugin.dll"), ("module", "modules/x:ads/plugin.dll")):
            with self.subTest(field=field, value=value):
                current = copy.deepcopy(manifest)
                current["artifacts"][0][field] = value
                self.save_manifest(root, current)
                self.assert_rejected(root)

    def test_abi_ascii_nonempty_bounded_and_control_free(self):
        root = self.package()
        for abi in ("", "a" * 257, "é", "bad\x00abi", "bad\nabi", "bad\x7fabi", 42, True):
            with self.subTest(abi=abi):
                self.save_manifest(root, dict(self.manifest(), cpp_abi=abi))
                self.assert_rejected(root, "cpp_abi")
        self.save_manifest(root, dict(self.manifest(), cpp_abi="a" * 256))
        packer.pack(root, self.output)

    def test_undeclared_modules_extra_root_and_unexpected_module_directories(self):
        for index, name in enumerate(("plugin.so", "install.sh", "bundle.zip", "modules/unused/plugin.so")):
            with self.subTest(name=name):
                root, _ = self.multiplatform()
                extra = root / name
                self.write(extra, b"extra")
                self.assert_rejected(root, "Unexpected package")
                # Preserve each tested directory for inspection; next case uses another root.
                self.root = self.root / f"case{index}"
                self.root.mkdir()
                self.output = self.root / "result.fpk"

    def test_missing_or_empty_declared_module(self):
        root = self.root / "missing"
        self.save_manifest(root, self.manifest())
        self.assert_rejected(root, "Missing declared")
        self.write(root / "plugin.dll", b"")
        self.assert_rejected(root, "empty")

    def test_safe_resource_paths_case_collisions_and_directory_aliases(self):
        for index, name in enumerate(("resources/CON.txt", "resources/file.", "resources/aux/icon.png",
                                      "resources/icon.png:stream", "resources/one\\two", "resources/bad\nname")):
            with self.subTest(name=name):
                root = self.package(f"unsafe{index}")
                try:
                    self.write(root / name, b"unsafe resource")
                except OSError:
                    continue  # Some hosts already forbid the unsafe name.
                self.assert_rejected(root, "Unsafe")
        root = self.package("case")
        self.write(root / "resources/RAW/other.png", b"case collision directory")
        if (root / "resources/RAW").samefile(root / "resources/raw"):
            return  # A case-insensitive filesystem cannot create the conflicting tree.
        self.assert_rejected(root, "Duplicate portable")

    def test_symlinks_rejected_for_root_ancestors_modules_resources_and_notices(self):
        if not hasattr(os, "symlink"):
            self.skipTest("Host lacks symlinks")
        actual = self.package("actual")
        alias = self.root / "alias"
        try:
            alias.symlink_to(actual, target_is_directory=True)
        except OSError as error:
            self.skipTest(str(error))
        self.assert_rejected(alias, "links and junctions")
        self.assert_rejected(alias / ".." / "actual", "links and junctions")
        for index, name in enumerate(("plugin.dll", "resources", "LICENSE")):
            with self.subTest(name=name):
                root = self.root / f"link{index}"
                self.save_manifest(root, self.manifest())
                if name != "plugin.dll":
                    self.write(root / "plugin.dll", b"module")
                target = actual / ("LICENSE-Lib-PluginKit.txt" if name == "LICENSE" else name)
                (root / name).symlink_to(target, target_is_directory=target.is_dir())
                self.assert_rejected(root, "links and junctions")

    def test_windows_reparse_points_rejected_even_without_path_is_junction(self):
        root = self.package()
        original = Path.lstat
        def status(path, *args, **kwargs):
            result = original(path, *args, **kwargs)
            if path == root / "resources":
                class JunctionStatus:
                    st_mode = result.st_mode
                    st_file_attributes = 0x400
                return JunctionStatus()
            return result
        with patch.object(Path, "lstat", status):
            self.assert_rejected(root, "links and junctions")

    def test_module_manifest_unpacked_and_entry_limits(self):
        root = self.package()
        with (root / "plugin.dll").open("r+b") as module:
            module.truncate(packer.MODULE_LIMIT + 1)
        self.assert_rejected(root, "64 MiB")
        self.write(root / "plugin.dll", b"fake module")
        with (root / "plugin.json").open("r+b") as manifest:
            manifest.truncate(packer.MANIFEST_LIMIT + 1)
        self.assert_rejected(root, "64 KiB")
        self.save_manifest(root, self.manifest())
        with patch.object(packer, "UNPACKED_LIMIT", 10):
            self.assert_rejected(root, "limits")
        with patch.object(packer, "ENTRY_LIMIT", 3):
            self.assert_rejected(root, "8192")

    def test_compressed_archive_limit_cleans_up_exclusive_output(self):
        root, manifest = self.multiplatform()
        for entry in manifest["artifacts"]:
            self.write(root / entry["module"], os.urandom(1200))
        with patch.object(packer, "LIMIT", 2000):
            self.assert_rejected(root, "Compressed package exceeds")

    def test_combine_manifest_size_limit_is_checked_after_merge(self):
        first = self.package("first")
        second = self.package("second", "android-x86_64")
        source_size = max((root / "plugin.json").stat().st_size for root in (first, second))
        with patch.object(packer, "MANIFEST_LIMIT", source_size + 10):
            with self.assertRaisesRegex(ValueError, "plugin.json exceeds"):
                packer.combine(self.output, [first, second])
        self.assertFalse(self.output.exists())

    def test_output_outside_inputs_extension_and_no_overwrite(self):
        root = self.package()
        for output in (root / "bad.fpk", self.root / "bad.zip"):
            with self.subTest(output=output), self.assertRaisesRegex(ValueError, "outside"):
                packer.pack(root, output)
        self.write(self.output, b"keep existing output")
        with self.assertRaises(FileExistsError):
            packer.pack(root, self.output)
        self.assertEqual(self.output.read_bytes(), b"keep existing output")
        second = self.package("second", "android-x86_64")
        with self.assertRaisesRegex(ValueError, "outside"):
            packer.combine(second / "bad.fpk", [root, second])

    def test_combine_requires_at_least_two_directories(self):
        with self.assertRaisesRegex(ValueError, "at least two"):
            packer.combine(self.output, [self.package()])


if __name__ == "__main__":
    unittest.main()
