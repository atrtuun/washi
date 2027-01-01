"""Keep packaging metadata, asset embedding, and the application identity in lockstep."""

from __future__ import annotations

import configparser
import re
import struct
import subprocess
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
APP_ID = "io.github.atrtuun.washi"
LICENSE = "GPL-3.0-or-later"

TABLER_ICONS = (
    "alert-triangle", "align-left", "arrow-back-up", "arrow-forward-up",
    "bold", "chevron-down", "chevron-right", "chevron-up", "clipboard",
    "clipboard-text", "copy", "device-desktop",
    "external-link", "info-circle", "italic", "keyboard", "underline", "strikethrough",
    "list", "list-numbers", "list-check", "plus", "minus", "note", "pin",
    "dots", "x", "scissors", "select-all", "trash", "photo", "check",
    "search", "settings", "text-size", "rocket", "eye-off", "anchor",
    "resize", "opacity", "flip-horizontal", "flip-vertical", "photo-off",
    "photo-plus", "maximize", "minimize",
)


def _read(path: str) -> str:
    return (REPO_ROOT / path).read_text(encoding="utf-8")


def _desktop_entry(path: str) -> configparser.ConfigParser:
    parser = configparser.ConfigParser(interpolation=None)
    parser.optionxform = str
    parser.read(REPO_ROOT / path, encoding="utf-8")
    return parser


def _png_ihdr(path: Path) -> tuple[int, int, int]:
    """Return ``(width, height, color_type)`` from a PNG file's IHDR chunk."""
    header = path.read_bytes()[:26]
    assert header[:8] == b"\x89PNG\r\n\x1a\n", f"{path} is not a PNG"
    assert header[12:16] == b"IHDR", f"{path} missing IHDR chunk"
    width, height = struct.unpack(">II", header[16:24])
    color_type = header[25]
    return width, height, color_type


