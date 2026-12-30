# Contributing to Washi

Thanks for wanting to improve Washi. This guide takes a contributor from a
fresh checkout to a validated pull request with an isolated development build
that never touches production user data.

If something here does not work on your machine, that is a bug — please open an
issue with your distribution, Qt version, and the command that failed.

---

## 1. Quick start

Requirements:

- Linux with a desktop session (X11 or Wayland)
- Git and `make`
- C++20 compiler (`g++` or `clang++`), `cmake` (>= 3.22), `ninja`, and
  `pkg-config`
- Qt 6 development libraries (`Core`, `Gui`, `Widgets`, `Svg`, `DBus`, `Test`,
  compatible with the Qt 6.4.2 baseline)
- `libsqlite3-dev`, `libxcb1-dev`, and `libxcb-shape0-dev`
- Qt's xcb platform runtime library (`libxcb-cursor0` on Ubuntu/Debian;
  `xcb-util-cursor` on Fedora/Arch)
- Python 3 (`python3`) and PyYAML (for metadata and packaging checks)

Install build dependencies on Ubuntu / Debian:

```bash
sudo apt install build-essential cmake ninja-build pkg-config \
    qt6-base-dev qt6-svg-dev libsqlite3-dev libxcb1-dev libxcb-shape0-dev \
    libxcb-cursor0 python3 python3-yaml
```

Configure, build, and run the isolated development binary:

```bash
git clone https://github.com/atrtuun/washi.git
cd washi

make build   # configures and builds build/release via CMakePresets.json
make dev     # launches ./build/release/washi-dev
```

For a Debug build with symbols and debug assertions, pass `PRESET=debug`:

```bash
make dev PRESET=debug
```

There is no hot reload: after editing C++ code, quit the tray app
(tray → Quit) or press `Ctrl+C` in the terminal and run `make dev` again.
Closing note windows does not stop the process. If needed, verify no running
dev process remains with `pgrep -af washi-dev`.

### Development and production are isolated

`make dev` launches the uninstalled `washi-dev` target from
`dev/washi_dev_main.cpp`, which passes development `AppLaunchOptions` to
`washi::runApplication()` before Qt settings, data paths, or autostart entries
are initialized:

| Concern | Production (`washi`) | Development (`washi-dev`) |
| :--- | :--- | :--- |
| Application name | `washi` | `washi-dev` |
| QSettings namespace | `washi` | `washi-dev` |
| SQLite database | XDG data dir for `washi` | XDG data dir for `washi-dev` |
| Desktop/app id | `io.github.atrtuun.washi` (Snap: `washi_washi`) | `washi-dev` |
| Autostart file | `washi.desktop` | `washi-dev.desktop` |
| Display name | `Washi` | `Washi (Dev)` |

Neither `washi-dev` nor `washi_bench_10notes` is installed by `cmake --install`
or shipped in any package, and `src/` must remain free of development-only
strings or branches (enforced by `make purity-check` and `tests/repo/`).

---

## 2. Everyday commands

| Command | What it does |
| :--- | :--- |
| `make configure` | Configure CMake (`PRESET=release\|debug`) |
| `make build` | Build production, dev, and test targets for `PRESET` |
| `make dev` | Build and launch the isolated `washi-dev` binary |
| `make test` | Build and run all 17 CTest suites headlessly (`QT_QPA_PLATFORM=offscreen`) |
| `make test-debug` | Configure, build, and run CTest on the `debug` preset |
| `make repo-check` | Run repository packaging, CI, version, and script unittest suite (`tests/repo/`) |
| `make version-check` | Verify all 6 version sites agree with `CMakeLists.txt` |
| `make metadata-check` | Validate AppStream and desktop metadata (tools permitting) |
| `make purity-check` | Verify `src/` contains zero dev-only identity overrides |
| `make check` | The full CI gate: version + metadata + purity + repo tests + CTest |
| `make flatpak` | Build and install the Flatpak (flatpak-builder required) |
| `make deb` | Build a Debian binary package (dpkg-buildpackage required) |
| `make rpm` | Build an RPM package (rpmbuild required) |
| `make snap` | Build the Snap package (Snapcraft + LXD required) |
| `make snap-rebuild` | Clean, rebuild, and install the Snap locally |
| `make clean` | Remove build artifacts and temporary packaging directories |
| `make distclean` | Remove build artifacts and legacy local environment state |

