"""Exercise the plugin registry without fetching plugin packages."""

from copy import deepcopy
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch


REGISTRY = Path(__file__).resolve().parents[1]
SCRIPTS = REGISTRY.parent / ".github" / "scripts"
sys.path.insert(0, str(SCRIPTS))

import build_pages
import build_plugin_registry as registry


class PluginRegistryTest(unittest.TestCase):
    def setUp(self):
        self.fixture = Path(__file__).with_name("fixtures") / "releases.json"
        self.data = json.loads(self.fixture.read_text(encoding="utf-8"))
        self.release = self.data["plugins"][0]
        self.artifact = self.release["artifacts"][0]
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.source = Path(temp.name) / "source.json"
        self.output = self.source.with_name("plugins.json")

    def build(self, data):
        self.source.write_text(json.dumps(data), encoding="utf-8")
        return registry.build_index(self.source)

    def test_production_registry_builds_without_network(self):
        source = REGISTRY / "plugins.json"
        self.assertEqual(json.loads(registry.build_index(source))["schema_version"], 1)
        self.assertEqual(json.loads(self.build({"schema_version": 1, "plugins": []}))["plugins"], [])

    def test_generation_sorts_versions_and_artifacts_and_preserves_fields(self):
        result = registry.build_index(self.fixture)
        generated = json.loads(result)
        self.assertTrue(result.endswith(b"\n"))
        self.assertIn("测试记录".encode(), result)
        self.assertEqual([item["version"] for item in generated["plugins"]], ["0.2.0", "0.10.0"])
        self.assertEqual([item["target"] for item in generated["plugins"][1]["artifacts"]],
                         ["android-arm64-v8a", "windows-x86_64-msvc"])
        self.release["artifacts"].reverse()
        self.data["plugins"].reverse()
        self.assertEqual(self.build(self.data), result)

    def test_artifacts_can_share_target_with_distinct_compatibility(self):
        self.release["artifacts"].append(dict(self.artifact, host_version="0.2.0"))
        self.release["artifacts"].append(dict(self.artifact, cpp_abi="different"))
        self.assertEqual(len(json.loads(self.build(self.data))["plugins"][1]["artifacts"]), 4)

    def test_invalid_fields(self):
        cases = [
            (self.data, "schema_version", 2),
            (self.data, "schema_version", True),
            (self.data, "schema_version", 1.0),
            (self.release, "id", "../bad"),
            (self.release, "id", "bad\n"),
            (self.release, "version", "1.02.3"),
            (self.release, "version", "v1.2.3"),
            (self.release, "version", "1.2.3-preview"),
            (self.release, "description", "  "),
            (self.release, "author", "\x1b[0m"),
            (self.release, "repository", "http://example.invalid/source"),
            (self.release, "repository", "https://-example.invalid/source"),
            (self.release, "artifacts", []),
            (self.artifact, "host_version", "0.1"),
            (self.artifact, "cpp_abi", ""),
            (self.artifact, "cpp_abi", "fixture stamp"),
            (self.artifact, "target", "windows-x86_64"),
            (self.artifact, "target", "ios-arm64"),
            (self.artifact, "sha256", "0" * 63),
            (self.artifact, "sha256", "A" * 64),
        ]
        for obj, key, invalid in cases:
            with self.subTest(key=key, invalid=invalid):
                original = obj[key]
                obj[key] = invalid
                try:
                    with self.assertRaises(ValueError):
                        self.build(self.data)
                finally:
                    obj[key] = original

    def test_invalid_download_urls(self):
        for url in [
            "http://example.invalid/package.fpk",
            "https:///package.fpk",
            "https://user@example.invalid/package.fpk",
            "https://example.invalid/package.fpk#fragment",
            "https://example.invalid/package.zip?name=package.fpk",
            "https://example.invalid/.fpk",
            "https://example.invalid/package%xy.fpk",
            "https://example.invalid:65536/package.fpk",
            "https://example.invalid/package.fpk\n",
        ]:
            with self.subTest(url=url), self.assertRaises(ValueError):
                self.artifact["url"] = url
                self.build(self.data)

    def test_required_fields_and_additional_properties(self):
        self.artifact.pop("sha256")
        with self.assertRaisesRegex(ValueError, "sha256.*required"):
            self.build(self.data)
        self.artifact["sha256"] = "0" * 64
        self.artifact["unrecognized"] = 1
        with self.assertRaisesRegex(ValueError, "Additional properties"):
            self.build(self.data)

    def test_duplicate_releases_and_compatibility_are_rejected(self):
        self.data["plugins"].append(dict(self.release, description="Another description"))
        with self.assertRaisesRegex(ValueError, "duplicate plugin release"):
            self.build(self.data)
        self.data["plugins"].pop()
        self.release["artifacts"].append(dict(self.artifact, sha256="0" * 64))
        with self.assertRaisesRegex(ValueError, "duplicate artifact"):
            self.build(self.data)

    def test_duplicate_json_keys_are_rejected(self):
        self.source.write_text('{"schema_version": 2, "schema_version": 1, "plugins": []}', encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "Duplicate JSON property"):
            registry.build_index(self.source)

    def test_release_artifact_and_output_limits(self):
        with self.assertRaises(ValueError):
            self.build(dict(self.data, plugins=[self.release] * 513))
        self.release["artifacts"] = [self.artifact] * 65
        with self.assertRaises(ValueError):
            self.build(self.data)
        self.release["artifacts"] = [self.artifact]
        self.release["description"] = "测试" * 512
        large = [deepcopy(dict(self.release, version=f"1.0.{i}")) for i in range(400)]
        with self.assertRaisesRegex(ValueError, "exceeds 1048576 bytes"):
            self.build(dict(self.data, plugins=large))

    def test_pages_publishes_index_without_stable_releases(self):
        output = self.source.with_name("site")
        downloads = self.source.with_name("downloads")
        command = ["build_pages.py", "--repository", "12zhan/FreeIDE",
                   "--base-url", "https://12zhan.github.io/FreeIDE", "--output", str(output),
                   "--downloads", str(downloads)]
        with patch.object(sys, "argv", command), patch.object(build_pages.subprocess, "check_output", return_value="[]"):
            build_pages.main()
        self.assertEqual((output / "plugins.json").read_bytes(), registry.build_index(REGISTRY / "plugins.json"))
        self.assertIn('href="plugins.json"', (output / "index.html").read_text(encoding="utf-8"))

    def test_cli_generates_and_preserves_output_on_validation_failure(self):
        command = [sys.executable, str(SCRIPTS / "build_plugin_registry.py"), "--output", str(self.output)]
        subprocess.run([*command, "--source", str(self.fixture)], check=True)
        expected = registry.build_index(self.fixture)
        self.assertEqual(self.output.read_bytes(), expected)
        self.source.write_text("{}", encoding="utf-8")
        result = subprocess.run([*command, "--source", str(self.source)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 1)
        self.assertIn("Registry error", result.stderr)
        self.assertEqual(self.output.read_bytes(), expected)


if __name__ == "__main__":
    unittest.main()
