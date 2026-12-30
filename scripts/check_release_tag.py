#!/usr/bin/env python3
"""Fail unless a release tag matches the packaged version.

A ``v*`` tag triggers the release workflow. The tag must name exactly the
version in ``CMakeLists.txt`` and every other package format; otherwise the
build would publish artifacts that disagree with the tag.

Run it locally before pushing a tag:

    python scripts/check_release_tag.py v1.0.0
"""

from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from check_versions import read_runtime_version  # noqa: E402

TAG_PREFIX = "v"


def expected_tag(version: str) -> str:
    """Return the tag name that belongs to ``version``."""
    return f"{TAG_PREFIX}{version}"


def verify_tag(tag: str) -> str:
    """Return the packaged version, or exit when ``tag`` does not match it."""
    version = read_runtime_version()
    if tag != expected_tag(version):
        raise SystemExit(
            f"Release tag {tag!r} does not match the packaged version "
            f"{expected_tag(version)!r}. Run "
            "'make bump-version VERSION=x.y.z' or retag the release."
        )
    return version


def main(argv: list[str] | None = None) -> int:
    args = sys.argv if argv is None else argv
    if len(args) != 2:
        raise SystemExit("Usage: check_release_tag.py v<version>")

    tag = args[1]
    version = verify_tag(tag)
    print(f"Release tag {tag} matches the packaged version {version}.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
