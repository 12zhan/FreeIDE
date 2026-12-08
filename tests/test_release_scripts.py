"""Unit tests for FreeIDE release, Pages, and Linux repository helper scripts."""

from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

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

    def test_decode_multiple_release_pages(self):
        self.assertEqual(build_pages.decode_release_pages('[{"tag_name":"v0.2.0"}]\n[{"tag_name":"v0.1.0"}]'),
                         [{"tag_name": "v0.2.0"}, {"tag_name": "v0.1.0"}])

    def test_repositories_reject_package_identity_mismatch(self):
        deb = Path("FreeIDE-0.1.0-linux-amd64.deb")
        with patch.object(build_repositories, "text", return_value="Package: other\nArchitecture: amd64\nVersion: 0.1.0-1\n"):
            with self.assertRaisesRegex(RuntimeError, "Unexpected deb name"):
                build_repositories.validate_deb(deb, "0.1.0")
        rpm = Path("FreeIDE-0.1.0-linux-x86_64.rpm")
        with patch.object(build_repositories, "text", return_value="freeide\tx86_64\t0.2.0\t1"):
            with self.assertRaisesRegex(RuntimeError, "Unexpected rpm name"):
                build_repositories.validate_rpm(rpm, "0.1.0")

    def test_render_site_with_signed_repositories(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp)
            fingerprint = "A" * 40
            build_pages.render_site("12zhan/FreeIDE", "https://12zhan.github.io/FreeIDE", [], out, fingerprint)
            html_text = (out / "index.html").read_text(encoding="utf-8")
            self.assertIn(fingerprint, html_text)
            self.assertIn("https://12zhan.github.io/FreeIDE/apt/freeide.asc", html_text)
            self.assertIn("https://12zhan.github.io/FreeIDE/rpm/freeide.repo", html_text)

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
            self.assertNotIn("apt/freeide.asc", html_text)
            self.assertNotIn("rpm/freeide.repo", html_text)
            self.assertTrue((out / "style.css").is_file())
            self.assertTrue((out / "icon.svg").is_file())
            self.assertTrue((out / "LICENSE").is_file())
            self.assertTrue((out / "THIRD_PARTY_NOTICES").is_file())


if __name__ == "__main__":
    unittest.main()
