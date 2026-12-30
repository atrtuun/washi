#!/usr/bin/env python3
"""Bump the project version everywhere in one command.

Usage:
    python scripts/bump_version.py 1.0.1
    make bump-version VERSION=1.0.1

Updates the runtime version, the Snap package version, inserts a new AppStream
release entry dated today, prepends a Debian changelog entry, and updates the
RPM spec and AUR PKGBUILD. Commit the result and tag it with a leading ``v``
(for example ``v1.0.1``).
"""

from __future__ import annotations

import datetime as dt
import email.utils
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

DEBIAN_MAINTAINER = "Aung Thura Tun <aungthura.htun.contact@gmail.com>"

SEMVER_RE = re.compile(r"^\d+\.\d+\.\d+$")


def _updated_text(path: Path, pattern: str, replacement: str) -> str:
    text = path.read_text(encoding="utf-8")
    updated, count = re.subn(pattern, replacement, text, count=1, flags=re.MULTILINE)
    if count != 1:
        raise SystemExit(f"Could not update {path.relative_to(ROOT)}")
    return updated


def _debian_changelog_text(version: str) -> str:
    text = DEBIAN_CHANGELOG.read_text(encoding="utf-8")
    if f"washi ({version})" in text:
        return text

    timestamp = email.utils.format_datetime(dt.datetime.now(dt.timezone.utc))
    entry = (
        f"washi ({version}) unstable; urgency=medium\n"
        "\n"
        "  * New upstream release.\n"
        "\n"
        f" -- {DEBIAN_MAINTAINER}  {timestamp}\n"
        "\n"
    )
    return entry + text


def main(argv: list[str]) -> int:
    if len(argv) != 2:
        print("Usage: python scripts/bump_version.py <major.minor.patch>", file=sys.stderr)
        return 2

    version = argv[1].lstrip("v")
    if not SEMVER_RE.match(version):
        print(f"Invalid version {version!r}; expected major.minor.patch", file=sys.stderr)
        return 2

    version_text = _updated_text(
        VERSION_FILE,
        r"(project\(\s*washi\s+VERSION\s+)[0-9]+\.[0-9]+\.[0-9]+",
        rf"\g<1>{version}",
    )
    snapcraft_text = _updated_text(
        SNAPCRAFT_FILE,
        r"^version:.*$",
        f"version: '{version}'",
    )

    metainfo_text = METAINFO_FILE.read_text(encoding="utf-8")
    release_marker = f'version="{version}"'
    if release_marker not in metainfo_text:
        today = dt.date.today().isoformat()
        updated_metainfo, count = re.subn(
            r"(  <releases>\s*\n)",
            rf'\1    <release version="{version}" date="{today}" />\n',
            metainfo_text,
            count=1,
        )
        if count != 1:
            raise SystemExit(
                f"Could not find <releases> in {METAINFO_FILE.relative_to(ROOT)}"
            )
    else:
        updated_metainfo = metainfo_text

    changelog_text = _debian_changelog_text(version)
    spec_text = _updated_text(RPM_SPEC, r"^Version:.*$", f"Version:        {version}")
    pkgbuild_text = _updated_text(AUR_PKGBUILD, r"^pkgver=.*$", f"pkgver={version}")

    # Validate every replacement before touching the working tree, so a missing
    # marker cannot leave the version files out of sync.
    VERSION_FILE.write_text(version_text, encoding="utf-8")
    SNAPCRAFT_FILE.write_text(snapcraft_text, encoding="utf-8")
    METAINFO_FILE.write_text(updated_metainfo, encoding="utf-8")
    DEBIAN_CHANGELOG.write_text(changelog_text, encoding="utf-8")
    RPM_SPEC.write_text(spec_text, encoding="utf-8")
    AUR_PKGBUILD.write_text(pkgbuild_text, encoding="utf-8")

    print(f"Bumped version to {version}")
    print("Next:")
    print(
        "  git add CMakeLists.txt snap/snapcraft.yaml "
        "io.github.atrtuun.washi.metainfo.xml packaging/"
    )
    print(f'  git commit -m "chore(release): bump version to {version}"')
    print(f"  git tag v{version}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
