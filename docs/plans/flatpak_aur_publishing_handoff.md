# Flatpak and AUR Publishing Handoff

**Status** — Preparing the first Linux release, **v1.14**. Neither package has been submitted.

- CMake install options and AppStream metadata are in place. Native and local Arch snapshot builds passed all 12
  tests. Arch extra provided libheif 1.23.7. The snapshot used a temporary Ninja binary and makepkg -d.
- Flatpak Builder parsed the GNOME 51 manifest. A staged install with the Flatpak options omitted the KDE action
  and used `Exec=imgvw %F`. Full sandbox build, lint, and desktop testing remain pending.
- Before tagging, review the [parity audit](linux_feature_parity_plan.md),
  capture GTK screenshots, add stable screenshot URLs and the confirmed release date to AppStream,
  and coordinate the project version bump with the Windows release. Keep the existing mixed-case application ID.
- After tagging, download [the release archive](https://github.com/macote/ImgVw/archive/refs/tags/v1.14.tar.gz)
  and run `sha256sum` on it. Replace `REPLACE_WITH_RELEASE_SHA256` in the PKGBUILD. Replace the entire Flatpak
  `type: dir` source with a `type: archive` source using the same URL and checksum. Generate .SRCINFO only then.

See [Linux distribution plan](linux_portable_distribution_plan.md) for the broader multi-distro roadmap.

## Completed

- Switched Linux application ID from `com.macote.ImgVw` to `io.github.macote.ImgVw` (automatically verifiable on
  Flathub via the `macote` GitHub account):
  - Renamed desktop templates to `packaging/linux/io.github.macote.ImgVw.desktop.in` and
    `packaging/linux/io.github.macote.ImgVw.servicemenu.desktop.in`.
  - Updated `Icon`, `StartupWMClass`, CMake install targets, `gtk_application_new`, and the GResource prefix
    (`/io/github/macote/ImgVw`) in `CMakeLists.txt`, `src/ui/gtk/GtkApplication.cpp`, `resources/linux.gresource.xml`,
    and `src/platform/linux/CmykProfile.cpp`.
- Windows Store identity and Win32 targets remain unchanged.

---

## Packaging and publication checklist

### 1. Shared Linux Packaging Prep

1. **Add CMake packaging options in `CMakeLists.txt`**
   - Native builds default to the absolute executable path and install the KDE KIO service menu.
   - Add cache options (preserving native defaults):
     - `IMGVW_DESKTOP_EXEC` (default `${CMAKE_INSTALL_FULL_BINDIR}/imgvw`, overridable to `imgvw` for Flatpak/distro
       packages).
     - `IMGVW_INSTALL_KDE_SERVICEMENU` (default `ON`, set `OFF` for Flatpak since `/app/share/kio/servicemenus` does
       not integrate cleanly across the sandbox).
   - Install `packaging/linux/io.github.macote.ImgVw.metainfo.xml` to `${CMAKE_INSTALL_DATADIR}/metainfo`.

2. **Create AppStream metadata (`packaging/linux/io.github.macote.ImgVw.metainfo.xml`)**
   - Required by Flathub and used by GNOME Software / KDE Discover.
   - Must include:
     - `<id>io.github.macote.ImgVw</id>`
     - `<metadata_license>CC0-1.0</metadata_license>` and `<project_license>MIT</project_license>`
     - `<name>ImgVw</name>`, `<summary>`, and `<description>`
     - `<launchable type="desktop-id">io.github.macote.ImgVw.desktop</launchable>`
     - `<developer id="io.github.macote"><name>Marc-André Côté</name></developer>`
     - `<url type="homepage">https://github.com/macote/ImgVw</url>` and `bugtracker` / `vcs-browser`
     - `<screenshots>` pointing to stable raw GitHub URLs (capture Linux GTK4 screenshots first)
     - `<releases>` matching the release tag and date
     - `<content_rating type="oars-1.1"/>`
   - Validate locally:
     ```bash
     desktop-file-validate artifacts/linux/io.github.macote.ImgVw.desktop
     appstreamcli validate --pedantic packaging/linux/io.github.macote.ImgVw.metainfo.xml
     ```

3. **Tag a Linux-ready GitHub release**
   - Both Flathub and AUR should consume a tagged release archive:
     `https://github.com/macote/ImgVw/archive/refs/tags/v<version>.tar.gz`
   - Record its SHA-256 checksum for the Flatpak manifest and AUR `PKGBUILD`.

---

### 2. Flatpak and Flathub

1. **Create `packaging/linux/flatpak/io.github.macote.ImgVw.yml`**
   - **Runtime / SDK**: Pick a current supported GNOME runtime (`org.gnome.Platform` / `org.gnome.Sdk` 51), which
     provides GTK 4.10+, GLib/GIO, gdk-pixbuf with BMP and GIF loaders, libtiff 4.5+, libpng, libjpeg, and lcms2.
   - **Pinned codec modules**: `CMakeLists.txt` requires `libheif >= 1.23.0` with HEVC decoding. Pin the same versions
     and SHA-256 hashes as `cmake/deps/CMakeLists.txt`:
     - `libde265` `1.1.1`:
       - URL: `https://github.com/strukturag/libde265/releases/download/v1.1.1/libde265-1.1.1.tar.gz`
       - SHA-256: `fd48a927e94ed74fc7ce8829d222b9d8599fcbfe8b6448ba66705babc56ab219`
     - `libheif` `1.23.0`:
       - URL: `https://github.com/strukturag/libheif/releases/download/v1.23.0/libheif-1.23.0.tar.gz`
       - SHA-256: `4c9182b18897617182eed12ab5eb9f9d855b3aa3a736d6bdb31abc034ec7d393`
   - **App module**:
     - `buildsystem: cmake-ninja`
     - `config-opts`:
       - `-DCMAKE_BUILD_TYPE=Release`
       - `-DIMGVW_DESKTOP_EXEC=imgvw`
       - `-DIMGVW_INSTALL_KDE_SERVICEMENU=OFF`
     - `run-tests: true` (or run `ctest --output-on-failure` in `test-commands`).
   - **Sandbox permissions (`finish-args`)**:
     ```yaml
     finish-args:
       - --share=ipc
       - --socket=wayland
       - --socket=fallback-x11
       - --device=dri
       - --filesystem=host
     ```
     - Keep `--share=network` off.
     - Document the `--filesystem=host` justification in the Flathub submission PR (required to browse sibling images
       when opened from a file manager outside `~/Pictures`, and for Trash/delete; matches Loupe and Gwenview).

2. **Build, lint, and test locally**
   ```bash
   flatpak-builder --force-clean --user --install-deps-from=flathub --install \
     --repo=artifacts/flatpak-repo artifacts/flatpak-build \
     packaging/linux/flatpak/io.github.macote.ImgVw.yml

   flatpak run --command=flatpak-builder-lint org.flatpak.Builder manifest \
     packaging/linux/flatpak/io.github.macote.ImgVw.yml
   flatpak run --command=flatpak-builder-lint org.flatpak.Builder repo \
     artifacts/flatpak-repo
   ```
   - Verify offline build after fetching sources.
   - Verify runtime checks inside the sandbox:
     - Opening a single middle image from Dolphin and Nautilus outside `~/Pictures` allows prev/next sibling navigation
       and slideshow without extra prompts.
     - Repeat on removable media.
     - Verify JPEG orientation, PNG alpha, HEIC, ICC transforms, bundled CMYK fallback, Trash (never silently falls back
       to permanent delete), and settings/custom ICC persistence under `~/.var/app/io.github.macote.ImgVw/`.

3. **Submit to Flathub**
   - Fork `flathub/flathub`, create a branch from `new-pr`, add `io.github.macote.ImgVw.yml` (plus `flathub.json` with
     `{"only-arches": ["x86_64"]}` if starting x86_64-only), and open a PR.
   - Address bot/reviewer checks. Once merged, Flathub creates `flathub/io.github.macote.ImgVw` for future release PRs.
   - Document Flatpak installation, permissions, XDG paths, and update/removal commands in `README.md`.

---

### 3. Arch Linux (AUR)

1. **Check Arch `libheif` version**
   - Run `pacman -Si libheif` on Arch to confirm `extra/libheif` is `>= 1.23.0` (and `libde265` is available). If Arch
     lags behind `1.23.0`, wait for the repo update or decide whether to relax the minimum version on Linux.

2. **Create `packaging/linux/arch/PKGBUILD`**
   - Package metadata:
     - `pkgname=imgvw`
     - `pkgver=<tagged-version>`
     - `pkgrel=1`
     - `arch=('x86_64')`
     - `license=('MIT')`
     - `depends=('gtk4' 'gdk-pixbuf2' 'glib2' 'lcms2' 'libpng' 'libtiff>=4.5' 'libjpeg-turbo' 'libheif' 'libde265')`
     - `makedepends=('cmake' 'ninja' 'pkgconf')`
     - `source=("$pkgname-$pkgver.tar.gz::https://github.com/macote/ImgVw/archive/refs/tags/v$pkgver.tar.gz")`
     - `sha256sums=('<tarball-sha256>')`
   - Packaging functions:
     - `build()`: configure with `-G Ninja -DCMAKE_BUILD_TYPE=None -DCMAKE_INSTALL_PREFIX=/usr -DIMGVW_DESKTOP_EXEC=imgvw`
       and `cmake --build build`.
     - `check()`: `ctest --test-dir build --output-on-failure`.
     - `package()`: `DESTDIR="$pkgdir" cmake --install build` and install `LICENSE.md` to
       `"$pkgdir/usr/share/licenses/$pkgname/LICENSE"`.

3. **Build, lint, and test locally**
   - Build in a clean Arch chroot (`pkgctl build` from `devtools`), or test with `makepkg -s`.
   - Lint recipe and built package:
     ```bash
     namcap PKGBUILD
     namcap imgvw-*.pkg.tar.zst
     ```
   - Test `sudo pacman -U imgvw-*.pkg.tar.zst`, desktop launch, file associations, Dolphin service menu, upgrade, and
     `sudo pacman -Rns imgvw`.
   - Generate `.SRCINFO`:
     ```bash
     makepkg --printsrcinfo > .SRCINFO
     ```

4. **Publish to AUR**
   - Ensure an AUR account exists with an SSH key configured for `aur.archlinux.org`.
   - Clone the new package repo, copy only `PKGBUILD` and `.SRCINFO`, commit, and push to `master`:
     ```bash
     git clone ssh://aur@aur.archlinux.org/imgvw.git
     cp packaging/linux/arch/PKGBUILD packaging/linux/arch/.SRCINFO imgvw/
     cd imgvw && git add PKGBUILD .SRCINFO && git commit -m "Initial import: imgvw <version>" && git push
     ```
   - Verify installation from AUR and document install/update/removal in `README.md`.

---

### 4. CI Follow-up (Optional After Initial Recipes Land)

- Add independent GitHub Actions jobs to validate desktop/AppStream files, build the Flatpak manifest, and verify the
  Arch `PKGBUILD` on tagged releases without affecting the existing Windows CI/release workflows.
