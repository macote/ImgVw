# Native Linux GTK4 Frontend Plan

Date: 2026-07-27

## Status

**In progress on Arch Linux.** Linux takes priority over macOS. The GTK4 prototype opens JPEG, PNG, HEIF/HEIC,
BMP, GIF, TIFF and ICO files from the command line, a file chooser or drag and drop. It decodes on a worker thread and displays an immutable
BGR or RGBA frame. Decoders limit output to 67,108,864 pixels per image. JPEG honors EXIF orientation.
GdkPixbuf loads BMP, GIF, TIFF and ICO. GIF and TIFF display the first frame or page.
Folder scans are asynchronous and cancellable. Rapid navigation skips intermediate selections during a decode.
HEIF and HEIC files display the primary image with container transforms and alpha. Output is 8-bit RGBA.
Little CMS converts tagged RGB and grayscale JPEGs and PNGs, CMYK/YCCK JPEGs and HEIF images with embedded
RGB profiles to sRGB. Decoded frames are downscaled to the monitor's physical resolution (without upscaling),
preloaded in the background around the current selection, and stored in per-session temp files under
`$XDG_CACHE_HOME/imgvw` (normally `~/.cache/imgvw`) for read-only `mmap` display whenever free disk space stays
above 500 MiB; otherwise preloading pauses and the active image displays directly from memory. Keep the historical
GTK experiment on `codex/portable-core` as a reference only.

### Run on Arch

Install `base-devel`, `cmake`, `gtk4` (4.10 or later), `libjpeg-turbo`, `libpng`, `libheif`, `lcms2`,
`gdk-pixbuf2` and `glycin` for the additional image loaders.
The build uses GLib's `glib-compile-resources` to embed the fallback profile and its license. Arch provides
HEVC decoding through the `libde265` dependency of `libheif`. From the repository root run

```sh
cmake -S . -B artifacts/linux -DCMAKE_INSTALL_PREFIX="$HOME/.local"
cmake --build artifacts/linux --parallel
ctest --test-dir artifacts/linux --output-on-failure
./artifacts/linux/imgvw packaging/store/Assets/Square150x150Logo.png
```

To install `imgvw`, its desktop entry, Dolphin folder service menu, and icon to `~/.local` and associate supported image
types in your desktop file manager (such as Dolphin):

```sh
cmake --install artifacts/linux
update-desktop-database "$HOME/.local/share/applications"
gtk-update-icon-cache -f -t "$HOME/.local/share/icons/hicolor"
xdg-mime default com.macote.ImgVw.desktop image/jpeg image/png image/heif image/heic
kbuildsycoca6
```

Pass a directory to start at its first image, or pass a file to browse from that image. Each argument opens fullscreen
in its own window (including when double-clicking an image from a file manager). With no arguments, choose an image or
folder from the windowed start screen. The folder list includes
`.jpg`, `.jpeg`, `.jpe`, `.png`, `.heif` and `.heic` files regardless of extension case. Navigation stops at either end.

Drop one local image or folder onto the start screen or an open viewer window. A drop on any slideshow
monitor stops playback and opens the selection in the original window. Dropping multiple items or a remote
URL leaves the current selection unchanged.

| Shortcut | Action |
| --- | --- |
| Double-click image | Toggle windowed/fullscreen mode (single-monitor mode) |
| Drag fullscreen image | Move single-monitor fullscreen window to another monitor |
| Right-click, Menu key or Shift+F10 | Open the context menu |
| Hold Ctrl+Alt | Show cache size, hits, preload activity and decode timing |
| Ctrl+O | Open an image |
| Ctrl+Shift+O | Open a folder |
| Left / Right or wheel up / down | Previous / next image |
| Space | Toggle the current file path over the image |
| Home / End | First / last image |
| F3 | Toggle sequential slideshow |
| F4 | Toggle random slideshow |
| F5 | Toggle sequential slideshow on all monitors |
| F6 | Toggle random slideshow on all monitors |
| F7 / F8 | Speed up / slow down the slideshow by 125 ms per step |
| F9 | Include images from subfolders |
| F11 | Choose a default CMYK ICC profile |
| F12 | Restore the built-in CGATS21 CRPC5 profile |
| Delete | Move the displayed file to the desktop Trash |
| Shift+Delete | Confirm permanent deletion of the displayed file |
| Escape | Close the current window |

