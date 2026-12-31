# Packaging

Washi ships from one C++20/CMake/Qt6 source tree to several package formats.
The application identity is always `io.github.atrtuun.washi` except inside the
Snap, where snapd exports the desktop entry as `washi_washi.desktop`.

| Format | Location | Status |
| --- | --- | --- |
| Flatpak (Flathub) | `packaging/flatpak/` | Built in CI; Flathub submission pending |
| Snap | `snap/` | Built in CI; published to the Store by `release.yml` (`stable`) and `snap-publish.yml` (manual) |
| Debian | `packaging/debian/` | Built in CI on Ubuntu 24.04 |
| RPM | `packaging/rpm/` | Built in CI on Fedora 42 |
| Arch (AUR) | `packaging/aur/` | Recipe ready; published manually after a tag |

## Versioning

`CMakeLists.txt` (`project(washi VERSION X.Y.Z LANGUAGES CXX)`) is the runtime
source of truth (injected into `version.h` at configure time).
`scripts/check_versions.py` checks `CMakeLists.txt` plus Snap, AppStream,
Debian, RPM, and AUR metadata; run `scripts/bump_version.py` to move every
reference in one step.

The first public release is `1.0.0`.

## CI and releases

`.github/workflows/ci.yml` runs on pull requests and on `main`:

| Job | What it does |
| --- | --- |
| `Lint and metadata` | Version checks, AppStream and desktop-entry validation, source purity, and `tests/repo/` checks |
| `Qt 6.4.2 baseline (debug \| release)` | Builds and runs all 17 CTest suites on Ubuntu 24.04 (Qt 6.4.2 baseline), plus ELF/Pre-Qt/install audits on Release |
| `Modern Qt6 build (Fedora 42)` | Builds and runs CTest on Fedora 42 (`release` preset) |
| `Packages` | Runs `package.yml` on pull requests |

`.github/workflows/package.yml` builds the `.deb`, the `.rpm`, the Snap, and a
Flatpak bundle. It is also runnable from the Actions tab (`workflow_dispatch`)
to debug one format without opening a pull request.

### Tag a release

```bash
make bump-version VERSION=1.0.1
git add CMakeLists.txt snap/snapcraft.yaml io.github.atrtuun.washi.metainfo.xml packaging/
git commit -m "chore(release): bump version to 1.0.1"
make tag                       # creates the annotated v1.0.1 tag
git push origin main --tags    # once a remote is configured
```

Pushing a `v*` tag runs `.github/workflows/release.yml`. It checks that the tag
matches `CMakeLists.txt` (and every package format), re-runs CI, builds all
packages, creates a GitHub Release with the artifacts attached, and publishes
the verified Snap to the Snap Store `stable` channel (using the
`SNAPCRAFT_STORE_CREDENTIALS` secret). Re-running the workflow uploads over the
existing release instead of failing.

`.github/workflows/snap-publish.yml` supports manual publishing
(`workflow_dispatch`) to `edge`, `beta`, `candidate`, or `stable`.

AUR and Flathub are not automated. Regenerate the AUR checksums with
`updpkgsums` after the tag exists, and submit the Flatpak from Flathub's own
repository (see the checklist below).

## Flatpak

### Build locally

```bash
flatpak install flathub \
    org.kde.Platform//6.11 \
    org.kde.Sdk//6.11

make flatpak          # builds into build/flatpak and installs for the user
make flatpak-run      # flatpak run io.github.atrtuun.washi
make flatpak-uninstall
```

The manifest builds Washi directly on `org.kde.Platform` / `org.kde.Sdk` 6.11
using `buildsystem: cmake-ninja` (Qt 6.11, `libsqlite3`, and `libxcb` come from
the KDE runtime/SDK). It passes `-DWASHI_BUILD_DEV_TOOLS=OFF` and
`-DWASHI_LICENSE_INSTALL_DIR=licenses/io.github.atrtuun.washi`.

### Sandbox permissions

- `--share=ipc`, `--socket=x11`, `--device=dri` for the Qt UI. The app forces
  `xcb`, so XWayland is used on Wayland sessions; `fallback-x11` would deny
  X11 there, and Flathub's `flatpak-builder-lint` forbids combining
  `--socket=x11` with `--socket=wayland`. Instead, `src/xcursor.cpp` detects
  cold XWayland via a raw Wayland Unix socket `wl_output.scale` probe + X11
  connect timing and queries GNOME cursor settings via `libdbus-1.so.3` / XDG
  Settings portal.
- `--talk-name=org.kde.StatusNotifierWatcher` for the system tray.
- `--talk-name=org.freedesktop.Notifications` for tray notifications.
- `--filesystem=xdg-config/autostart:create` so the in-app autostart toggle can
  write the host's `~/.config/autostart/washi.desktop`.

Flatpak bind-mounts the host autostart directory at
`$XDG_CONFIG_HOME/autostart`, and the app detects the sandbox through
`FLATPAK_ID`. The generated autostart entry uses
`flatpak run io.github.atrtuun.washi --autostart`, because `/app/bin/washi`
does not exist on the host.

### Flathub submission

Flathub builds from its own repository, not from this checkout. Before
submitting:

