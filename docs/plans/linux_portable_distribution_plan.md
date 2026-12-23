# Linux distribution plan

**Status** — Proposed. Start with x86-64. Publish Flatpak on Flathub first, then AUR, DEB and RPM in that order.
Keep the [GTK4 frontend](linux_native_frontend_plan.md) available through the existing native CMake install.

## Goal

Opening one local image from a file manager should let the user immediately browse its siblings, including images
outside the Pictures folder. Preserve fast startup, offline decoding, color management and desktop file associations.
Use the same tagged source and CMake targets across channels. Each channel can ship once it passes its own checks.

## Repository layout

Keep shared desktop resources in `packaging/linux/` and isolate the recipes for each channel. The desktop templates
and Windows Store files already exist. Add the remaining files during their respective phases.

```text
packaging/
├── linux/
│   ├── io.github.macote.ImgVw.desktop.in
│   ├── io.github.macote.ImgVw.servicemenu.desktop.in
│   ├── io.github.macote.ImgVw.metainfo.xml
│   ├── flatpak/
│   │   └── io.github.macote.ImgVw.yml
│   ├── arch/
│   │   ├── PKGBUILD
│   │   └── .SRCINFO
│   ├── debian/
│   │   ├── changelog
│   │   ├── control
│   │   ├── copyright
│   │   ├── rules
│   │   └── source/format
│   └── rpm/
│       └── imgvw.spec
└── windows/
    ├── Assets/
    ├── ListingAssets/
    ├── Package.appxmanifest.in
    ├── priconfig.xml
    └── README.md
```

Keep generated candidates under `artifacts/` and the existing Store output under `packaging/windows/out/`.
Keep Windows XP build targets and Store identity unchanged.

## Implementation roadmap

### 1. Flatpak and Flathub

- [x] Confirm ownership of `io.github.macote.ImgVw` (via GitHub `macote` account) and align the application ID,
      desktop file, icon, and gresource prefix.
- [ ] Add AppStream metadata (`io.github.macote.ImgVw.metainfo.xml`) with screenshots, release information, and license
      details, and keep it aligned with the Flatpak manifest.
- [ ] Install metadata through CMake. Preserve the native prefix and Dolphin service menu. For Flatpak, install
      under `/app`, export a desktop entry with `Exec=imgvw %F` and omit the native Dolphin action unless its
      launcher works from the host. Validate the exported desktop file, MIME types, icon and metadata.
- [ ] Choose a supported GNOME runtime and matching SDK with GTK 4.10 or newer. Check for libheif 1.23.0 or
      newer and working HEVC decoding. Use runtime libraries where compatible. Pin any missing modules by version
      and SHA-256, aligning with `cmake/deps/` where applicable. Test the build offline after fetching sources.
- [ ] Build with `flatpak-builder`, run CTest in the build environment and install the resulting Flatpak locally.
      Run the release checks below before submitting to Flathub. Document how to update the Flathub manifest
      from a tested source tag and verify the published build.

#### Filesystem access and navigation