The context menu pauses playback while open. Its Slideshow submenu includes multi-monitor modes when
more than one monitor is connected. File operations target the image on the screen where you opened the menu.

PNG decoding preserves transparency and scales 16-bit samples to 8 bits before color conversion. A usable
RGB or grayscale `iCCP` profile up to 16 MiB takes priority. Otherwise the decoder honors `sRGB`, then
`gAMA` with `cHRM` primaries and white point. With gamma alone it assumes D65 and sRGB primaries. Untagged
images are treated as sRGB. Only one color conversion runs per image.

For HEIF/HEIC, a usable embedded RGB ICC profile of up to 16 MiB takes precedence over libheif's default
color conversion. ImgVw converts straight RGB to sRGB and keeps the alpha channel for compositing.
Missing, invalid or non-RGB profiles leave color conversion to libheif. F11 and F12 only affect CMYK JPEGs.

The Color Management submenu offers the same profile controls as F11 and F12. CMYK JPEGs use a usable embedded
profile first, then the saved default, then the bundled profile. F11 validates an ICC or ICM file of up to 16 MiB
and stores a copy at `$XDG_CONFIG_HOME/imgvw/default.icc` (normally `~/.config/imgvw/default.icc`). F12 removes
the saved copy. Both commands refresh open images. The fallback never applies to RGB or grayscale JPEGs.

Delete moves the file directly to Trash. If Trash is unavailable, the file stays in place. Shift+Delete
shows the full path and defaults to Cancel. A successful removal stops playback and selects the next image,
or the previous one if the last entry was removed. Removing the only image closes the window.

On normal exit, ImgVw saves the last selected slideshow interval and windowed size to
`$XDG_CONFIG_HOME/imgvw/settings.ini` (normally `~/.config/imgvw/settings.ini`). New windows inherit those preferences.
Opening files from the desktop or command line still starts fullscreen. No image history is saved.

Space toggles the path for the current window or slideshow. Each monitor shows its own path as images change.
New windows start with the path hidden. Holding Ctrl+Alt clears the path toggle and shows diagnostics across
the slideshow monitors. Releasing either key hides diagnostics and leaves paths off until Space is pressed again.
Both overlays use a half-transparent background and opaque text. Scrolling in either direction
advances the slide on the monitor under the pointer.

Slides advance 1.75 seconds after loading by default. F7 shortens the interval and F8 lengthens it, from
125 ms to 10 seconds. Each window keeps its speed across mode changes and shows the interval in its title
during playback.

F3 wraps from the last image to the first. F4 shuffles the list
and shows each image once per cycle. Press the same key to stop or the other key to switch modes.
Opening a new file or folder stops playback.

F5 and F6 open one fullscreen window per monitor. A shared timer advances one display at a time in turn.
F6 avoids images already on screen when another image is available. When all images fit on the monitors,
they rotate together. Keyboard controls work from any slideshow window. Press the same shortcut again
to return to the original window. A monitor configuration change stops multi-monitor playback.

F9 searches the opened folder or the opened file's parent, even when the top level has no images. You can
continue browsing during the scan. The viewer keeps the image selected when the scan finishes. It skips
unreadable subfolders and directory symlinks. Opening another file or folder resets recursive browsing.

## Goal

Deliver a native GTK4 Linux application that uses the same portable controller, browser, loader, cache, decoders, color
management, and immutable frames as Windows and macOS.

The application should support:

- opening an image or folder from the command line, desktop, dialog, or drag and drop;
- sequential and random navigation;
- recursive browsing;
- reload;
- sequential and random slideshows;
- current path and image-information display;
- JPEG, PNG, and HEIF through portable decoders;
- ICC profile selection and shared color policy;
- move to Trash and explicit permanent deletion;
- keyboard, mouse wheel, context-menu, and native application actions; and
- clean shutdown while enumeration or decoding is active.

## Non-Goals

The first Linux release does not require:

- pixel-identical Windows chrome;
- shared widget code;
- X11- or Wayland-specific code in the core;
- BMP, GIF, TIFF, or ICO before portable decoders are registered;
- animated playback;
- GPU image processing;
- a plugin ABI; or
- every Windows multi-monitor behavior before the primary single-window workflow is stable.

## Windows Non-Regression Gate