`make test` and CI run Qt with `QT_QPA_PLATFORM=offscreen` and isolate
`XDG_CONFIG_HOME`, `XDG_DATA_HOME`, `XDG_CACHE_HOME`, and `XDG_STATE_HOME` to
temporary directories (`QTemporaryDir`), so tests never touch your real notes
or settings.

---

## 3. Adding a feature

### Step 1 — Branch

```bash
git switch -c feat/note-search-highlight
```

### Step 2 — Find the right layer

Washi links layered static libraries (`washi_preqt` -> `washi_core` -> `washi_ui`
-> `washi_note_ui` -> `washi_app_ui`):

| You are changing… | Start here |
| :--- | :--- |
| Pre-Qt single-instance, XCB client, cursor probe | `src/single_instance.{h,cpp}`, `src/xcb_client.{h,cpp}`, `src/xcursor.{h,cpp}` |
| Sizes, timings, colors, shortcuts, defaults, themes | `src/config.{h,cpp}`, `src/qt_compat.h` |
| SQLite schema and note queries | `src/storage.{h,cpp}` |
| Window-manager interop, autostart, reduced motion | `src/xwm.{h,cpp}`, `src/autostart.{h,cpp}`, `src/motion.{h,cpp}` |
| Palette, icons/SVG cache, shadows, focus ring, menus | `src/theme.{h,cpp}`, `src/utils.{h,cpp}`, `src/shadow.{h,cpp}`, `src/focus_ring.{h,cpp}`, `src/widgets.{h,cpp}` |
| Rich text, lists, checklists, keyboard handling | `src/richtext.{h,cpp}`, `src/text_edit.{h,cpp}` |
| Note window, floating circle, bars, overlay scrollbar | `src/note_window.{h,cpp}`, `src/collapsed_circle.{h,cpp}`, `src/note_widgets.{h,cpp}` |
| Stickers and placement picker | `src/decorator_manager.{h,cpp}`, `src/note_decorator.{h,cpp}`, `src/decorator_picker.{h,cpp}`, `src/file_picker.{h,cpp}` |
| Notes List, Preferences/Settings, Tray & app lifecycle | `src/notes_list.{h,cpp}`, `src/dialogs.{h,cpp}`, `src/tray_manager.{h,cpp}`, `src/app_runner.{h,cpp}` |
| Production / dev entry points | `src/main.cpp`, `dev/washi_dev_main.cpp` |
| Embedded icons and stickers | `assets/`, `resources/washi.qrc` |

Follow the existing patterns:

- Keep user-tunable constants in `src/config.{h,cpp}`; avoid magic numbers.
- Keep `washi_preqt` free of Qt, OpenSSL/`libcrypto`, and `libX11` symbols.
- Keep Qt 6.4.2 baseline compatibility via `src/qt_compat.h`.
- Never call `QApplication::setStyleSheet()` or install selector-less stylesheets
  on container widgets; scope QSS rules with explicit selectors
  (`QWidget#objectName`, `QPushButton`, etc.) so child widgets and tooltips
  inherit cleanly.
- Keep persistence in `src/storage.cpp` and signals/slots cleanly decoupled.
- Keep the app offline, local-first, and telemetry-free.

### Step 3 — Persist new note data safely

If a feature adds a per-note field, update all four layers:

1. Add the column to `NoteDatabase::initDb()` (`src/storage.cpp`). Before the
   first public `1.0.0` release, add it to `CREATE TABLE` only; once `1.0.0`
   ships, add an idempotent `ALTER TABLE` migration for existing databases.
2. Bind it cleanly in `NoteDatabase::saveNote()` (`ON CONFLICT` upsert).
3. Read it in `NoteDatabase::getAllNotes()` / `getNote()`.
4. Save and restore it in `StickyNote` (`src/note_window.cpp`).

