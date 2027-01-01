Name:           washi
Version:        1.0.0
Release:        1%{?dist}
Summary:        Sticky notes for your Linux desktop

License:        GPL-3.0-or-later
URL:            https://github.com/atrtuun/washi
Source0:        %{url}/archive/v%{version}/%{name}-%{version}.tar.gz

BuildRequires:  cmake >= 3.22
BuildRequires:  gcc-c++
BuildRequires:  ninja-build
BuildRequires:  pkgconfig(sqlite3)
BuildRequires:  pkgconfig(xcb)
BuildRequires:  pkgconfig(xcb-shape)
BuildRequires:  qt6-qtbase-devel >= 6.4.2
BuildRequires:  qt6-qtsvg-devel >= 6.4.2

Recommends:     qt6-qtimageformats

%description
Washi is a lightweight, offline sticky-notes application for catching quick
thoughts without leaving what you are doing. Notes live in a local SQLite
database with no account, cloud sync, or telemetry.

Features include seven color themes (including Charcoal dark mode), rich text,
nested lists, interactive checklists, in-note find, a searchable Notes List,
corner stickers, always-on-top pinning, and notes that fold into draggable
floating circles. It runs on X11 and through XWayland on Wayland sessions,
with or without a system tray.

%prep
%autosetup -n %{name}-%{version}

%build
%cmake -GNinja -DBUILD_TESTING=OFF -DWASHI_BUILD_DEV_TOOLS=OFF
%cmake_build

%install
%cmake_install

%files
%license LICENSE LICENSE-MIT
%{_bindir}/washi
%{_datadir}/washi/
%{_datadir}/applications/io.github.atrtuun.washi.desktop
%{_datadir}/metainfo/io.github.atrtuun.washi.metainfo.xml
%{_datadir}/icons/hicolor/512x512/apps/io.github.atrtuun.washi.png
%{_datadir}/icons/hicolor/scalable/apps/io.github.atrtuun.washi-symbolic.svg

%changelog
* Fri Jan 01 2027 Aung Thura Tun <aungthura.htun.contact@gmail.com> - 1.0.0-1
- Initial release.