Linux work must remain additive to the shipping Win32 application.

For every Linux phase:

- keep Visual Studio projects/filters, the MSYS Makefile, and Windows test shards synchronized for shared sources;
- link GTK, GLib, GIO, and Linux/POSIX libraries only to Linux platform/frontend targets;
- never expose GTK/GLib objects, file descriptors, `dirent`, Linux byte paths, XDG locations, or desktop Trash details
  through shared or Windows headers;
- preserve Windows XP compile definitions, import behavior, and native fallbacks;
- preserve Win32 resources, accelerators, dialogs, shell integration, Recycle Bin behavior, GDI presentation, DPI, and
  multi-monitor behavior;
- preserve Windows GDI+ fallback formats until portable replacements are proven;
- preserve cloud-file consent gates when shared probing/loading code changes;
- run affected Windows test shards for every shared change; and
- complete the full Windows gate in `portable_core_foundation_plan.md` and
  `windows_native_frontend_migration_plan.md` before a shared phase exits.

Linux-only adapter or GTK changes still require confirming that Windows configuration excludes Linux sources and
dependencies. Shared path, decoder, browser, loader, cache, command, view-state, or CMake changes require the full
Windows build/test and XP-sensitive verification matrix.

## Required Core Entry Criteria

Begin substantial GTK behavior after:

- `imgvw_core` builds with GCC and Clang on Linux;
- `PlatformPath`, `ImageFrame`, `AppController`, `AppCommand`, and `AppViewState` are usable without Win32 or Apple
  exceptions;
- filesystem, settings, resources, file operations, task execution, clock, and UI dispatch have stable interfaces;
- browser, loader, cache, cancellation, and stale-result tests run headlessly;
- JPEG and HEIF publish portable frames; and
- native PNG is available or clearly tracked as a release blocker.

## Linux Platform Adapters

### Paths and Filesystem

Implement:

- lossless native-byte path identity;
- best-effort UTF-8 display text without rejecting non-UTF-8 names;
- file/folder inspection;
- asynchronous directory enumeration;
- read-only mappings or bounded reads;
- current and Pictures directories; and
- portable metadata and error mapping.

Do not expose `dirent`, file descriptors, `GFile`, or GLib strings to the core.

Ordering must follow the shared display policy while preserving case-sensitive native identity.

### Application Directories and Resources

Use:

- `XDG_CONFIG_HOME` with `~/.config` fallback;
- `XDG_CACHE_HOME` with `~/.cache` fallback;
- `XDG_DATA_HOME` with `~/.local/share` fallback;
- an appropriate runtime/temporary location; and
- installed resource lookup independent from the source tree.

Environment overrides must be absolute and validated. Store the bundled ICC fallback as a platform-neutral resource.

### Settings

Implement `ISettingsStore` without making the core depend on GSettings schemas. A small versioned file is acceptable if
it provides atomic writes, clear error results, and migration behavior.

### Trash and Delete

Use a maintained desktop Trash implementation that follows the freedesktop.org specification. Prefer a suitable GLib
or GIO API in the adapter. Permanent deletion remains a separate command and confirmation workflow.

Never emulate Trash by moving files into an ImgVw-owned directory.

### Dispatch, Timers, and Background Work

- schedule UI publication on the GLib main context;
- translate GTK/GLib timers into shared controller commands;
- use the shared task executor or a Linux implementation behind `ITaskExecutor`;
- preserve cancellation and bounded shutdown; and
- keep all GLib types out of core headers.

## GTK4 Frontend

### Application and Window

Create:

- `GtkApplication`;
- main image window;
- application and window actions;
- native open-file/open-folder dialogs;
- keyboard shortcuts and context menu;
- drag-and-drop input;
- desktop open-file activation; and
- lifecycle/shutdown adaptation.

### Frame Presentation

Convert or wrap each completed immutable `ImageFrame` once into a retained `GdkTexture` or Cairo-compatible
presentation object. Do not copy pixels on every draw and do not decode or wait for workers in paint callbacks.

Handle:

- aspect-fit without unintended upscaling;
- resize and scale-factor changes;
- alpha and color semantics;
- loading, empty, and error states; and
- frame lifetime across asynchronous state changes.

### Interaction and Features

Map native input to shared commands:

