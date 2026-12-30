#!/usr/bin/env python3
"""Check that every user-visible version number agrees.

The version lives in these files:

* ``CMakeLists.txt``                        (runtime/About page)
* ``snap/snapcraft.yaml``                   (Snap Store package)
* ``io.github.atrtuun.washi.metainfo.xml``  (AppStream/software centres)
* ``packaging/debian/changelog``            (Debian package)
* ``packaging/rpm/washi.spec``              (RPM package)
* ``packaging/aur/PKGBUILD``                (Arch User Repository)

Run this locally with ``make check`` and in CI. Use
``scripts/bump_version.py`` to update every file in one step.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

VERSION_FILE = ROOT / "CMakeLists.txt"
SNAPCRAFT_FILE = ROOT / "snap" / "snapcraft.yaml"
METAINFO_FILE = ROOT / "io.github.atrtuun.washi.metainfo.xml"
DEBIAN_CHANGELOG = ROOT / "packaging" / "debian" / "changelog"
RPM_SPEC = ROOT / "packaging" / "rpm" / "washi.spec"
AUR_PKGBUILD = ROOT / "packaging" / "aur" / "PKGBUILD"


def _read(path: Path) -> str:
    return path.read_text(encoding="utf-8")


def _relative(path: Path) -> str:
    return path.relative_to(ROOT).as_posix()


def read_runtime_version() -> str:
    """Return the version declared in ``CMakeLists.txt``."""
    match = re.search(
        r"project\(\s*washi\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)\b",
        _read(VERSION_FILE),
    )
    if not match:
        raise SystemExit(
            f"Could not find project(washi VERSION ...) in {_relative(VERSION_FILE)}"
        )
    return match.group(1)


def read_versions() -> dict[str, str]:
    versions: dict[str, str] = {}
    versions[_relative(VERSION_FILE)] = read_runtime_version()

    match = re.search(r"^version:\s*['\"]?([^'\"\s#]+)", _read(SNAPCRAFT_FILE), re.MULTILINE)
    if not match:
        raise SystemExit(f"Could not find version in {_relative(SNAPCRAFT_FILE)}")
    versions[_relative(SNAPCRAFT_FILE)] = match.group(1)

    match = re.search(r'<release\s+version="([^"]+)"', _read(METAINFO_FILE))
    if not match:
        raise SystemExit(f"Could not find a <release> in {_relative(METAINFO_FILE)}")
    versions[_relative(METAINFO_FILE)] = match.group(1)

    match = re.search(r"^washi \(([^)]+)\)", _read(DEBIAN_CHANGELOG), re.MULTILINE)
    if not match:
        raise SystemExit(f"Could not find a package version in {_relative(DEBIAN_CHANGELOG)}")
    versions[_relative(DEBIAN_CHANGELOG)] = match.group(1)

    match = re.search(r"^Version:\s*(\S+)", _read(RPM_SPEC), re.MULTILINE)
    if not match:
        raise SystemExit(f"Could not find Version in {_relative(RPM_SPEC)}")
    versions[_relative(RPM_SPEC)] = match.group(1)

    match = re.search(r"^pkgver=(\S+)", _read(AUR_PKGBUILD), re.MULTILINE)
    if not match:
        raise SystemExit(f"Could not find pkgver in {_relative(AUR_PKGBUILD)}")
    versions[_relative(AUR_PKGBUILD)] = match.group(1)

    return versions


def main() -> int:
    versions = read_versions()
    unique = set(versions.values())

    for path, version in versions.items():
        print(f"{version:<10} {path}")

    if len(unique) != 1:
        print(
            "\nVersion mismatch. Run: python scripts/bump_version.py <version>",
            file=sys.stderr,
        )
        return 1

    print(f"\nAll version references agree: {unique.pop()}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
