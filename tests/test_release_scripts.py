"""Unit tests for FreeIDE release, Pages, and Linux repository helper scripts."""

from pathlib import Path
import sys
import tempfile
import unittest

SCRIPTS_DIR = Path(__file__).resolve().parents[1] / ".github" / "scripts"
sys.path.insert(0, str(SCRIPTS_DIR))

import build_pages  # noqa: E402
import build_repositories  # noqa: E402
import package_desktop  # noqa: E402


class ReleaseScriptsTest(unittest.TestCase):
    def test_read_app_version_matches_preview_cmake(self):
        version = package_desktop.read_app_version()
        self.assertRegex(version, r"^[0-9]+\.[0-9]+\.[0-9]+$")

    def test_package_versions_formatting(self):
        deb_v, rpm_v, rpm_rel = build_repositories.package_versions("0.1.0")
        self.assertEqual((deb_v, rpm_v, rpm_rel), ("0.1.0-1", "0.1.0", "1"))

        deb_pre, rpm_pre, rpm_rel_pre = build_repositories.package_versions("1.2.3-rc.1")
        self.assertEqual((deb_pre, rpm_pre, rpm_rel_pre), ("1.2.3~rc.1-1", "1.2.3~rc.1", "1"))

    def test_check_payload_paths_rejects_unsafe_or_incomplete(self):
        with self.assertRaises(RuntimeError):
            build_repositories.check_payload_paths(["/usr/bin/../FreeIDE"], "test.deb")
        with self.assertRaises(RuntimeError):
            build_repositories.check_payload_paths(["/usr/bin/FreeIDE"], "test.deb")
        build_repositories.check_payload_paths(
            ["/usr/bin/FreeIDE", "/usr/bin/FreeIDE.resources/huxerui/resources.bin"],
            "test.deb",
        )

    def test_stable_releases_filters_and_sorts(self):
        releases = [
            {"tag_name": "v0.1.0-rc.1", "draft": False, "prerelease": True},
            {"tag_name": "v0.2.0", "draft": True, "prerelease": False},
            {"tag_name": "v0.1.0", "draft": False, "prerelease": False},
            {"tag_name": "v0.3.0", "draft": False, "prerelease": False},
        ]
        selected = build_pages.stable_releases(releases)
        self.assertEqual([r["tag_name"] for r in selected], ["v0.3.0", "v0.1.0"])

    def test_render_site_empty_releases(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp)
            build_pages.render_site(
                "12zhan/FreeIDE",
                "https://12zhan.github.io/FreeIDE",
                [],
                out,
                "",
            )
            html_text = (out / "index.html").read_text(encoding="utf-8")
            self.assertIn("FreeIDE", html_text)
            self.assertIn("https://12zhan.github.io/FreeIDE/apt/freeide.asc", html_text)
            self.assertTrue((out / "style.css").is_file())
            self.assertTrue((out / "icon.svg").is_file())
            self.assertTrue((out / "LICENSE").is_file())
            self.assertTrue((out / "THIRD_PARTY_NOTICES").is_file())


if __name__ == "__main__":
    unittest.main()