- previous/next/first/last/random;
- open image/folder and recursive browsing;
- slideshow modes and interval changes;
- reload;
- path and image-information visibility;
- ICC profile selection;
- Trash and permanent delete; and
- quit.

Use GTK accessibility roles, labels, focus behavior, and native shortcuts. Match navigation semantics, not Windows
widget layout.

## Build and Packaging

Add CMake targets:

```text
imgvw_platform_linux
imgvw_linux_platform_tests
imgvw_ui_gtk
imgvw_linux
```

Build rules:

- discover GTK4 through `pkg-config`;
- keep GTK/GLib linked only to Linux targets;
- build `imgvw_core` unchanged;
- start with distribution development packages;
- pin documented minimum dependency versions; and
- keep release packaging separate from the Windows build.

Evaluate AppImage, Flatpak, and native packages only after the application works from an installed prefix. Packaging
must include icons, desktop metadata, MIME associations, licenses, and LGPL source/relink materials.

## Implementation Phases

### Phase 1: Linux Core and Contract Build

1. Add Linux GCC/Clang CMake jobs.
2. Run portable core and decoder tests.
3. Add path, directory, mapping, resource, settings, and dispatch adapters.
4. Run shared platform contract tests.
5. Add ASan and UBSan jobs.

Exit condition: a headless controller opens a directory, navigates, decodes, and publishes frames on Linux.

Windows gate: shared service and decoder changes pass the full Windows build, tests, image regression, and XP matrix.

### Phase 2: GTK Application Foundation

1. Add `GtkApplication`, window, actions, and lifecycle.
2. Connect `AppController`.
3. Present empty/loading/error states.
4. Handle desktop and command-line open requests.
5. Verify clean shutdown during active work.

Exit condition: the GTK application can open and display one portable frame.

Windows gate: GTK/GLib remain absent from Windows targets and Win32 frame presentation remains green.

### Phase 3: Primary Workflow

1. Add navigation, recursive browsing, reload, and image information.
2. Add keyboard, mouse wheel, context menu, dialogs, and drag and drop.
3. Add slideshow modes and timers.
4. Add ICC selection.
5. Add Trash and permanent delete.

Exit condition: the primary documented ImgVw workflow works under GTK4.

Windows gate: shared commands and view-state transitions preserve the existing Windows workflow.

### Phase 4: Desktop Integration and Parity

1. Verify Wayland and X11.
2. Add accessibility and scale-factor testing.
3. Compare fixtures and controller behavior with Windows and macOS.
4. Decide remaining-format support.
5. Add installed-prefix resource tests.

Exit condition: Linux desktop integration passes without changing Windows shell, resources, settings, or file-operation
behavior.

### Phase 5: Distribution

1. Select package formats.
2. Add icons, desktop entry, MIME metadata, and release automation.
3. Audit dynamic dependencies and licenses.
4. Validate clean installation, upgrade, and removal.

Exit condition: Linux packages install and run without altering Windows packaging, dependency lookup, release
artifacts, or installation behavior.

Windows gate: Linux packaging tools and metadata remain excluded from Windows targets and the full Windows release
matrix passes from the same source revision.

## Verification Matrix

- current supported Ubuntu and Fedora-family environments;
- GCC and Clang;
- Wayland and X11;
- standard and HiDPI scale factors;
- light and dark desktop appearance;
- non-ASCII and non-UTF-8 filenames;
- local, removable, and unavailable files;
- JPEG, PNG, HEIF, malformed, and oversized fixtures;
- navigation and shutdown during enumeration/decode;
- Trash success, cancellation, unsupported cases, and permanent deletion;
- ASan and UBSan core/decoder tests; and
- installed package execution without source-tree assets.

## Acceptance Criteria

The Linux frontend is complete when:

- the GTK4 application supports the primary workflow listed in this plan;
- it uses the shared controller and portable decoders without Linux-specific core exceptions;
- the established Win32 application retains its build paths, XP compatibility, commands, format behavior, shell
  integration, Recycle Bin behavior, DPI/multi-monitor handling, and clean shutdown;
- GTK/GLib types and dependencies are confined to Linux targets;
- immutable frames are retained without per-paint decode or copy;
- native path identity and Trash behavior pass contract tests;
- Wayland and X11 verification passes;
- shutdown is clean with active background work;
- an installed package finds all resources; and
- build, dependency, licensing, relinking, and packaging instructions are documented.