class PackagingMetadataTest(unittest.TestCase):
    def test_license_is_gpl_with_original_mit_notice_preserved(self):
        license_text = _read("LICENSE")
        self.assertIn("GNU GENERAL PUBLIC LICENSE", license_text)
        self.assertIn("Version 3, 29 June 2007", license_text)
        self.assertIn("Copyright (C) 2026-2027 Aung Thura Tun", license_text)
        self.assertIn("Copyright (C) 2025 Dabobroto Sarkar", license_text)

        mit_text = _read("LICENSE-MIT")
        self.assertIn("MIT License", mit_text)
        self.assertIn("Copyright (c) 2025 Dabobroto Sarkar", mit_text)
        self.assertIn("Copyright (c) 2026-2027 Aung Thura Tun", mit_text)

        self.assertIn("license: GPL-3.0-or-later", _read("snap/snapcraft.yaml"))
        self.assertIn("License:        GPL-3.0-or-later", _read("packaging/rpm/washi.spec"))
        self.assertIn("license=('GPL-3.0-or-later')", _read("packaging/aur/PKGBUILD"))

    def test_appstream_declares_the_gpl_project_license(self):
        tree = ET.parse(REPO_ROOT / f"{APP_ID}.metainfo.xml")
        self.assertEqual(tree.findtext("project_license"), LICENSE)

    def test_appstream_launchable_matches_the_native_desktop_file(self):
        tree = ET.parse(REPO_ROOT / f"{APP_ID}.metainfo.xml")
        launchable = tree.find("launchable")
        self.assertIsNotNone(launchable)
        assert launchable is not None
        self.assertEqual(launchable.get("type"), "desktop-id")
        self.assertEqual(launchable.text, f"{APP_ID}.desktop")

    def test_native_desktop_entry_uses_the_reverse_dns_identity(self):
        entry = _desktop_entry(f"packaging/{APP_ID}.desktop")["Desktop Entry"]

        self.assertEqual(entry["Name"], "Washi")
        self.assertEqual(entry["GenericName"], "Sticky Notes")
        self.assertEqual(entry["Exec"], "washi %U")
        self.assertEqual(entry["Icon"], APP_ID)
        self.assertEqual(entry["StartupWMClass"], "washi")
        self.assertEqual(entry["Actions"], "NewNote;NotesList;")

    def test_snap_desktop_entry_keeps_the_snap_identity(self):
        entry = _desktop_entry("snap/gui/washi.desktop")["Desktop Entry"]

        self.assertEqual(entry["Name"], "Washi")
        self.assertEqual(entry["GenericName"], "Sticky Notes")
        self.assertEqual(entry["Exec"], "washi %U")
        self.assertEqual(entry["Icon"], "${SNAP}/meta/gui/washi.png")
        self.assertEqual(entry["StartupWMClass"], "washi")

    def test_snap_manifest_uses_cmake_qt6_and_ships_licenses(self):
        snapcraft = _read("snap/snapcraft.yaml")

        self.assertIn("command: usr/bin/washi", snapcraft)
        self.assertIn("compression: lzo", snapcraft)
        self.assertIn("plugin: cmake", snapcraft)
        self.assertIn("cmake-generator: Ninja", snapcraft)
        self.assertIn("qt6-base-dev", snapcraft)
        self.assertIn("qt6-svg-dev", snapcraft)
        self.assertIn("libqt6svg6", snapcraft)
        self.assertIn("qt6-image-formats-plugins", snapcraft)
        self.assertIn("libglib2.0-bin", snapcraft)
        self.assertIn("libsqlite3-0", snapcraft)
        self.assertIn("libxcursor1", snapcraft)
        self.assertIn("QT_PLUGIN_PATH:", snapcraft)
        self.assertIn("share/doc/washi", snapcraft)
        self.assertIn("$CRAFT_PROJECT_DIR/LICENSE-MIT", snapcraft)
        self.assertIn("libqwayland-*.so", snapcraft)
        self.assertIn("libGLX_mesa*.so*", snapcraft)
        self.assertIn("usr/share/fonts", snapcraft)
        self.assertIn("usr/share/mime", snapcraft)
        self.assertIn("libxml2*.so*", snapcraft)
        self.assertIn("libqlinuxfb.so", snapcraft)
        self.assertIn("libqtiff.so", snapcraft)

        self.assertNotIn("libglx_mesa", snapcraft)
        self.assertNotIn("libQt6WaylandClient.so*", snapcraft)
        self.assertNotIn("libQt6WaylandEglClientHwIntegration.so*", snapcraft)

    def test_flatpak_manifest_uses_kde_platform_and_cmake_ninja(self):
        manifest = _read("packaging/flatpak/io.github.atrtuun.washi.yml")

        self.assertIn(f"app-id: {APP_ID}", manifest)
        self.assertIn("runtime: org.kde.Platform", manifest)
        self.assertIn("runtime-version: '6.11'", manifest)
        self.assertIn("sdk: org.kde.Sdk", manifest)
        self.assertIn("command: washi", manifest)
        self.assertIn("buildsystem: cmake-ninja", manifest)
        self.assertIn("-DWASHI_BUILD_DEV_TOOLS=OFF", manifest)
        self.assertIn(
            "-DWASHI_LICENSE_INSTALL_DIR=licenses/io.github.atrtuun.washi",
            manifest,
        )
        self.assertIn("  - --socket=x11", manifest)
        self.assertIn("--filesystem=xdg-config/autostart:create", manifest)

        self.assertNotIn("base:", manifest)
        self.assertNotIn("--socket=fallback-x11", manifest)
        self.assertNotIn("--socket=wayland", manifest)

    def test_native_recipes_use_cmake_and_qt6_dependencies(self):
        deb_control = _read("packaging/debian/control")
        self.assertIn("Architecture: any", deb_control)
        self.assertIn("cmake", deb_control)
        self.assertIn("ninja-build", deb_control)
        self.assertIn("qt6-base-dev", deb_control)
        self.assertIn("qt6-svg-dev", deb_control)
        self.assertIn("libsqlite3-dev", deb_control)
        self.assertIn("libxcursor1", deb_control)

        deb_rules = _read("packaging/debian/rules")
        self.assertIn("--buildsystem=cmake+ninja", deb_rules)
        self.assertIn("-DWASHI_BUILD_DEV_TOOLS=OFF", deb_rules)
        self.assertIn("LICENSE-MIT", deb_rules)

        deb_copyright = _read("packaging/debian/copyright")
        self.assertIn("GPL-3.0-or-later", deb_copyright)
        self.assertIn("Files: LICENSE-MIT", deb_copyright)
        self.assertIn("Files: assets/icons/*", deb_copyright)

        rpm_spec = _read("packaging/rpm/washi.spec")
        self.assertNotIn("BuildArch:", rpm_spec)
        self.assertIn("cmake >= 3.22", rpm_spec)
        self.assertIn("ninja-build", rpm_spec)
        self.assertIn("qt6-qtbase-devel", rpm_spec)
        self.assertIn("qt6-qtsvg-devel", rpm_spec)
        self.assertIn("%cmake_install", rpm_spec)
        self.assertIn("%license LICENSE LICENSE-MIT", rpm_spec)
        self.assertIn(f"%{{_datadir}}/icons/hicolor/scalable/apps/{APP_ID}-symbolic.svg", rpm_spec)

        pkgbuild = _read("packaging/aur/PKGBUILD")
        self.assertIn("arch=('x86_64' 'aarch64')", pkgbuild)
        self.assertIn("'qt6-base'", pkgbuild)
        self.assertIn("'qt6-svg'", pkgbuild)
        self.assertIn("'cmake'", pkgbuild)
        self.assertIn("'ninja'", pkgbuild)
        self.assertIn("LICENSE-MIT", pkgbuild)

    def test_cmake_and_sources_preserve_production_purity(self):
        cmake = _read("CMakeLists.txt")
        self.assertRegex(cmake, r"project\(\s*washi\s+VERSION\s+\d+\.\d+\.\d+\s+LANGUAGES\s+CXX\s*\)")
        self.assertIn("option(WASHI_BUILD_DEV_TOOLS", cmake)
        self.assertIn("if(WASHI_BUILD_DEV_TOOLS)", cmake)

        for install_block in re.findall(r"install\([^)]*\)", cmake, flags=re.DOTALL):
            self.assertNotIn("washi-dev", install_block)
            self.assertNotIn("washi_bench_10notes", install_block)

        src_dir = REPO_ROOT / "src"
        self.assertTrue(src_dir.is_dir())
        for path in sorted(src_dir.iterdir()):
            if path.suffix in (".h", ".cpp"):
                text = path.read_text(encoding="utf-8")
                self.assertNotIn("washi-dev", text, path.name)
                self.assertNotIn("Washi (Dev)", text, path.name)

    def test_packaging_sources_are_not_gitignored(self):
        """A fresh checkout must contain every file CMake and the package builds read."""
        if not (REPO_ROOT / ".git").exists():
            self.skipTest("not a git checkout")

        packaging_files = [
            "CMakeLists.txt",
            "CMakePresets.json",
            "packaging/rpm/washi.spec",
            "packaging/debian/control",
            "packaging/debian/rules",
            "packaging/aur/PKGBUILD",
            "packaging/flatpak/io.github.atrtuun.washi.yml",
            "snap/snapcraft.yaml",
        ]
        ignored = [
            path
            for path in packaging_files
            if subprocess.run(
                ["git", "check-ignore", "-q", path],
                cwd=REPO_ROOT,
                check=False,
            ).returncode
            == 0
        ]

        self.assertFalse(ignored, f"packaging sources must be tracked, not ignored: {ignored}")

    def test_tabler_icon_assets_are_vendored_and_qrc_embedded(self):
        icons = REPO_ROOT / "assets" / "icons"
        license_text = (icons / "LICENSE").read_text(encoding="utf-8")
        self.assertIn("MIT License", license_text)

        qrc_text = _read("resources/washi.qrc")
        for png in ("app_icon.png", "tray_icon.png"):
            self.assertTrue((REPO_ROOT / "assets" / png).is_file(), png)
            self.assertIn(f"../assets/{png}</file>", qrc_text, png)

        builtin_stickers = (
            "sticker-bonsai.png",
            "sticker-checklist.png",
            "sticker-folder.png",
            "sticker-sparkle-jar.png",
            "sticker-megaphone-cat.png",
        )
        for png in builtin_stickers:
            path = REPO_ROOT / "assets" / png
            self.assertTrue(path.is_file(), png)
            self.assertIn(f"../assets/{png}</file>", qrc_text, png)
            w, h, color_type = _png_ihdr(path)
            self.assertEqual(color_type, 6, png)
            self.assertLessEqual(max(w, h), 800, png)

        for legacy in ("note-decorator-1.png", "note-decorator-2.png", "note-decorator-3.png"):
            self.assertFalse((REPO_ROOT / "assets" / legacy).exists(), legacy)
            self.assertNotIn(legacy, qrc_text, legacy)

        symbolic_svg = REPO_ROOT / "assets" / f"{APP_ID}-symbolic.svg"
        self.assertTrue(symbolic_svg.is_file(), str(symbolic_svg))
        self.assertIn(f"../assets/{APP_ID}-symbolic.svg</file>", qrc_text)
        svg_text = symbolic_svg.read_text(encoding="utf-8")
        ET.fromstring(svg_text)
        self.assertIn('id="current-color-scheme"', svg_text)
        self.assertIn("ColorScheme-Text", svg_text)
        self.assertIn('fill="currentColor"', svg_text)
        self.assertNotIn("stroke=", svg_text)

        cmake = _read("CMakeLists.txt")
        self.assertIn(f"assets/{APP_ID}-symbolic.svg", cmake)
        self.assertIn("washi/assets/hicolor/scalable/apps", cmake)
        self.assertIn("icons/hicolor/scalable/apps", cmake)

        for name in TABLER_ICONS:
            svg = icons / f"{name}.svg"
            self.assertTrue(svg.exists(), name)
            self.assertIn("<svg", svg.read_text(encoding="utf-8"))
            self.assertIn(f"../assets/icons/{name}.svg</file>", qrc_text, name)

    def test_app_and_tray_icon_assets_are_valid_rgba_pngs(self):
        """Desktop/store icon must match 512x512 RGBA and stay distinct from tray icon."""
        snap_icon = REPO_ROOT / "snap" / "gui" / "washi.png"
        app_icon = REPO_ROOT / "assets" / "app_icon.png"
        tray_icon = REPO_ROOT / "assets" / "tray_icon.png"

        snap_w, snap_h, snap_color = _png_ihdr(snap_icon)
        self.assertEqual((snap_w, snap_h), (512, 512))
        self.assertEqual(snap_color, 6)

        app_w, app_h, app_color = _png_ihdr(app_icon)
        self.assertEqual((app_w, app_h), (512, 512))
        self.assertEqual(app_color, 6)
        self.assertEqual(app_icon.read_bytes(), snap_icon.read_bytes())

        tray_w, tray_h, tray_color = _png_ihdr(tray_icon)
        self.assertEqual(tray_w, tray_h)
        self.assertGreaterEqual(tray_w, 512)
        self.assertEqual(tray_color, 6)
        self.assertNotEqual(tray_icon.read_bytes(), app_icon.read_bytes())

    def test_screenshots_and_appstream_metadata_are_consistent(self):
        """Local screenshots and AppStream <screenshots> entries stay Snap/Flathub ready."""
        tree = ET.parse(REPO_ROOT / f"{APP_ID}.metainfo.xml")
        screenshots_el = tree.find("screenshots")
        self.assertIsNotNone(screenshots_el)
        assert screenshots_el is not None

        entries = screenshots_el.findall("screenshot")
        self.assertEqual(len(entries), 4)
        self.assertEqual(entries[0].get("type"), "default")

        max_snap_bytes = 2 * 1024 * 1024
        for index, entry in enumerate(entries, start=1):
            shot_path = REPO_ROOT / "screenshots" / f"screenshot-{index}.png"
            self.assertTrue(shot_path.exists(), str(shot_path))
            self.assertLessEqual(shot_path.stat().st_size, max_snap_bytes)

            width, height, color_type = _png_ihdr(shot_path)
            self.assertEqual(color_type, 6)
            self.assertEqual((width, height), (1920, 1080))
            self.assertGreaterEqual(width / height, 0.5)
            self.assertLessEqual(width / height, 2.0)

            caption = (entry.findtext("caption") or "").strip()
            self.assertTrue(caption)
            self.assertFalse(caption.endswith("."))

            image = entry.find("image")
            self.assertIsNotNone(image)
            assert image is not None
            self.assertEqual(image.get("type"), "source")
            self.assertEqual(image.get("width"), str(width))
            self.assertEqual(image.get("height"), str(height))

            url = (image.text or "").strip()
            self.assertTrue(
                url.startswith("https://raw.githubusercontent.com/atrtuun/washi/")
            )
            self.assertTrue(url.endswith(f"/screenshots/screenshot-{index}.png"))

    def test_cmake_install_rules_match_rpm_files_and_ci_stage_audit(self):
        """Every CMake install() destination must stay synced with RPM %files and CI."""
        cmake = _read("CMakeLists.txt")
        installed: set[str] = set()
        for block in re.findall(r"install\(([^)]*)\)", cmake, flags=re.DOTALL):
            if "${WASHI_LICENSE_INSTALL_DIR}" in block:
                continue
            target_match = re.search(
                r'TARGETS\s+(\S+).*?RUNTIME\s+DESTINATION\s+"\$\{CMAKE_INSTALL_BINDIR\}(?:/([^"]+))?"',
                block,
                flags=re.DOTALL,
            )
            if target_match:
                target_name = target_match.group(1)
                subdir = target_match.group(2)
                rel = f"bin/{subdir}/{target_name}" if subdir else f"bin/{target_name}"
                installed.add(rel)
                continue
            files_match = re.search(
                r'FILES\s+(.*?)\s+DESTINATION\s+"\$\{CMAKE_INSTALL_DATADIR\}/([^"]+)"(?:\s+RENAME\s+"([^"]+)")?',
                block,
                flags=re.DOTALL,
            )
            if files_match:
                file_args = re.findall(r'"([^"]+)"', files_match.group(1))
                dest_subdir = files_match.group(2).strip("/")
                rename = files_match.group(3)
                self.assertTrue(file_args, f"No files parsed in install() block: {block!r}")
                if rename:
                    self.assertEqual(len(file_args), 1, f"RENAME expects 1 file: {block!r}")
                    installed.add(f"share/{dest_subdir}/{rename}")
                else:
                    for file_arg in file_args:
                        installed.add(f"share/{dest_subdir}/{Path(file_arg).name}")
                continue
            self.fail(
                "Unrecognized CMake install() block; update RPM %files, CI stage checks, "
                f"and test_cmake_install_rules_match_rpm_files_and_ci_stage_audit:\n{block}"
            )

        self.assertIn("bin/washi", installed)

        rpm_spec = _read("packaging/rpm/washi.spec")
        rpm_files_section = re.search(r"%files\s*(.*?)\s*%changelog", rpm_spec, flags=re.DOTALL)
        self.assertIsNotNone(rpm_files_section)
        assert rpm_files_section is not None

        rpm_entries: list[str] = []
        for raw_line in rpm_files_section.group(1).splitlines():
            line = raw_line.strip()
            if not line or line.startswith("#") or line.startswith("%license") or line.startswith("%doc"):
                continue
            expanded = (
                line.replace("%{_bindir}", "bin")
                .replace("%{_datadir}", "share")
            )
            rpm_entries.append(expanded)

        missing_in_rpm = sorted(
            path
            for path in installed
            if path not in rpm_entries
            and not any(entry.endswith("/") and path.startswith(entry) for entry in rpm_entries)
        )
        self.assertFalse(
            missing_in_rpm,
            f"Installed CMake files missing from packaging/rpm/washi.spec %files: {missing_in_rpm}",
        )

        stale_in_rpm = sorted(
            entry
            for entry in rpm_entries
            if entry not in installed
            and not (entry.endswith("/") and any(path.startswith(entry) for path in installed))
        )
        self.assertFalse(
            stale_in_rpm,
            f"Stale entries in packaging/rpm/washi.spec %files not installed by CMake: {stale_in_rpm}",
        )

        ci_stage_checks = set(
            re.findall(r"test -[xf] /tmp/washi-stage/([^\s]+)", _read(".github/workflows/ci.yml"))
        )
        self.assertEqual(
            ci_stage_checks,
            installed,
            "CMakeLists.txt install() rules and .github/workflows/ci.yml staged install checks diverged",
        )

    def test_cmake_production_dependencies_stay_aligned_with_all_packages(self):
        """Production CMake dependencies must stay synchronized across all packages and CI."""
        prod_lines: list[str] = []
        testing_depth = 0
        for line in _read("CMakeLists.txt").splitlines():
            stripped = line.strip()
            if testing_depth == 0:
                if re.match(r"if\s*\(\s*BUILD_TESTING\s*\)", stripped):
                    testing_depth = 1
                    continue
                prod_lines.append(line)
            else:
                if re.match(r"if\s*\(", stripped):
                    testing_depth += 1
                elif re.match(r"endif\s*\(", stripped):
                    testing_depth -= 1

        prod_cmake = "\n".join(prod_lines)
        found_deps: set[str] = set()
        for comps in re.findall(
            r"find_package\(\s*Qt6[^)]*REQUIRED\s+COMPONENTS\s+([^)]+)\)",
            prod_cmake,
            flags=re.DOTALL,
        ):
            for comp in comps.split():
                found_deps.add(f"Qt6::{comp}")
        for pkg in re.findall(r"find_package\(\s*([A-Za-z0-9_]+)\s+REQUIRED\s*\)", prod_cmake):
            if pkg not in {"Qt6", "PkgConfig"}:
                found_deps.add(pkg)
        for mods in re.findall(
            r"pkg_check_modules\(\s*\S+\s+REQUIRED\s+IMPORTED_TARGET\s+([^)]+)\)",
            prod_cmake,
            flags=re.DOTALL,
        ):
            for mod in mods.split():
                found_deps.add(f"pkgconfig({mod})")

        expected_deps = {
            "Qt6::Core",
            "Qt6::Gui",
            "Qt6::Widgets",
            "Qt6::Svg",
            "Qt6::DBus",
            "SQLite3",
            "pkgconfig(xcb)",
            "pkgconfig(xcb-shape)",
        }
        self.assertEqual(
            found_deps,
            expected_deps,
            "Production dependencies in CMakeLists.txt changed; update all five packaging manifests "
            "(packaging/debian/control, packaging/rpm/washi.spec, packaging/aur/PKGBUILD, "
            "snap/snapcraft.yaml, packaging/flatpak/io.github.atrtuun.washi.yml), "
            ".github/actions/install-qt-toolchain/action.yml, .github/workflows/{ci,package}.yml, "
            "and this dependency lockstep test together.",
        )

        required_tokens_by_file = {
            "packaging/debian/control": (
                "qt6-base-dev", "qt6-svg-dev", "libsqlite3-dev", "libxcb1-dev", "libxcb-shape0-dev",
            ),
            "packaging/rpm/washi.spec": (
                "qt6-qtbase-devel", "qt6-qtsvg-devel", "pkgconfig(sqlite3)",
                "pkgconfig(xcb)", "pkgconfig(xcb-shape)",
            ),
            "packaging/aur/PKGBUILD": ("'qt6-base'", "'qt6-svg'", "'sqlite'", "'libxcb'"),
            "snap/snapcraft.yaml": (
                "qt6-base-dev", "qt6-svg-dev", "libsqlite3-dev", "libxcb1-dev", "libxcb-shape0-dev",
                "libqt6core6t64", "libqt6gui6t64", "libqt6widgets6t64", "libqt6dbus6t64",
                "libqt6svg6", "libsqlite3-0", "libxcb1", "libxcb-shape0",
            ),
            "packaging/flatpak/io.github.atrtuun.washi.yml": (
                "runtime: org.kde.Platform", "runtime-version: '6.11'",
            ),
            ".github/actions/install-qt-toolchain/action.yml": (
                "qt6-base-dev", "qt6-svg-dev", "libsqlite3-dev", "libxcb1-dev", "libxcb-shape0-dev",
            ),
            ".github/workflows/ci.yml": (
                "qt6-qtbase-devel", "qt6-qtsvg-devel", "sqlite-devel", "libxcb-devel",
            ),
            ".github/workflows/package.yml": (
                "qt6-base-dev", "qt6-svg-dev", "libsqlite3-dev", "libxcb1-dev", "libxcb-shape0-dev",
                "qt6-qtbase-devel", "qt6-qtsvg-devel", "sqlite-devel", "libxcb-devel",
            ),
        }
        for rel_path, tokens in required_tokens_by_file.items():
            text = _read(rel_path)
            for token in tokens:
                self.assertIn(token, text, f"{rel_path} missing expected dependency token {token!r}")


if __name__ == "__main__":
    unittest.main()
