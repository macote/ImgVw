# Linux 1.14 release and publishing checklist

**Active · First Linux release · x86-64 · Flathub first, then AUR**

Finish the sandbox checks below and run a clean Arch package build. Both recipes exist. Neither channel has
been submitted. Keep the application ID `io.github.macote.ImgVw`. The [distribution plan](linux_portable_distribution_plan.md)
tracks DEB and RPM as later channels. See the [parity audit](linux_feature_parity_plan.md) for desktop acceptance tests.

## Evidence at `9e3336a`

| Check | Result | Remaining work |
| --- | --- | --- |
| [Hosted CI](https://github.com/macote/ImgVw/actions/runs/51473339577) | Linux GTK4, both MinGW builds and both native Windows test jobs passed. | Repeat on the final candidate. CI does not install and test either Linux package. |
| [Artifact-only rehearsal](https://github.com/macote/ImgVw/actions/runs/51473424199) | The isolated branch used the same sources with publishing removed. Both portable executables matched their MSIX copies. Package checksums passed. Both builds used MSVCRT and NASM JPEG SIMD. The x86 XP import check passed. | The bundle still reports **1.13.0.0**. Repeat after the version bump. Actual XP execution and Store certification remain separate checks. |
| Native Arch | A clean `git archive` of the commit built with the PKGBUILD CMake settings, system libheif 1.23.7 and libde265 1.1.3. All 16 tests passed. Staged desktop entry, Dolphin action, SVG and metadata installed under `/usr`. | The earlier makepkg snapshot used `-d`. Verify dependency resolution in a clean chroot and test the installed package. |
| Desktop metadata | Desktop validation passed. Offline pedantic AppStream validation reported the mixed-case ID and missing release information. | Add screenshots and release data. Check the final metadata with Flathub's linter. |
| Flatpak | The GNOME 51 manifest parsed in an earlier check. A staged CMake install exported `Exec=imgvw %F` and omitted the native Dolphin service menu. | Build, lint, install and exercise the sandbox. A staged install alone cannot verify permissions. |

## 1. Test both recipes before tagging

### Flatpak — resume here

The local x86-64 test environment has Flathub, GNOME Platform and SDK 51, and org.flatpak.Builder
installed per user. Flatpak 1.18.6 and flatpak-builder 1.4.12 were used. The installed host helper for
this session is `/tmp/tmp.RrLiK8V5H2/usr/bin/flatpak-builder`. Install flatpak-builder if it is gone.
The [development manifest](../../packaging/linux/flatpak/io.github.macote.ImgVw.yml) passed manifest lint.
AppStream lint initially failed on missing releases. A development entry for snapshot `9e3336a`
passed revalidation. Replace it with the actual 1.14 release version and date before tagging.

**Local run state** — Start in the checkout root. Inspect `artifacts/flatpak-check/build.log` before restarting.
The first run built both codec libraries but strict Builder rejected the source path outside the manifest
directory. The staged retry below keeps the app and dependencies sandboxed. FUSE mounts were denied on this
host, so the build disables the optional rofiles optimization. Both pinned downloads are cached under
`state/downloads`. Leave that cache in place. Local artifacts and test harnesses are ignored by Git.

```bash
app=io.github.macote.ImgVw
d="$PWD/artifacts/flatpak-check"
manifest="packaging/linux/flatpak/$app.yml"
mkdir -p "$d"
# Use a fresh tracked-file snapshot including local edits. Keep build output outside the snapshot.
snapshot=$(mktemp -d "$d/source.XXXXXX")
git ls-files -z | tar --null -T - -cf - | tar -xf - -C "$snapshot"
sed "s|path: ../../..|path: ${snapshot##*/}|" "$manifest" > "$d/$app.yml"
# Only necessary on a cold cache.
flatpak-builder --state-dir="$d/state" --download-only "$d/build" "$d/$app.yml"
flatpak-builder --jobs=7 --disable-rofiles-fuse --state-dir="$d/state" --force-clean --user \
  --disable-download --sandbox --install --repo="$d/repo" "$d/build" "$d/$app.yml" >"$d/build.log" 2>&1
tail -30 "$d/build.log"
flatpak info --user "$app"
flatpak run --user --command=flatpak-builder-lint org.flatpak.Builder manifest "$d/$app.yml"
flatpak run --user --command=flatpak-builder-lint org.flatpak.Builder appstream "packaging/linux/$app.metainfo.xml"
flatpak run --user --command=flatpak-builder-lint org.flatpak.Builder repo "$d/repo"
flatpak run --user "$app"
```

The current snapshot uses `$d/source`. A local watcher starts `bash "$d/verify.sh"` on first install.
Check `lint-*.rc`, `lint-*.log`, `gui.log` and screenshots in the run directory. The temporary GUI harness
uses an isolated Xvfb display recorded in `display` and `xpid`. It exercises startup, F1, sibling navigation,
Space, F3/F4, F9 and image fixtures. Confirm the test server is still active before reusing the harness.
The isolated KWin virtual compositor uses socket `imgvw-ci-wayland`. Test Wayland separately.
Never run simulated keystrokes on the normal desktop. Use only disposable images for deletion tests.

- [ ] Check the test output, exported icon, desktop entry, MIME types and AppStream listing. Record any
      lint findings specific to the local `type: dir` source and repeat with the final archive.
- [ ] Confirm HEVC decoding with a real HEIC file, plus BMP, GIF, TIFF, ICO, JPEG EXIF, PNG transparency,
      embedded ICC and the bundled CMYK fallback. Check the bundled codec licenses and redistribution terms.
- [ ] Keep network access off. Review the broad `--filesystem=host` grant against sibling navigation,
      removable media and write access for Trash and deletion. Document why it is needed and test the
      restricted single-file case. Verify settings and custom profiles under `~/.var/app/io.github.macote.ImgVw/`.

### Arch

- [ ] Check the availability of the `imgvw` package name and confirm the dependencies in the
      [PKGBUILD](../../packaging/linux/arch/PKGBUILD), including libheif ≥ 1.23.0 and working HEVC decoding.
- [ ] For a rehearsal use a temporary recipe copy with a local `git archive --prefix=ImgVw-1.14/ HEAD`
      tarball and its own checksum. Keep the release placeholder in the tracked recipe until tagging.
- [ ] Build with `pkgctl build` in a clean Arch chroot with dependency checks enabled. Confirm `check()`
      runs CTest. Run `namcap` on the recipe and built package. Test installation, Dolphin integration,
      desktop launch, associations, upgrades, settings retention and removal in a disposable environment.

### Installed desktop checks

- [ ] Test both packages on Wayland and X11 with clean and migrated profiles. Open a middle image
      outside Pictures from Dolphin and Nautilus and navigate siblings. Repeat on removable storage.
- [ ] Use disposable files to check Trash, cancellation, permanent deletion, inaccessible paths and
      replacement of the selected file. Verify failure never silently escalates to permanent deletion.
- [ ] Exercise F9, large-folder preloading, low disk space and shutdown. During F5/F6 change one monitor's
      resolution and scaling, return to the original mode and check cache reuse in Ctrl+Alt diagnostics.
      Verify physical monitor removal separately. Record results and screenshots in the parity audit.

## 2. Freeze the candidate and rehearse the release

- [ ] Capture real GTK screenshots using redistributable images. Add stable URLs and the confirmed release
      date to [AppStream](../../packaging/linux/io.github.macote.ImgVw.metainfo.xml). Validate again.

```bash
desktop-file-validate artifacts/linux/io.github.macote.ImgVw.desktop
appstreamcli validate --pedantic packaging/linux/io.github.macote.ImgVw.metainfo.xml
```

- [ ] Coordinate the `v1.14` tag and Arch `pkgver=1.14` with project version `1.14.0`. Update
      `CMakeLists.txt`, numeric and string versions in `resources/ImgVw.rc`, both About labels in
      `resources/lang/{en,fr}.rc2` and `resources/application.manifest`. Preserve resource encodings and CRLF.
      Verify both localized About dialogs and Store package version `1.14.0.0`.
- [ ] Update `CHANGELOG.md`, the Windows-only README introduction, full-folder preload description and
      installation guidance. Record accepted desktop differences, permissions and release-specific license
      and relinking materials. Keep unpublished channel instructions clearly labelled.
- [ ] Merge the reviewed candidate and [release workflow](../../.github/workflows/release.yml) into the
      default branch. Confirm CI passes. Run `gh workflow run release.yml --ref master -f release_tag=''`
      against the intended commit and verify both architectures, native tests, portable files and MSIX hashes.
      Manual dispatch was unavailable before the workflow reached the default branch.
- [ ] Confirm the exact release commit before tagging. **Pushing a v-prefixed tag or supplying a nonempty
      release tag enables GitHub publication.** The release workflow packages Windows builds. Flathub and
      AUR submissions are separate. Track Store submission in the [Store plan](store_publication_preflight_plan.md).

## 3. After the approved tag

Download the actual GitHub source archive once and use the same SHA-256 in both downstream recipes.
A local rehearsal archive can have different bytes.

```bash
url=https://github.com/macote/ImgVw/archive/refs/tags/v1.14.tar.gz
curl -fL "$url" -o ImgVw-1.14.tar.gz
sha256sum ImgVw-1.14.tar.gz
```

1. **Flathub** — Replace the entire local source block, including `path` and `skip`, with `type: archive`,
   the URL and `sha256`. Rebuild with downloads disabled after fetching sources. Repeat lint, installation
   and smoke tests. Review [Flathub requirements](https://docs.flathub.org/docs/for-app-authors/requirements)
   and follow the [submission guide](https://docs.flathub.org/docs/for-app-authors/submission).
   Submit the manifest against `flathub/flathub:new-pr`. For an x86-64-only launch include
   `flathub.json` with `{"only-arches": ["x86_64"]}`. Explain filesystem access and verify the published build.
2. **AUR** — Replace `REPLACE_WITH_RELEASE_SHA256`, verify sources with `makepkg --verifysource`, and
   repeat the chroot build, lint and installation tests. From the recipe directory run
   `makepkg --printsrcinfo > .SRCINFO`. Follow the [AUR submission guidelines](https://wiki.archlinux.org/title/AUR_submission_guidelines).
   Publish the reviewed `PKGBUILD` and matching `.SRCINFO` to `ssh://aur@aur.archlinux.org/imgvw.git`.
   Verify a fresh build from the published recipe.
3. Record public links, source checksum, tested package versions and upgrade results. Update README
   installation, update and removal instructions. Add independent package validation jobs for future releases.