Start with the same broad filesystem permission as
[Gwenview](https://github.com/flathub/org.kde.gwenview/blob/master/org.kde.gwenview.json) and
[Loupe](https://github.com/flathub/org.gnome.Loupe/blob/master/org.gnome.Loupe.yml).
A portal grant for a single file alone does not guarantee access to its siblings.

```yaml
finish-args:
  - --share=ipc
  - --socket=wayland
  - --socket=fallback-x11
  - --device=dri
  - --filesystem=host
```

- [ ] Explain the permission in the submission and user documentation. It allows broad read/write access to
      host files subject to user permissions and [Flatpak exclusions](https://docs.flatpak.org/en/latest/sandbox-permissions.html).
      Browsing needs directory access. Trash and permanent deletion also need write access. Keep network access off.
- [ ] Verify the existing Linux folder enumeration before changing C++. Open a single middle image from Dolphin
      and Nautilus in a folder outside Pictures. Confirm previous/next ordering and slideshow without another prompt.
      Repeat on removable storage. Test Trash separately and add specific Trash or GVfs permissions only if needed.
- [ ] For extended compatibility, repeat the single-image navigation and removable storage checks in Nemo
      (Cinnamon), Thunar (Xfce) and PCManFM-Qt (LXQt). Record any differences from Dolphin and Nautilus
      without blocking release.
- [ ] With access restricted to one file, keep that image viewable and offer the existing Open Folder dialog
      for browsing. Verify that a failed Trash operation never silently becomes permanent deletion.
- [ ] Verify settings and custom ICC profiles across restarts and upgrades. Document Flatpak's per-app XDG paths
      and how they differ from a native install.

### 2. Arch Linux via AUR

- [ ] Package the tagged source as `imgvw`. Declare build and runtime dependencies, verify the source checksum,
      run CTest in `check()` and stage the CMake install under `$pkgdir/usr` using `DESTDIR` and prefix `/usr`.
- [ ] Build in a clean Arch chroot, run namcap, install with pacman and verify upgrades and removal.
      Generate `.SRCINFO` with `makepkg --printsrcinfo` and publish the reviewed recipe to the AUR.

### 3. Ubuntu and Debian via DEB

- [ ] Select supported releases by checking GTK and libheif versions and HEVC availability in each archive.
      Document unsupported releases and point users to Flatpak when dependencies are unavailable.
- [ ] Stage `packaging/linux/debian/` as `debian/` in a clean source tree. Use debhelper and CMake, derive shared
      library dependencies and build separately for each supported suite. Run Lintian and test with APT.
- [ ] Publish suite-labelled DEBs and checksums on GitHub Releases. Add a Launchpad PPA for Ubuntu updates
      after validating the source package and establishing a maintenance process.

### 4. Fedora via RPM

- [ ] Write an RPM spec using Fedora CMake macros, system libraries and CTest in `%check`. Verify actual HEIC
      decoding with the target repositories and document any codec limitations before advertising support.
- [ ] Build in clean Mock environments, run rpmlint and test installation, upgrades and removal with DNF.
      Publish through Fedora COPR and document the repository and supported releases.

## Release checks for each channel

- [ ] Add independent GitHub Actions jobs as each recipe lands. Build from a tagged source archive with a verified
      checksum. Test candidates before publishing and keep the Windows release workflow functional independently.
- [ ] Install the actual package on a clean target without development packages. Cover Wayland and X11, terminal
      launch, file associations, folders with spaces, rapid navigation, F9 and multi-monitor playback.
- [ ] Verify JPEG orientation, PNG alpha, HEIC, BMP, GIF, TIFF, ICO, ICC conversion and the embedded CMYK fallback.
      Exercise Trash and permanent deletion on disposable files, low-space fallback and cache cleanup.
- [ ] Record package size and cold startup time against the native build. Check for leaked build paths, missing
      shared libraries and loader failures. Test updates, settings persistence and uninstallation.
- [ ] Inventory bundled components, licenses and sources. For any static LGPL dependencies, extend and test the
      [relinking instructions](../../README.md#relinking-lgpl-libraries) with modified libheif and libde265.
      Track security updates for bundled dependencies and rebuild affected packages.
- [ ] Document installation, updates, permissions, limitations and removal for each published channel. Verify
      the published artifact or recipe against the tested version.

## Deferred formats

- **AppImage** — Revisit for single-file downloads. Evaluate a separate `linux-portable` preset, a tested glibc
  baseline, static codecs and C++ runtime, and bundled GTK libraries, schemas and loaders. Verify relocation,
  FUSE-free extraction, optional desktop integration and LGPL relinking before shipping.
- **Snap** — Revisit for Ubuntu Store demand. Test strict confinement, home and removable-media access,
  single-file navigation and Trash before committing to another sandboxed build.
- **Other channels** — Consider additional distro repositories, architectures and binary archives when demand
  and maintenance capacity justify them.
