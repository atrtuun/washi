SHELL := /bin/bash
PYTHON ?= python3
PRESET ?= release
BUILD_DIR := build/$(PRESET)
ARGS ?=
FLATPAK_BUILD_DIR ?= build/flatpak
DEB_BUILD_DIR := build/deb
RPM_BUILD_DIR := build/rpm
VERSION := $(shell sed -n 's/^project.*VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
ARCHIVE_EXCLUDES := --exclude=.git --exclude=build \
	--exclude=.notes --exclude=.vscode --exclude=docs \
	--exclude=__pycache__ --exclude=.craft --exclude=parts \
	--exclude=stage --exclude=prime --exclude='*.snap'

.DEFAULT_GOAL := help

.PHONY: help configure build dev test test-debug repo-check version-check metadata-check purity-check check bump-version tag flatpak flatpak-run flatpak-uninstall deb rpm snap snap-rebuild clean distclean

help: ## Show this help
	@awk 'BEGIN {FS = ":.*##"; printf "\nUsage: make <target>\n\n"} /^[a-zA-Z0-9_-]+:.*##/ {printf "  \033[36m%-16s\033[0m %s\n", $$1, $$2}' $(MAKEFILE_LIST)
	@printf "\nCommon loop: make build && make dev (use PRESET=debug for Debug builds)\n\n"

configure: ## Configure the CMake preset (PRESET=release|debug)
	@cmake --preset $(PRESET)

build: configure ## Build all targets for the selected CMake preset
	@cmake --build --preset $(PRESET)

dev: build ## Launch the isolated development build
	@./$(BUILD_DIR)/washi-dev $(ARGS)

test: build ## Run CTest headlessly for the selected CMake preset
	@QT_QPA_PLATFORM=offscreen ctest --preset $(PRESET) --output-on-failure $(ARGS)

test-debug: ## Configure, build, and run CTest on the debug preset
	@cmake --preset debug
	@cmake --build --preset debug
	@QT_QPA_PLATFORM=offscreen ctest --preset debug --output-on-failure $(ARGS)

repo-check: ## Run repository metadata, CI, version, and script tests
	@$(PYTHON) -m unittest discover -s tests/repo -v

version-check: ## Verify version numbers agree across all metadata
	@$(PYTHON) scripts/check_versions.py

metadata-check: ## Validate AppStream and desktop metadata (skips missing tools)
	@if command -v appstreamcli >/dev/null 2>&1; then \
		appstreamcli validate --no-net io.github.atrtuun.washi.metainfo.xml; \
	else \
		echo "appstreamcli not installed; skipping AppStream validation."; \
	fi
	@if command -v desktop-file-validate >/dev/null 2>&1; then \
		desktop-file-validate packaging/io.github.atrtuun.washi.desktop; \
	else \
		echo "desktop-file-validate not installed; skipping desktop entry validation."; \
	fi

purity-check: ## Verify production C++ sources contain no dev-only overrides
	@if grep -rnE "washi-dev|Washi \(Dev\)" src/; then \
		echo "Error: dev string found in src/" >&2; \
		exit 1; \
	else \
		echo "Source purity OK."; \
	fi

check: ## Run the full CI validation gate locally
	@$(MAKE) --no-print-directory version-check
	@$(MAKE) --no-print-directory metadata-check
	@$(MAKE) --no-print-directory purity-check
	@$(MAKE) --no-print-directory repo-check
	@$(MAKE) --no-print-directory test

bump-version: ## Bump every version reference (usage: make bump-version VERSION=1.0.1)
	@test -n "$(VERSION)" || (echo "Usage: make bump-version VERSION=1.0.1" >&2; exit 2)
	@$(PYTHON) scripts/bump_version.py $(VERSION)

tag: ## Create the annotated release tag for the current version (does not push)
	@test -n "$(VERSION)" || (echo "Could not read the version from CMakeLists.txt" >&2; exit 2)
	@$(PYTHON) scripts/check_versions.py
	@test -z "$$(git status --porcelain)" || (echo "Working tree is dirty; commit before tagging." >&2; exit 1)
	git tag -a "v$(VERSION)" -m "Washi $(VERSION)"
	@echo "Created v$(VERSION). Push it with: git push origin v$(VERSION)"

flatpak: ## Build and install the Flatpak locally (requires flatpak-builder)
	flatpak-builder --user --install --force-clean \
		--install-deps-from=flathub $(FLATPAK_BUILD_DIR) \
		packaging/flatpak/io.github.atrtuun.washi.yml

flatpak-run: ## Launch the locally installed Flatpak (ARGS passed through)
	flatpak run io.github.atrtuun.washi $(ARGS)

flatpak-uninstall: ## Remove the locally installed Flatpak
	-flatpak uninstall -y io.github.atrtuun.washi

deb: ## Build a Debian binary package (requires dpkg-buildpackage)
	@test -n "$(VERSION)" || (echo "Could not read the version from CMakeLists.txt" >&2; exit 2)
	rm -rf $(DEB_BUILD_DIR)
	mkdir -p $(DEB_BUILD_DIR)/washi-$(VERSION)
	tar $(ARCHIVE_EXCLUDES) -cf - . | tar -xf - -C $(DEB_BUILD_DIR)/washi-$(VERSION)
	cp -r packaging/debian $(DEB_BUILD_DIR)/washi-$(VERSION)/debian
	cd $(DEB_BUILD_DIR)/washi-$(VERSION) && dpkg-buildpackage -b -us -uc
	@echo "Debian package written under $(DEB_BUILD_DIR)/"

rpm: ## Build an RPM package (requires rpmbuild)
	@test -n "$(VERSION)" || (echo "Could not read the version from CMakeLists.txt" >&2; exit 2)
	rm -rf $(RPM_BUILD_DIR)
	mkdir -p $(RPM_BUILD_DIR)/SOURCES $(RPM_BUILD_DIR)/SPECS \
		$(RPM_BUILD_DIR)/BUILD $(RPM_BUILD_DIR)/RPMS $(RPM_BUILD_DIR)/SRPMS
	tar $(ARCHIVE_EXCLUDES) --transform 's,^\.,washi-$(VERSION),' \
		-czf $(RPM_BUILD_DIR)/SOURCES/washi-$(VERSION).tar.gz .
	rpmbuild -bb --define "_topdir $(abspath $(RPM_BUILD_DIR))" packaging/rpm/washi.spec
	@echo "RPM package written under $(RPM_BUILD_DIR)/RPMS/"

snap: ## Build the Snap package locally (requires Snapcraft + LXD)
	snapcraft pack --use-lxd

snap-rebuild: ## Build and in-place install the Snap locally (ARGS=--deps|--full)
	./tools/rebuild_snap.sh $(ARGS)

clean: ## Remove build artifacts and temporary packaging directories
	@find . -type d -name __pycache__ -prune -exec rm -rf {} +
	@rm -rf build .craft parts stage prime washi_*.snap
	@echo "Cleaned build artifacts."

distclean: clean ## Remove build artifacts and local environment state
	@rm -rf CMakeUserPresets.json
	@echo "Removed build artifacts and local environment state."