### Step 4 — Add tests

- Put C++/Qt behavior tests in `tests/test_<area>.cpp` and register them in
  `CMakeLists.txt` via `washi_add_test(...)`.
- Put pure-Python repo/metadata/packaging/CI validation tests in `tests/repo/test_<area>.py`.
- Use `QTemporaryDir` / `tempfile.TemporaryDirectory`; never touch real user
  directories.

Run:

```bash
make test
make test-debug
make repo-check
```

### Step 5 — Validate the UI manually

```bash
make dev
```

Exercise the changed flow, then verify `make dev` stays isolated from any
installed Snap or native package.

### Step 6 — Run the full gate

```bash
make check
```

Verify both `release` and `debug` presets build with zero `-Wall -Wextra
-Wpedantic` compiler warnings and pass all tests cleanly.

### Step 7 — Validate packaging when relevant

Changes to `snap/`, `packaging/`, `CMakeLists.txt`, `assets/`,
`resources/washi.qrc`, or install targets should be verified with staged installs
or package builds:

```bash
cmake --install build/release --prefix /tmp/washi-stage
make flatpak       # build and install the Flatpak locally
make deb           # build a Debian binary package
make rpm           # build an RPM package
make snap          # build the Snap only
make snap-rebuild  # clean, build, and install the Snap locally
```

See [`packaging/README.md`](./packaging/README.md) for install layouts and the
Flathub submission checklist.

### Step 8 — Commit and open a pull request

Use [Conventional Commits](https://www.conventionalcommits.org/):

```text
feat(notes): highlight search matches in the notes list
fix(tray): keep the menu open after toggling a setting
docs(contributing): explain storage migrations
test(storage): cover decorator anchor upgrades
chore(release): bump version to 1.0.1
```

Fill in the pull request template, state what you ran (`make check`,
`make test-debug`, `make dev`, `make snap`), and include screenshots for visible
UI changes.

---

## 4. Code style

- Standard **C++20**, 4-space indentation, clean RAII ownership, `QStringLiteral`
  / `u"..."` with `\uXXXX` escapes (never UTF-8 `\x` inside `QStringLiteral`).
- Compile cleanly under `-Wall -Wextra -Wpedantic` with zero warnings.
- Compatibility shims for Qt > 6.4 APIs go in `src/qt_compat.h`.
- No application-wide `QApplication::setStyleSheet()` and no un-scoped
  container stylesheets.

---

## 5. Versioning and releases (maintainers)

The version is stored in six places. Never edit them by hand:

```bash
make bump-version VERSION=1.0.1
```

This updates:

- `CMakeLists.txt` (`project(washi VERSION ... LANGUAGES CXX)`)
- `snap/snapcraft.yaml`
- `io.github.atrtuun.washi.metainfo.xml` (adds a dated release entry)
- `packaging/debian/changelog` (prepends an entry)
- `packaging/rpm/washi.spec`
- `packaging/aur/PKGBUILD`

Then:

```bash
git add CMakeLists.txt snap/snapcraft.yaml \
    io.github.atrtuun.washi.metainfo.xml packaging/
git commit -m "chore(release): bump version to 1.0.1"
make tag
git push origin main --tags
```

`make tag` refuses to run on a dirty tree and creates the annotated `v1.0.1`
tag. Pushing a `v*` tag runs
[`.github/workflows/release.yml`](./.github/workflows/release.yml), which checks
that the tag matches `CMakeLists.txt` and every package format, re-runs CI,
builds `.deb`, `.rpm`, Snap, and Flatpak artifacts, publishes a GitHub Release,
and publishes the verified Snap to the Snap Store `stable` channel.

---

## 6. Reporting bugs and requesting features

Use the GitHub issue templates and never include private note content in
issues, logs, or screenshots.

---

## 7. License

By contributing, you agree that your contribution is licensed under the GNU
General Public License v3.0 or later in [`LICENSE`](./LICENSE).
