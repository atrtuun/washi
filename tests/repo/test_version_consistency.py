"""Keep the version in CMakeLists.txt and every package format in lockstep."""

from __future__ import annotations

import importlib.util
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPO_ROOT = Path(__file__).resolve().parents[2]


def _load_script(name: str):
    spec = importlib.util.spec_from_file_location(
        name, REPO_ROOT / "scripts" / f"{name}.py"
    )
    assert spec is not None and spec.loader is not None
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


def _write_version_files(tmp_path: Path) -> dict[str, Path]:
    paths = {
        "version": tmp_path / "CMakeLists.txt",
        "snapcraft": tmp_path / "snapcraft.yaml",
        "metainfo": tmp_path / "metainfo.xml",
        "changelog": tmp_path / "changelog",
        "spec": tmp_path / "washi.spec",
        "pkgbuild": tmp_path / "PKGBUILD",
    }
    paths["version"].write_text(
        "cmake_minimum_required(VERSION 3.22)\n"
        "project(washi VERSION 1.0.0 LANGUAGES CXX)\n",
        encoding="utf-8",
    )
    paths["snapcraft"].write_text("version: '1.0.0'\n", encoding="utf-8")
    paths["metainfo"].write_text(
        "<component>\n  <releases>\n  </releases>\n</component>\n",
        encoding="utf-8",
    )
    paths["changelog"].write_text(
        "washi (1.0.0) unstable; urgency=medium\n"
        "\n"
        "  * Initial release.\n"
        "\n"
        " -- Test <test@example.com>  Wed, 11 Nov 2026 00:00:00 +0000\n",
        encoding="utf-8",
    )
    paths["spec"].write_text("Version:        1.0.0\n", encoding="utf-8")
    paths["pkgbuild"].write_text("pkgver=1.0.0\n", encoding="utf-8")
    return paths


class VersionConsistencyTest(unittest.TestCase):
    def test_reported_versions_match(self):
        result = subprocess.run(
            [sys.executable, "scripts/check_versions.py"],
            cwd=REPO_ROOT,
            capture_output=True,
            text=True,
        )
        self.assertEqual(result.returncode, 0, f"{result.stdout}\n{result.stderr}")

    def test_failed_bump_does_not_write_partial_versions(self):
        bump = _load_script("bump_version")
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            paths = _write_version_files(tmp_path)
            paths["metainfo"].write_text("<component />\n", encoding="utf-8")

            with mock.patch.multiple(
                bump,
                ROOT=tmp_path,
                VERSION_FILE=paths["version"],
                SNAPCRAFT_FILE=paths["snapcraft"],
                METAINFO_FILE=paths["metainfo"],
                DEBIAN_CHANGELOG=paths["changelog"],
                RPM_SPEC=paths["spec"],
                AUR_PKGBUILD=paths["pkgbuild"],
            ):
                with self.assertRaisesRegex(SystemExit, "Could not find <releases>"):
                    bump.main(["bump_version.py", "9.9.9"])

            self.assertIn("VERSION 1.0.0", paths["version"].read_text(encoding="utf-8"))
            self.assertEqual(
                paths["snapcraft"].read_text(encoding="utf-8"), "version: '1.0.0'\n"
            )
            self.assertEqual(
                paths["metainfo"].read_text(encoding="utf-8"), "<component />\n"
            )
            self.assertIn("washi (1.0.0)", paths["changelog"].read_text(encoding="utf-8"))
            self.assertIn("1.0.0", paths["spec"].read_text(encoding="utf-8"))
            self.assertIn("pkgver=1.0.0", paths["pkgbuild"].read_text(encoding="utf-8"))

    def test_bump_updates_every_package_format(self):
        bump = _load_script("bump_version")
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            paths = _write_version_files(tmp_path)

            with mock.patch.multiple(
                bump,
                ROOT=tmp_path,
                VERSION_FILE=paths["version"],
                SNAPCRAFT_FILE=paths["snapcraft"],
                METAINFO_FILE=paths["metainfo"],
                DEBIAN_CHANGELOG=paths["changelog"],
                RPM_SPEC=paths["spec"],
                AUR_PKGBUILD=paths["pkgbuild"],
            ):
                self.assertEqual(bump.main(["bump_version.py", "2.0.0"]), 0)

            self.assertIn(
                "project(washi VERSION 2.0.0 LANGUAGES CXX)",
                paths["version"].read_text(encoding="utf-8"),
            )
            self.assertIn("version: '2.0.0'", paths["snapcraft"].read_text(encoding="utf-8"))
            self.assertIn('version="2.0.0"', paths["metainfo"].read_text(encoding="utf-8"))
            self.assertTrue(
                paths["changelog"]
                .read_text(encoding="utf-8")
                .startswith("washi (2.0.0) unstable")
            )
            self.assertIn("Version:        2.0.0", paths["spec"].read_text(encoding="utf-8"))
            self.assertIn("pkgver=2.0.0", paths["pkgbuild"].read_text(encoding="utf-8"))

    def test_bump_is_idempotent_for_the_changelog(self):
        bump = _load_script("bump_version")
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            paths = _write_version_files(tmp_path)

            with mock.patch.multiple(
                bump,
                ROOT=tmp_path,
                VERSION_FILE=paths["version"],
                SNAPCRAFT_FILE=paths["snapcraft"],
                METAINFO_FILE=paths["metainfo"],
                DEBIAN_CHANGELOG=paths["changelog"],
                RPM_SPEC=paths["spec"],
                AUR_PKGBUILD=paths["pkgbuild"],
            ):
                self.assertEqual(bump.main(["bump_version.py", "2.0.0"]), 0)
                self.assertEqual(bump.main(["bump_version.py", "2.0.0"]), 0)

            self.assertEqual(
                paths["changelog"].read_text(encoding="utf-8").count("washi (2.0.0)"),
                1,
            )

    def test_release_tag_matches_the_packaged_version(self):
        module = _load_script("check_release_tag")
        with mock.patch.object(module, "read_runtime_version", return_value="1.0.0"):
            self.assertEqual(module.verify_tag("v1.0.0"), "1.0.0")

    def test_release_tag_rejects_a_mismatched_version(self):
        module = _load_script("check_release_tag")
        with mock.patch.object(module, "read_runtime_version", return_value="1.0.0"):
            with self.assertRaisesRegex(
                SystemExit, "does not match the packaged version"
            ):
                module.verify_tag("v1.0.1")

    def test_release_tag_script_requires_a_tag_argument(self):
        module = _load_script("check_release_tag")
        with self.assertRaisesRegex(SystemExit, "Usage"):
            module.main(["check_release_tag.py"])

    def test_release_tag_script_accepts_the_current_version(self):
        check_versions = _load_script("check_versions")
        version = check_versions.read_runtime_version()

        result = subprocess.run(
            [sys.executable, "scripts/check_release_tag.py", f"v{version}"],
            cwd=REPO_ROOT,
            capture_output=True,
            text=True,
        )

        self.assertEqual(result.returncode, 0, f"{result.stdout}\n{result.stderr}")
        self.assertIn(f"matches the packaged version {version}", result.stdout)


if __name__ == "__main__":
    unittest.main()
