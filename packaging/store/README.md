# Microsoft Store package

This directory contains the source files for the x86/x64 MSIX bundle submitted to Partner Center. Generated packages
are written to `out/` and are ignored by Git.

## Build an upload bundle

In normal releases, `.github/workflows/release.yml` cross-compiles both `x86` and `x64` release executables on Linux,
runs the Windows test suites on `windows-latest`, executes `scripts/build-store-package.ps1` with the preinstalled
Windows SDK, and publishes the `.msixbundle` as the `imgvw-store-package` workflow artifact for manual upload to
Partner Center.

To build the upload bundle manually on Windows instead, place the release executables at `bin\x86\ImgVw.exe` and
`bin\x64\ImgVw.exe` (or pass `-X86Binary` and `-X64Binary`), then run:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build-store-package.ps1
```

The script contains the public identity assigned under **Partner Center > Product management > Product identity**:

- Package/Identity/Name: `Marc-AndrCt.ImgVw`
- Package/Identity/Publisher: `CN=B2B17E87-E414-4595-A511-7C4778B76C22`
- Package/Properties/PublisherDisplayName: `Marc-André Côté`

These values identify the Store product and must remain stable across updates. They are not credentials or signing
secrets.

The script reads the version from `resources/ImgVw.rc`, converts it to the required four-part MSIX version, verifies
the version embedded in both executables, stages `ImgVw.exe`, `LICENSE.md`, and the icon assets, generates
`resources.pri` with `MakePri.exe`, validates each manifest with `MakeAppx.exe`, and produces:

- `out/ImgVw_<version>_x86.msix`
- `out/ImgVw_<version>_x64.msix`
- `out/ImgVw_<version>.msixbundle`
- `out/SHA256SUMS.txt`

Upload the `.msixbundle` in the **Packages** section of the Partner Center submission. The Store applies its production
signature after certification. The unsigned bundle is expected not to install directly; local installation testing
requires signing it with a certificate whose subject matches `Publisher`.

The Store package supports Windows 10 version 1809 (build 17763) and later. This packaging-only minimum does not alter
the portable executable's Windows XP compatibility target.

The package registers the `ImgVw.exe` app execution alias, allowing it to be launched from a terminal with an optional
image or folder path. Windows manages the alias and removes it on uninstall. It can be enabled or disabled in Windows
Settings under App execution aliases. Command lookup also depends on the user's WindowsApps directory being in PATH and
may select another installation if it appears earlier in PATH.

`Assets/` includes the complete target-size family for `Square44x44Logo.png`: 16, 20, 24, 30, 32, 36, 40, 48, 60,
64, 72, 80, 96, and 256 pixels, each with default, `unplated`, and `lightunplated` variants. Windows resolves these
qualified resources through the package's `resources.pri` index for Start and taskbar surfaces; keep all variants in
sync with `resources/ImgVw.svg` when changing the application icon.

`priconfig.xml` indexes the asset filenames and their `targetsize`/`altform` qualifiers into one resource index per
architecture package. Copying qualified PNGs without this index leaves Windows unable to select the unplated icons,
which can result in an accent-coloured taskbar backplate even with `BackgroundColor="transparent"` in the manifest.
Both `MakePri.exe` and `MakeAppx.exe` must be installed in the same Windows SDK tool directory.

Index from the package root (`startIndexAt="\"`) to preserve `Assets/` in logical resource names. Starting at `Assets`
flattens the index to `Files/Square44x44Logo.png`, which does not match the manifest's
`Files/Assets/Square44x44Logo.png` lookup. The build runs `scripts/test-store-icon-resources.ps1` against a detailed PRI
dump before packaging; it verifies every manifest logo URI and each shipped AppList variant's path and qualifiers.
The diagnostic dumps remain in the output directory as `x86-resources.xml` and `x64-resources.xml`.

## Submission metadata

Use `docs/store_listing_en-us.md` and `docs/store_listing_fr.md` as the canonical Partner Center listing and update
text. Review their descriptions, product features, What's new sections, and screenshot captions for every Store release.
Keep the What's new text consistent with the corresponding release section in `CHANGELOG.md` before uploading the bundle.
