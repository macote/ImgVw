![](resources/ImgVw.svg)

ImgVw is a simple, fast and portable image viewer for Windows and Linux.

[![Get it from Microsoft](https://get.microsoft.com/images/en-us%20dark.svg)](https://apps.microsoft.com/detail/9MV2QV7D9RGF?referrer=appbadge&mode=full)

## Features

- Fast display caching
- Copy and run directly, or use the optional PowerShell installer
- Open an image or folder from the start screen, context menu, or drag and drop
- Open renamed or extensionless images directly. Folder scans use filename extensions. If a file fails to open,
  you can still navigate to the next image.
- Auto-rotate images based on EXIF information
- JPEG, JPG and JPE viewing with automatic EXIF orientation, embedded RGB, grayscale and CMYK ICC profiles,
  and a fallback profile for untagged CMYK images
- HEIF and HEIC viewing with embedded RGB profiles, transparency, cropping, rotation and mirroring
- Color-managed PNG viewing with transparency over black and smooth scaling along transparent edges
- BMP, GIF, TIFF, BigTIFF and ICO viewing. GIFs open on the first frame, TIFFs on the first page,
  and icons at the largest decodable size.
- Regular and random slideshows, including multi-monitor playback
- Drag the viewer between monitors with monitor-aware placement and edge snapping
- English and Canadian French interface
- Works on Linux (GTK4) and Windows XP and later

## Usage

Pass a file or folder as an argument, or launch ImgVw without arguments and choose an image or folder from the start
screen. You can also change to a different image or folder from the right-click menu while viewing, or drag one image
or folder into the window.

Open the context menu and choose **Language** to select **System**, **English**, or **Français**. The change applies
immediately and is saved for future launches. **System** uses Canadian French for French display languages
and English otherwise. The desktop controls the language of native dialog buttons and shell prompts.
Linux saves this choice in the same settings file as the slideshow interval.

|            Shortcut             | Description                                    |
| :-----------------------------: | :--------------------------------------------- |
|  Left Arrow \| Mouse Wheel Up   | Browse backward                                |
| Right Arrow \| Mouse Wheel Down | Browse forward                                 |
|              Home               | Go to first                                    |
|               End               | Go to last                                     |
|               F1                | About                                          |
|            Ctrl + O             | Open image                                     |
|        Ctrl + Shift + O         | Open folder                                    |
|               F3                | Toggle slideshow                               |
|               F4                | Toggle slideshow (random mode)                 |
|               F5                | Toggle slideshow on all monitors               |
|               F6                | Toggle slideshow on all monitors (random mode) |
|               F7                | Increase slideshow speed                       |
|               F8                | Decrease slideshow speed                       |
|               F9                | Add images found in subfolders                 |
|               F11               | Select default CMYK ICC profile                |
|               F12               | Use the built-in CMYK ICC profile              |
|           Ctrl + Alt            | Display diagnostics                            |
|             Delete              | Request Trash or the Windows Recycle Bin       |
|         Shift + Delete          | Confirm permanent deletion                     |
|              Space              | Toggle persistent current file path overlay    |
|             Escape              | Exit                                           |

Delete acts on the displayed image. Linux leaves the file in place if Trash is unavailable. Windows requests
the Recycle Bin and leaves shell warnings enabled. Check the shell prompt on drives without recycling.
Shift + Delete shows the file path with Cancel selected by default. Successful removal stops playback
and selects the next image, or the previous one at the end. Removing the only image closes the viewer once
the folder scan is complete.

Press Space to show the current file path, image dimensions and file size when available. Press Space again to
hide them. The overlay follows the image as you browse or play a slideshow. In a multi-monitor show, Space on any
display toggles all captions, each with its own image details. On the welcome and empty-folder screens, Space
activates the focused button.

ImgVw loads the displayed image first and preloads nearby images in both directions, continuing through the folder while
space permits. Linux keeps one of its background workers available for navigation so browsing stays responsive. Both
platforms check for a 500 MiB free-space reserve before caching speculative images. Linux can display an image from
memory if the temporary cache is unavailable.

Hold Ctrl + Alt in either order to show diagnostics on every display. The folder position and file details
belong to the image on that display. The slideshow row shows the shared playback position and interval.
The cache rows show readiness, loading, queued work, errors and storage by resolution. Linux also shows cache
hits, preload activity and the free space seen at the last cache capacity check. The average time measures
successful decodes on Linux and successful image loads on Windows.

Releasing the shortcut or leaving the viewer hides diagnostics. Showing diagnostics clears the persistent path
toggle. Press Space to show paths again.

F3 plays from the current image in order and wraps to the first image. F4 shuffles the images, showing each once
per cycle. Navigating manually during random playback starts a fresh cycle from the selected image. Press the active
shortcut again to stop or the other shortcut to switch modes. With one image, playback waits for another to appear
in the current scan or an F9 search.

With two or more displays, F5 plays in order and F6 shuffles across monitors. The current image stays on the
main display when playback starts. Each interval advances one display in turn. Scroll over a display to advance
it directly. When every image is already visible, the images rotate together. Closing a secondary window keeps
playback running while at least two displays remain in the show.

F7 shortens the slide interval and F8 lengthens it in 125 ms steps, from 125 ms to 10 seconds. The default is
1.75 seconds. You can adjust the interval before starting playback. During a show, changing speed starts a fresh
countdown once all slides are ready. All monitors in a show share the same interval.

ImgVw saves the interval on normal exit. Windows uses `HKCU\Software\ImgVw` under `SlideShowIntervalMs` (DWORD).
Linux uses `$XDG_CONFIG_HOME/imgvw/settings.ini`, normally `~/.config/imgvw/settings.ini`. Independent Linux windows
keep their own speeds. The last speed you change becomes the default for new windows and the next launch.

**F11** chooses a fallback CMYK profile. Select an ICC or ICM file up to 16 MiB that can convert CMYK to sRGB.
ImgVw saves a copy, so the original file can be moved. **F12** removes the saved copy and restores the bundled
CGATS21 CRPC5 profile. Both commands refresh the current images and slideshow cache. A usable embedded
CMYK profile always takes precedence. Cancelling the picker or choosing an invalid profile keeps the previous
setting.

Language changes are saved immediately. The language codes are `system`, `en` and `fr`. Neither platform saves
the window size. Linux stores a custom CMYK profile as `default.icc` beside `settings.ini`. A relative
`XDG_CONFIG_HOME` falls back to `~/.config`. Flatpak keeps these files under
`~/.var/app/io.github.macote.ImgVw/config/imgvw/` by default.

## Installation

### Linux

Flathub (`io.github.macote.ImgVw`) and AUR (`imgvw`) packages are prepared in `packaging/linux/` and will be linked
here once published. The Flatpak manifest requests `--filesystem=host` without network access so ImgVw can browse
sibling images and move files to Trash outside `Pictures`, including on removable drives.

#### Linux desktop integration

The native CMake install includes the application launcher, icon, AppStream metadata and a Dolphin folder action.
Select ImgVw from Open With to browse a photo and its siblings. In Dolphin, use **Browse Images with ImgVw**
on a local folder. The installer leaves default file associations alone.

Set `CMAKE_INSTALL_PREFIX` when configuring the build so the launcher points to the installed executable.
For packages with `imgvw` on PATH, use `-DIMGVW_DESKTOP_EXEC=imgvw`. To omit the Dolphin action, configure
with `-DIMGVW_INSTALL_KDE_SERVICEMENU=OFF`. The Flatpak manifest already does this.

### Windows

ImgVw can still be copied and run directly. To install the latest release for the current user, run:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -Command "irm https://github.com/macote/ImgVw/releases/latest/download/install-imgvw.ps1 | iex"
```

The installer checks the latest GitHub release, selects the x64 build on 64-bit Windows or the x86 build otherwise,
installs it as `ImgVw.exe` under `%LOCALAPPDATA%\Programs\ImgVw`, adds that directory to the user `PATH`, and registers
ImgVw in Explorer's Open With menu for supported image files and folders. It does not take over default image
associations. Run the install command again to upgrade an older install to the latest release. The install also appears
in Windows Settings > Apps.

Uninstall from Windows Settings > Apps > Installed apps (or Apps & features) > ImgVw > Uninstall.

If Settings is unavailable, uninstall with:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -Command "& ([scriptblock]::Create((irm https://github.com/macote/ImgVw/releases/latest/download/install-imgvw.ps1))) -Action Uninstall"
```

From an extracted release archive, run the local script instead:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\install-imgvw.ps1
```

## 3rd-party libraries

ImgVw uses the following libraries:

- [libtiff](https://libtiff.gitlab.io/libtiff/) including LZW software developed by the University of California, Berkeley
- [libpng](https://github.com/pnggroup/libpng) and [zlib](https://github.com/madler/zlib)
- [libjpeg-turbo](https://github.com/libjpeg-turbo/libjpeg-turbo)
- [libheif](https://github.com/strukturag/libheif)
- [libde265](https://github.com/strukturag/libde265)
- [Little-CMS](https://github.com/mm2/Little-CMS)

ImgVw includes the unchanged
[CGATS21 CRPC5](https://registry.color.org/profile-registry/CGATS21_CRPC5) profile as a generic fallback for untagged
CMYK JPEG files. It is an approximate viewing default, not an exact representation of every printing condition.

## Builds

ImgVw uses CMake (`CMakeLists.txt` and `CMakePresets.json`) for Linux and Windows builds. Windows builds use MinGW-w64
with static C++, winpthreads and third-party library linking so no Visual C++ redistributable package is required. `x86`
preserves Windows XP SP3 compatibility (`msvcrt.dll`), and `x64` is recommended for large images or large folders.

For x86 and x64, use MinGW-w64 targeting **MSVCRT** for both ImgVw and its dependencies.
Windows supplies `msvcrt.dll`, so users can run the executable without installing a runtime. The
`-static` option leaves the system C runtime dynamically linked. A UCRT toolchain produces imports
that Windows XP does not provide. When switching runtimes, use fresh build directories and a new
dependency prefix. Verify the final executable with the PE import check below.

CI and release builds require NASM for libjpeg-turbo and check the installed archive for SIMD objects,
including when restoring cached libraries. Both builds check executable imports against a list of Windows
system DLLs. The x86 build also checks the XP subsystem version and imports of newer Windows functions.
Some older MinGW-w64 builds of winpthreads import `GetTickCount64` directly. The
[Windows build action](.github/actions/build-windows/action.yml) selects the verified static winpthreads
archives from MinGW-w64 12 for x86. Use the same archives and linker search path if the local XP check
reports this import.

Linux builds require libtiff 4.5 or newer and GdkPixbuf with BMP and GIF loaders.

### Cross-compiling Windows builds on Linux (also used by GitHub Actions CI)

Install `cmake`, `ninja`, `mingw-w64`, `nasm`, and `binutils`, then build the pinned static dependencies and ImgVw for
`x86` or `x64`:

```sh
cmake -S cmake/deps -B artifacts/deps-build/windows-x86 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/toolchains/mingw-w64-x86.cmake" \
  -DIMGVW_DEPS_REQUIRE_SIMD=ON \
  -DIMGVW_DEPS_PREFIX="$PWD/artifacts/deps/windows-x86"
cmake --build artifacts/deps-build/windows-x86 --parallel

cmake --preset windows-x86-cross
cmake --build artifacts/windows-x86 --parallel
python3 scripts/check-windows-xp-imports.py artifacts/windows-x86/ImgVw.exe --arch x86
```

Repeat with `windows-x64` / `mingw-w64-x64.cmake` / `windows-x64-cross` for the 64-bit Windows build.

### Building manually on Windows (without MSYS2 or Visual Studio)

Install CMake, Ninja, a standalone MinGW-w64 toolchain (such as WinLibs) on `PATH`, and NASM, then run:

```powershell
cmake -S cmake/deps -B artifacts/deps-build/windows-native -G Ninja `
  -DIMGVW_DEPS_PREFIX="$PWD\artifacts\deps\windows-native"
cmake --build artifacts/deps-build/windows-native --parallel

cmake --preset windows-native-mingw
cmake --build artifacts/windows-native --parallel
ctest --test-dir artifacts/windows-native --output-on-failure
```

### Release and Microsoft Store packaging

Tagging a release (`v*`) or triggering `.github/workflows/release.yml` manually builds and tests both `x86` and `x64`
Windows executables, verifies the `x86` PE import table for Windows XP compatibility, packages the Microsoft Store
`.msixbundle` on `windows-latest` via `scripts/build-store-package.ps1`, and uploads the Store bundle as a workflow
artifact ready for manual upload in Partner Center.

## Relinking LGPL Libraries

Release binaries statically link `libheif` and `libde265`. To relink ImgVw with modified versions of those libraries,
use the source archive for the exact ImgVw release, rebuild the static dependency prefix with `cmake/deps/`, and then
rebuild ImgVw.

`cmake/deps/CMakeLists.txt` pins these exact release archives:

- libheif 1.23.0:
  `https://github.com/strukturag/libheif/releases/download/v1.23.0/libheif-1.23.0.tar.gz`
  SHA-256: `4c9182b18897617182eed12ab5eb9f9d855b3aa3a736d6bdb31abc034ec7d393`
- libde265 1.1.1:
  `https://github.com/strukturag/libde265/releases/download/v1.1.1/libde265-1.1.1.tar.gz`
  SHA-256: `fd48a927e94ed74fc7ce8829d222b9d8599fcbfe8b6448ba66705babc56ab219`

To relink against modified `libheif` and `libde265` source trees (on Linux cross-build or native Windows MinGW-w64),
pass the local source directories to `cmake/deps/`:

```sh
cmake -S cmake/deps -B artifacts/deps-build/windows-x64 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/toolchains/mingw-w64-x64.cmake" \
  -DIMGVW_DEPS_PREFIX="$PWD/artifacts/deps/windows-x64" \
  -DIMGVW_LIBHEIF_SOURCE_DIR=/path/to/libheif-1.23.0 \
  -DIMGVW_LIBDE265_SOURCE_DIR=/path/to/libde265-1.1.1
cmake --build artifacts/deps-build/windows-x64 --parallel

cmake --preset windows-x64-cross
cmake --build artifacts/windows-x64 --parallel
```

Omit `-DCMAKE_TOOLCHAIN_FILE=...` and use `--preset windows-native-mingw` when relinking directly on Windows.

## License

ImgVw’s own source code is MIT-licensed. Bundled third-party components are distributed under their respective licenses; see LICENSE.md.