1. Publish the source at `https://github.com/atrtuun/washi` and create the first
   tag (`v1.0.0`), or submit an app ID you control under your GitHub namespace.
2. Copy the manifest into a `flathub/io.github.atrtuun.washi` repository and
   replace the `type: dir` source with a pinned git source:

   ```yaml
   sources:
     - type: git
       url: https://github.com/atrtuun/washi.git
       tag: v1.0.0
       commit: <full commit SHA>
   ```

3. Verify the tag-pinned `<screenshots>` URLs in
   `io.github.atrtuun.washi.metainfo.xml` resolve cleanly.
4. Run the Flathub linter:

   ```bash
   flatpak run --command=flatpak-builder-lint org.flatpak.Builder \
       manifest packaging/flatpak/io.github.atrtuun.washi.yml
   flatpak run --command=flatpak-builder-lint org.flatpak.Builder \
       appstream io.github.atrtuun.washi.metainfo.xml
   ```

5. Confirm the license is `GPL-3.0-or-later` and that `LICENSE-MIT` ships under
   `/app/share/licenses/io.github.atrtuun.washi/`.

The AppStream `<launchable>` is `io.github.atrtuun.washi.desktop`, matching the
desktop file installed by this manifest. Do not point it at the Snap's
`washi.desktop` or `washi_washi.desktop`.

## Snap

The Snap (`snap/snapcraft.yaml`) uses `base: core24`, `compression: lzo`, and
builds the compiled C++ binary with `plugin: cmake` (`cmake-generator: Ninja`)
against staged Ubuntu 24.04 Qt 6 shared libraries (`libqt6core6t64`,
`libqt6gui6t64`, `libqt6widgets6t64`, `libqt6dbus6t64`, `libqt6svg6`,
`qt6-image-formats-plugins`, `libsqlite3-0`, and XCB runtime packages), pruning
unused Mesa/LLVM/Wayland/GTK3/Qt6 plugins, unused image codecs, staged fonts,
MIME database/`libxml2`, CLI utilities, and non-copyright docs in
`override-prime`:

```bash
make snap          # snapcraft pack --use-lxd
make snap-rebuild  # clean, build, and install locally (--deps or --full optional)
```

Snap metadata is validated by `tests/repo/test_packaging_metadata.py`, and its
version is kept in sync by `scripts/check_versions.py`. The Snap desktop entry
intentionally keeps `StartupWMClass=washi` and `Icon=${SNAP}/meta/gui/washi.png`
because snapd rewrites the exported entry at install time.

## Debian and RPM

Both formats install the compiled native binary and desktop integration files
from `CMakeLists.txt` (`-DWASHI_BUILD_DEV_TOOLS=OFF`):

| Path | Contents |
| --- | --- |
| `/usr/bin/washi` | Compiled C++20/Qt6 `washi` executable (with `.qrc` assets embedded) |
| `/usr/share/washi/assets/tray_icon.png` | Legacy monochrome tray asset fallback |
| `/usr/share/washi/assets/io.github.atrtuun.washi-symbolic.svg` | Bundled symbolic tray SVG + `hicolor/` theme fallback for SNI `IconThemePath` |
| `/usr/share/applications/io.github.atrtuun.washi.desktop` | Desktop entry |
| `/usr/share/metainfo/io.github.atrtuun.washi.metainfo.xml` | AppStream data |
| `/usr/share/icons/hicolor/512x512/apps/io.github.atrtuun.washi.png` | 512×512 app icon |
| `/usr/share/icons/hicolor/scalable/apps/io.github.atrtuun.washi-symbolic.svg` | Monochrome symbolic tray icon (auto-recolored for light/dark panels) |

Debian installs `/usr/share/doc/washi/copyright` (GPL-3.0-or-later + MIT) and
`/usr/share/doc/washi/LICENSE-MIT`; RPM installs `LICENSE` and `LICENSE-MIT`
under `/usr/share/licenses/washi/`. Both link against the distribution's system
Qt 6 (`Core`/`Gui`/`Widgets`/`Svg`/`DBus`), `sqlite3`, and `libxcb` packages.

### Build a Debian package

```bash
make deb
```

Exports the source tree into `build/deb/washi-<version>/`, copies
`packaging/debian/` to `debian/`, builds with `dh --buildsystem=cmake+ninja`,
and writes the `.deb` under `build/deb/`.

### Build an RPM package

```bash
make rpm
```

Creates `build/rpm/SOURCES/washi-<version>.tar.gz`, invokes `rpmbuild -bb`, and
writes the `.rpm` under `build/rpm/RPMS/`.

## Arch User Repository

`packaging/aur/PKGBUILD` builds from the GitHub release tarball with CMake +
Ninja (`qt6-base`, `qt6-svg`, `sqlite`, `libxcb`) and installs `LICENSE` and
`LICENSE-MIT` under `/usr/share/licenses/washi/`. Regenerate `.SRCINFO` with
`makepkg --printsrcinfo > .SRCINFO` after updating checksums (`updpkgsums`).

## AppImage

AppImage is optional and intentionally last. Bundling Qt 6 makes it
substantially larger than native packages or Snap/Flatpak.
