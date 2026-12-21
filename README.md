![](resources/ImgVw.svg)

ImgVw is a simple, fast and portable image viewer for Windows.

[![Get it from Microsoft](https://get.microsoft.com/images/en-us%20dark.svg)](https://apps.microsoft.com/detail/9MV2QV7D9RGF?referrer=appbadge&mode=full)

## Features

- Fast display caching
- Copy and run directly, or use the optional PowerShell installer
- Open an image or folder from the start screen, context menu, or drag and drop
- Auto-rotate images based on EXIF information
- Embedded and fallback ICC color management for CMYK JPEG images
- Regular and random slideshows, including multi-monitor playback
- Drag the viewer between monitors with monitor-aware placement and edge snapping
- English and Canadian French interface
- Works on Windows XP and later

## Usage

Pass a file or folder as an argument, or launch ImgVw without arguments and choose an image or folder from the start
screen. You can also change to a different image or folder from the right-click menu while viewing, or drag one image
or folder into the window.

Open the context menu and choose **Language** to select **System**, **English**, or **Français**. The change applies
immediately and is saved for future launches. **System** uses Canadian French for any French Windows display language
and English for other display languages. Windows controls the language of its own dialog buttons and shell prompts.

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
|             Delete              | Move to recycle bin if possible or delete      |
|         Shift + Delete          | Delete                                         |
|              Space              | Toggle persistent current file path overlay    |
|             Escape              | Exit                                           |

Space shows the current file path persistently as images change. In multi-monitor slideshow mode, each monitor shows
the path for its own image. Holding Ctrl + Alt temporarily shows diagnostics on every monitor and clears the persistent
file path toggle; releasing the keys hides the diagnostics without restoring the path overlay.

ImgVw remembers the slideshow speed selected with F7 and F8 on normal exit. Windows stores the interval in
`HKCU\Software\ImgVw` as `SlideShowIntervalMs` (DWORD). Linux uses `$XDG_CONFIG_HOME/imgvw/settings.ini`,
normally `~/.config/imgvw/settings.ini`. Both default to 1.75 seconds and leave window size unsaved.

## Installation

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

- [libjpeg-turbo](https://github.com/libjpeg-turbo/libjpeg-turbo)
- [libheif](https://github.com/strukturag/libheif)
- [libde265](https://github.com/strukturag/libde265)
- [Little-CMS](https://github.com/mm2/Little-CMS)

ImgVw includes the unchanged
[CGATS21 CRPC5](https://registry.color.org/profile-registry/CGATS21_CRPC5) profile as a generic fallback for untagged
CMYK JPEG files. It is an approximate viewing default, not an exact representation of every printing condition.

## Builds

ImgVw uses CMake (`CMakeLists.txt` and `CMakePresets.json`) for Linux and Windows builds. Windows builds use MinGW-w64
with static C++/runtime and third-party library linking so no Visual C++ redistributable package is required. `x86`
preserves Windows XP SP3 compatibility (`msvcrt.dll`), and `x64` is recommended for large images or large folders.

### Cross-compiling Windows builds on Linux (also used by GitHub Actions CI)

Install `cmake`, `ninja`, `mingw-w64`, `nasm`, and `binutils`, then build the pinned static dependencies and ImgVw for
`x86` or `x64`:

```sh
cmake -S cmake/deps -B artifacts/deps-build/windows-x86 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/toolchains/mingw-w64-x86.cmake" \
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
