# Linux and Windows feature parity

**Active · First Linux release 1.14 · Source baseline `42742dd`**

Preserve the better behavior on either platform. Use Windows as the inventory of existing user tasks, not as a
requirement to reproduce every implementation detail. Keep Linux improvements in place and evaluate them for
Windows independently of the Linux release. Share portable policy and tests where that reduces duplication.
Keep GTK, GIO and Win32 calls in their respective adapters. Preserve Windows XP SP3 support.

This is a source audit, not a cross-platform runtime sign-off. It covers the Windows accelerator table, command
handlers, UI resources, file and display paths, and their GTK counterparts. The working tree also includes
packaging work for 1.14. Recheck these findings against the release candidate.

- **Both** means both implementations have a code path. The last column defines what still needs testing.
- **Gap** means a Windows capability is missing from GTK.
- **Partial** means a workflow exists but some states or results differ.
- **Keep** identifies Linux behavior to retain. **Native** allows desktop-specific behavior.
- **Verify** means the source alone does not establish equivalent results.

## Entry points and empty folders

Compare [Windows window](../../src/ui/win32/ImgVwWindow.cpp), [empty view](../../src/ui/win32/EmptyStateView.cpp)
and [layout](../../src/ui/win32/EmptyStateLayout.h) with [GTK startup](../../src/ui/gtk/GtkApplication.cpp),
[viewer](../../src/ui/gtk/GtkViewerWindow.cpp) and [controller](../../src/app/AppController.cpp).

| Task | Finding | Acceptance check |
| --- | --- | --- |
| Launch without arguments | Partial. GTK already has a drop hint and Open Image and Open Folder buttons. Windows also shows its logo and Exit. | Launch from a desktop entry and shell. Show the welcome artwork, hint and actions without requiring an installed icon theme. |
| Open an empty folder | Gap. Windows shows a branded panel. GTK shows a wrapped label suggesting F9, without buttons or artwork. | Show the logo, explanation, Open Image, Open Folder, Search Subfolders when applicable, and Exit. Focus Search when offered, otherwise Open Image. |
| Search from an empty folder | Partial. GTK has F9 and a scanning label. Windows keeps Exit available in the panel. | Test nested success, no matches, unreadable children and closing during search. Never leave stale buttons or suggest another identical search after exhaustion. |
| Recover from errors | Partial. GTK routes multiple failures through ShowError. | Distinguish no matches from denied access, missing input, bad decode and a failed recursive scan. Keep a usable image when possible and offer recovery actions. |
| Launch with arguments | Keep. GTK opens each supplied GFile in its own fullscreen window. | Open a folder, a middle file, two selections and a second launch. Verify independent navigation and closing one window. |
| Change source | Both. Ctrl+O and Ctrl+Shift+O plus context menu. | Check chooser filters, cancellation, reopening the same file and switching during playback. A cancelled chooser must preserve the current selection. |
| Drag and drop | Both accept one image or folder. GTK explicitly rejects multiple or nonlocal drops. Windows ignores drops during subfolder search. | Drop onto startup, empty, loaded and secondary windows. Reject unsupported input clearly. Ensure superseded scans cannot overwrite a new selection. |
| Keyboard focus | Partial. Windows routes Tab, Enter and Space through the empty view. GTK uses native focus on startup only. | Check Tab and Shift+Tab order, Enter, Space, mnemonics, visible focus and Escape. Never toggle the path instead of activating a focused button. |

### Welcome and empty folders — implemented in the working tree

The table above records the original audit. GTK now shares a branded panel for startup, empty folders,
recursive search and scan failures without a current image. The Linux scanner reports a successful empty
list separately from errors. The portable controller publishes `ScreenState::NoImages` and controls search
availability for the button, F9 and context menu. Win32 presentation is unchanged.

- All 12 Linux CTest suites passed, including empty leaves, searchable parents, symlink exclusion, exhausted
  searches and stale completions.
- A temporary GTK harness on Xvfb checked the embedded picture, button count, focus, recursive success and
  no matches at default size and at 360 × 320 with 200% scaling and a dark theme.
- Still verify Wayland, installed packages, keyboard traversal, translated labels and closing during a long scan.
  Windows compilation remains a CI check.

#### Implementation checklist

1. Reuse [ImgVwWelcome.png](../../resources/ImgVwWelcome.png), the Windows welcome artwork. Add it to
   [linux.gresource.xml](../../resources/linux.gresource.xml) and its CMake dependencies. Load by resource path
   under `/io/github/macote/ImgVw`. The desktop icon is a separate asset.
2. Share one GTK panel builder between activation and empty results. Reuse existing chooser, F9 and close actions.
   Preserve the Windows artwork aspect ratio, centered layout and button hierarchy using native GTK sizing.
3. Return a typed no-match result from [Folder.cpp](../../src/platform/linux/Folder.cpp). Preserve whether a
   recursive search finished and whether search is useful. Keep the initial empty screen distinct from a
   completed scan with no matches.
   Do not branch on English text. Keep selection and action state consistent when a scan finishes late.
4. Test at small window sizes, 100% and 200% scale, light and dark themes, and with longer French labels.
   Confirm no clipped controls, distorted artwork or missing resource in native and sandbox installs.

## Commands, menus and window behavior

Inventory from [accelerators](../../resources/ImgVw.rc), [resource IDs](../../resources/resource.h),
[Windows localization](../../src/ui/win32/Localization.cpp) and [GTK actions](../../src/ui/gtk/GtkMenusAndDialogs.cpp).
The tables together cover the full accelerator list. Do not add zoom or editing to the release scope without a
separate feature decision.

| Task | Finding | Acceptance check |
| --- | --- | --- |
| About, F1 | Both. F1 and About ImgVw open a native dialog. GTK uses the CMake project version and bundled logo. | Verify keyboard dismissal and the final release version in installed builds. |
| Language menu | Both offer System, English and Français. GTK persists the selection in settings.ini. | Match French locales to Canadian French, otherwise English. Persist explicit selection, update all open windows immediately and report save failures. Leave system dialog controls to the desktop. |
| Translatable text | Both use the [shared catalog](../../resources/lang/README.md). Native system messages follow the desktop. | Cover titles, drop hints, empty states, pickers, menus, statistics, profile errors and destructive prompts. Test missing translations and filenames containing markup. |
| Context menu | Both. GTK supports right click, Menu and Shift+F10. | Compare available, disabled and checked actions on empty, one-file, multi-file and secondary windows. Verify focus and playback resume after dismissal. |
| Escape and close | Both. GTK routes Escape through the owner. | Check title-bar close, Escape, dialogs, secondary displays and last-window shutdown. No abandoned timers or callbacks into destroyed widgets. |
| Pointer idle | Both use the [shared one-second idle policy](../../src/app/CursorIdlePolicy.h). GTK scopes hiding to the image area. | Hide during idle viewing, restore on motion, menus, dialogs, focus loss and exit. Keep visible over welcome controls. |
| Window placement | Native. Windows implements monitor bounds and edge snapping. GTK delegates interactive movement to the compositor. | Drag between displays in both directions. Preserve the image, restore fullscreen and reload at the new target size. Record compositor limitations rather than forcing global coordinates. |
| Double-click | Keep. GTK can switch between fullscreen and windowed viewing. | Preserve single-display behavior. Prevent accidental toggles during drag, menus, removal and multi-monitor playback. |
| Theme and scaling | Verify. Windows handles theme and DPI notifications. GTK uses native widgets and custom styles. | Change theme and scale while running. Inspect image background, menus, long paths, focus rings, transparency and overlay contrast. |

### Pointer verification

Portable tests cover the shared idle deadline, repeated movement, stale timers and visibility restoration.
An Xvfb harness sent X11 pointer events and checked the GTK cursor during idle viewing, a slideshow transition,
clicks, wheel navigation in both directions, menu open and close, pointer exit and re-entry, focus changes,
welcome and empty states, and shutdown with a pending timer. It also simulated a secondary slideshow window.
Verify real monitor dragging, double-click fullscreen, native dialogs and Wayland on a desktop with a window
manager. Run Windows presentation tests in CI after the shared policy extraction.

### Language verification

The Linux settings tests cover locale selection, overrides, saved preferences and older settings files.
A two-window Xvfb check switched between English, Français and a French system locale, checked persisted
values and verified the welcome and empty states, diagnostics and image retention. The generated Windows
resources matched the original bytes and compiled with x86 and x64 windres. Native Windows execution,
Wayland, packaged builds and translated dialogs on a real desktop still need verification.

### About dialog verification

A temporary GTK harness on Xvfb exercised both entry points at startup and the F1 handler with an image
loaded. It checked the modal parent, logo, version, attribution, MIT license, GitHub URL and focus after close.
The dialog showed 1.13.0 from CMake at test time. Recheck after the 1.14 version bump.

## Folder browsing, playback and overlays

Compare [Windows scanning](../../src/browse/FolderScanner.cpp), [multi-monitor coordination](../../src/ui/win32/MultiMonitorSlideShowCoordinator.h)
and [overlay statistics](../../src/ui/win32/InfoOverlayStatsBuilder.h) with the GTK viewer and portable controller.

| Task | Finding | Acceptance check |
| --- | --- | --- |
| Discover siblings | Both use native enumeration, shared image extensions and a sorted image list. GTK publishes results in batches. | Open a middle file, visit all siblings exactly once in a traversal, preserve the requested selection and check duplicate names, case, spaces, Unicode and long paths. |
| Left, Right, Home, End, wheel | Both. Wheel up goes back and down advances in single-screen mode. | Compare first and last boundaries, one item, rapid reversal, high-resolution scrolling and input during decode. Record manual navigation separately from slideshow wrap. |
| F9 with images loaded | Both queue F9 during the initial scan and extend the list from cached child folders. Navigation remains available. | Compare nested results and selection after moving during a scan. Check repeated F9, cancellation, inaccessible directories and empty trees. |
| Tree traversal | Both use an explicit stack, skip linked child directories and report incomplete searches while keeping readable results. | Test a deep tree, a symlink cycle and a readable file in an unlistable parent. Avoid unbounded traversal and preserve explicit files. |
| F3 and F4 | Implemented. Both use ImgFileList for the starting selection, sequential wrap and shuffle cycles. | Verify manual changes during slow decoding on native Windows. |
| F5 and F6 | Implemented. Both use SlideSequence to skip visible images and rotate a fully displayed set. | Check one, two and three displays, fewer images than screens, mixed resolutions, no premature repeats, mode changes and restoration of the owner selection. |
| Multi-monitor input | Both route wheel activity to the targeted display and keep playing after a secondary closes if two displays remain. | Scroll each display, open its menu, remove its image and close a secondary window. Verify the remaining screens and next timer tick. Unplug and reconnect a display. |
| F7 and F8 | Implemented. Shared limits apply to both shortcuts and menus. | Check that holding a key at the limit leaves the active countdown intact. |
| Space | Implemented. A shared visibility policy controls the path on all screens in a viewer. | Change images and displays. Check long paths, stale paths during loads, and interaction with focused controls. |
| Hold Ctrl+Alt | Implemented. Both update all screens and clear the persistent path toggle. | Test both modifier orders, left and right keys, focus loss and release. Clear persistent paths on entry and do not restore them on release. Check every display. |
| Diagnostic details | Implemented. Both report per-display position, shared playback progress, cache and worker statistics, failures and timing. | Compare item, folder, playback mode and interval, ready, queued, loading, failed, cache usage and per-size counts. Check updates while loading without modifiers and with diagnostics visible. Preserve useful extra GTK detail. |

### Single-screen playback

F3 and F4 keep the current image selected during discovery. With one image, playback waits without a timer.
Both platforms start the interval after the selected image loads or fails. A manual move during F4 counts the
chosen image as the first in a new cycle. Pressing the active shortcut stops playback.

[Portable tests](../../tests/PortableCoreTests.cpp) cover delayed loads, late arrivals, wraparound, mode changes,
stale callbacks, manual selection, shuffle boundaries and unreadable images. A GTK check under Xvfb exercised
the F3 and F4 key handlers with two valid files and one damaged JPEG.

### Multi-monitor playback

[SlideSequence](../../src/browse/SlideSequence.h) keeps the browser on the primary selection. F5 and F6 fill
secondary screens before advancing the primary. A full interval starts when all displays finish loading or
report an error. A single monitor leaves the existing playback mode unchanged.

Portable tests cover fewer images than screens, targeted scrolling, mode changes, late completions after closing
a secondary and restoration of the primary selection. A GTK check on three virtual X11 outputs (1280×1024,
1024×768 and 800×600) verified the requested decode sizes, switching modes, wheel targeting, closing a secondary
during reload and stopping on display removal. The x64 Windows build under Wine opened three windows, switched
modes, accepted a wheel event, closed one secondary and returned to a single window on stop. Check physical
placement, mixed DPI and reconnect on Wayland and native Windows before release.

### Speed and persistence

[SlideShowStateMachine](../../src/browse/SlideShowStateMachine.h) defines the 125 ms step, 125–10000 ms range
and 1750 ms fallback for missing or invalid settings. Both platforms accept adjustments before playback and
disable menu actions at the limits. Changing speed while paused or loading defers the countdown until playback
can resume.

GTK windows share the most recently adjusted default but keep independent active timers. Language changes
preserve the interval on disk until normal exit. A two-window GTK restart check covered competing changes,
language persistence and menu activation. An x64 Wine check verified the registry value before and after
normal exit across four launches, including invalid input and both limits.

### Persistent file path

[InfoOverlayVisibility](../../src/app/InfoOverlayVisibility.h) now lives in the portable application layer.
Space toggles the entire show once per keypress. Each display supplies its own path and available metadata.
Ctrl+Alt clears the toggle. GTK retains the caption of a slide still on screen during decoding and clears it
when a folder has no images. Windows keeps its loading percentage and shortens long directories before the
filename. GTK wraps long paths and shortens the middle when necessary.

A three-display GTK check covered repeat suppression, secondary input, timer continuity, scrolling, language
refresh during loading, diagnostics and a long Unicode path. Under x64 Wine, a pixel comparison verified that
Space changed the overlay, a repeat left it unchanged, the second press cleared it and a secondary command
updated both the main and secondary displays. Check physical keyboard repeat and focus on Wayland and Windows.

### Ctrl+Alt diagnostics

[OverlayStatistics](../../src/app/OverlayStatistics.h) supplies percentages, readiness totals, exact slide intervals
and average timings. Folder position follows each screen. The slideshow row follows the shared sequential cursor
or shuffle cycle. Readiness uses the larger of the folder count and the total entries at that resolution.

GTK keeps hit and preload counters, shows busy workers against capacity and reports the last free-space sample
from cache workers. Its failure total counts failed attempts, including read errors. Resolution rows show current
failed files until retry, removal or cache reset. Windows counts ready cache entries, retains live loading
percentages and free slots, and reports successful loads and their weighted mean duration. Windows times the
image load operation while GTK times the decoder.

A three-output GTK check verified different folder positions, a common cycle position, both modifier orders,
overlapping left and right keys, focus loss handling, French intervals and a damaged JPEG. Under x64 Wine,
pixel comparisons verified diagnostics and clearing on multiple screens in both key orders and after a simulated
focus loss. Check desktop shortcut interception and real focus transitions on Wayland and native Windows.

## Image handling, storage and destructive actions

Review [Windows format resolution](../../src/image/ImgFormatResolver.cpp), [Linux decode dispatch](../../src/image/ImageDecoder.cpp),
[Linux cache](../../src/platform/linux/PlatformFrameCache.cpp), [Windows deletion](../../src/platform/win32/FileOperations.cpp)
and [Linux identity checks](../../src/platform/linux/ImageFile.cpp). An extension or MIME registration does not prove
a working decoder.

| Task | Finding | Acceptance check |
| --- | --- | --- |
| JPEG and JPE | Implemented in [JpegFrame](../../src/image/JpegFrame.cpp) for both platforms. | Compare desktop presentation on native Windows and GTK with matching monitor profiles. |
| PNG | Both use [PngDecoder](../../src/image/PngDecoder.cpp) and [RGBA fitting](../../src/image/RgbaFrame.cpp). | Automated color and transparency checks pass. Compare native Windows and GTK presentation on a matched display. |
| HEIF and HEIC | Both use the [shared HEIF decoder](../../src/image/HeifDecoder.cpp). | Offline HEVC tests cover crop, rotation, mirror, ICC, alpha and fitting. Verify codec availability in release packages. |
| BMP, GIF, TIFF, ICO | Shared TIFF and icon decoders. BMP and GIF use native loaders with shared fitting. | Offline pixel tests cover first frame/page, both TIFF byte orders, BigTIFF, transparency and icon selection. Check packaged BMP and GIF loaders. |
| Detection and failure | Implemented. Both select decoders by signature and scan folders by extension. | Compare a renamed file, uppercase suffix, extensionless direct open, truncated data, zero bytes and unsupported content. Verify chooser, folder list and desktop MIME coverage agree. |
| Display quality | Shared exact integer fit. GTK presents decoded pixels at native size and updates logical bounds when surface scale changes. | Compare native size, downscale, aspect ratio, letterboxing and mixed-DPI movement. Compare decoded pixels before compositor effects and document tolerances for any differences. |
| ICC and CMYK | Implemented. Both use Little CMS for embedded and fallback profiles, with CGATS21 CRPC5 in application resources. | Test tagged and untagged CMYK, malformed profiles, fallback without a source checkout and refresh after profile changes. Compare reference colors. |
| F11 and F12 | Implemented. Both offer .icc, .icm and an all-files filter and refresh cached images on success. | Test valid, wrong color space, corrupt, cancelled and unwritable cases. Restart after select and reset. Verify cached images and secondary screens refresh. |
| Cache and workers | Implemented. Shared neighbor order and disk reserve, with platform-specific loaders and storage. | Exercise cold and warm navigation, low disk space, cache eviction, rapid reopen and shutdown during load. Compare first frame, peak memory, temporary files and stale-frame behavior on matching hardware. |
| Delete | Implemented. GTK requests Trash only. Windows requests shell undo with shell warnings enabled. | Use disposable copies. Test unavailable Trash, read-only media and cancellation. Never silently fall back to permanent deletion. Preserve selection and explain failure. |
| Shift+Delete | Implemented. Both confirm the path with Cancel as default and recheck file identity. | Test cancel, success, replaced file, symlink, held key and deletion on a secondary display. Confirm only the intended entry is affected. |
| After removal | Implemented. Both use shared neighbor selection after successful removal. | Delete first, middle, last and only items. Check next or previous selection, cache invalidation, playback and a concurrent scan. No list mutation on failure. |
| Settings and integration | Implemented with shared preference codes, native storage and a tested Linux desktop launcher. | Launch from Nautilus and Dolphin outside Pictures and on removable media. Verify icon, sibling access, app identity, settings, profile persistence and removal of installed integration. Repeat in Flatpak without requiring a host KDE action. |

### Display quality

The shared fit calculation preserves the limiting edge exactly and rounds the other edge down to at
least one pixel. GTK retains the monitor-sized decode target and uses the surface scale for presentation.
In a 900 × 600 Xvfb window, the 256 × 256 ICO occupied the same centered rectangle at 1× and 2×
with black margins. The 1 × 2 BMP preserved both colors and dimensions with a one-device-pixel
placement difference.

During F5/F6, Windows matches fullscreen windows to display device names after a mode change.
Playback stops if the monitor count changes or an assigned display cannot be restored. Windows tests
cover full-folder preloading at a new size and reuse of the original cached frame on return.
GTK tracks geometry and scale changes on each assigned monitor. The controller reloads
only slides whose physical target changed and queues missing frames for active resolutions. Previously
cached resolutions remain reusable subject to normal eviction and invalidation. Portable tests cover
changing a secondary target during decoding and returning to a populated resolution. Verify fractional
scaling and live resolution changes on physical displays, including a return to the original mode.

### JPEG and JPE

Both viewers use libjpeg scaling followed by an area filter when needed. The original oriented dimensions
determine the final fit. Small images stay at native size. Windows keeps progress reporting for large files,
and each platform supplies its own default CMYK profile. The shared path applies embedded RGB and grayscale
profiles, normalizes conventional and Adobe CMYK samples and converts YCCK through libjpeg.

[Shared fixtures](../../tests/support/JpegSamples.h) exercise both baseline and progressive JPEGs in eight EXIF
orientations. The Linux frame and Windows bitmap tests allow eight intensity levels of JPEG variation and
three levels around sRGB 188 for linear mid-gray. A rotated 2051 × 1025 image must fit a 100 × 83 viewport at
41 × 83 while reporting 1025 × 2051 as its source size. Profile selection and cache refresh remain separate checks.

The Linux suite passed all 13 tests. The x86 and x64 Windows builds passed XP import checks and five test
executables each under Wine, including the bitmap tests. Native desktop color comparison remains open.

### PNG

Windows now uses the same libpng and Little CMS path as Linux. The Windows dependency build pins static
libpng 1.6.59 and zlib 1.4. Linux keeps the system libraries. Images decode to straight 8-bit sRGB RGBA
with a 64-megapixel limit. Valid embedded RGB or grayscale profiles take precedence over gamma and
chromaticity metadata. The resampler filters premultiplied colors to avoid bleeding from transparent pixels.
GTK retains alpha over a black canvas. Windows composites over black when writing the final top-down bitmap.
If the resampler cannot fit an image, GTK can still scale the original texture. Windows reports a resize error
instead of clipping the bitmap.

[PNG tests](../../tests/PngDecoderTests.cpp) run on both platforms and cover gamma, chromaticity, sRGB,
ICC fallback, grayscale, 16-bit samples, palette transparency, Adam7, truncated input and transparent edges.
Windows additionally checks displayed BGR pixels. A GTK X11 test under Xvfb with the light Adwaita theme
showed RGB (255, 0, 0), (0, 128, 0) and (0, 0, 0) for opaque red, half-transparent green and transparent blue.

### HEIF and HEIC

Both viewers decode the primary image. libheif applies the container crop, rotation and mirroring once.
The transformed plane determines the reported dimensions and aspect ratio. A usable RGB ICC profile takes
precedence over libheif color conversion. Otherwise libheif handles the color metadata. The shared path
converts straight RGB before resizing, filters with premultiplied alpha directly from the decoded plane
and returns 8-bit RGBA. Windows keeps progress callbacks, error details and black compositing. GTK reports
an unavailable codec separately from corrupt input in English and Canadian French.

[Decoder tests](../../tests/HeifDecoderTests.cpp) and [Windows bitmap tests](../../tests/image/ImgTests.cpp)
use lossless HEVC files. The rotation and mirror fixtures were made with `heif-enc -L` and either
`--rotate-cw 90` or `--flip-v` from a 32 × 24 RGBA image with 12 opaque red rows above 12 blue rows at
alpha 128. They crop padded 64 × 64 planes before orientation. The AV1 fixture uses the same input with
`heif-enc -A -L` to exercise missing codec handling in HEVC-only builds. It adds no file association.

All 13 Linux tests passed, plus the HEIF suite against pinned libheif and libde265. GTK under Xvfb displayed
blue (0, 0, 128) on the left after rotation and at the top after mirroring, with opaque red opposite.
Both Windows architectures passed five test executables under Wine and the XP import checks. Native Windows
display comparison remains open. The output is 8-bit, so these checks do not establish HDR display fidelity.

### BMP, GIF, TIFF and ICO

[Shared detection](../../src/image/RasterFormat.h) recognizes BMP, GIF87a, GIF89a, TIFF, BigTIFF and ICO.
GdkPixbuf and GDI+ provide BMP and first-frame GIF pixels. Both paths fit straight RGBA using the same
alpha-aware resampler. Windows composites over black before publishing its top-down bitmap.

[TIFF](../../src/image/TiffDecoder.cpp) uses libtiff 4.5 or newer on Linux and static libtiff 4.7.2 on
Windows. It decodes the first directory, honors TIFF orientation with the JPEG pixel mapping and applies
embedded RGB profiles. Optional compression codecs depend on the linked library.
[ICO](../../src/image/IconDecoder.cpp) prefers the largest valid entry, then the higher bit depth for ties.
It handles embedded PNGs and uncompressed 1, 4, 8, 16, 24 and 32-bit DIBs, including legacy AND masks.
The viewer does not animate GIFs or provide page controls.

[Common fixtures](../../tests/support/RasterSamples.h) check a top-down BMP, an animated GIF with a
transparent first frame, multipage classic TIFF and BigTIFF in both byte orders, a rotated TIFF, masked
icons, a 256-pixel PNG icon and fallback past a damaged entry. Linux frames and Windows bitmaps passed
original geometry and one-pixel fit checks. GTK screenshots under Xvfb confirmed the expected colors for
all four formats. All 13 Linux tests passed. Windows x86 and x64 passed five suites under Wine and the XP
import checks. Repeat on native Windows and in the release packages.

### Format detection and failures

Both viewers use [ImageSignature](../../src/image/ImageSignature.cpp) to recognize image headers.
The HEIF probe checks the major and compatible brands within the first 4 KiB of the file type box.
An ordinary MP4 file with an unrelated brand no longer reaches the HEIF decoder on Linux.

Opening a path directly keeps that file selected even when its extension is missing or misleading.
Folder scans and image filters use the same 12 case-insensitive suffixes. They match the Windows package
manifest and the Linux desktop associations checked against the local MIME database.

An empty file, an unknown signature, a read failure and a recognized image that fails to decode have
distinct error messages. The viewer identifies the failed file and keeps its neighbors available.
Windows includes decoder details in the diagnostic overlay. Tests cover direct selection, navigation
through failures, renamed and extensionless images, and a Linux cache retry after repairing a file.

### File removal and navigation

[ImgFileList](../../src/browse/ImgFileList.cpp) selects the successor of the removed path, or its
predecessor at the end. Both viewers stop playback on success, invalidate the file in cache and return
to one display. Cancellation and failure preserve selection. GTK restarts a pending scan. Windows filters
late enumeration results for removed paths and keeps the parent folder for future slideshow windows.

GTK keeps asynchronous GIO Trash and permanent removal. It compares the directory entry before removal
and removes symlinks as links. Windows compares the mapped source's volume, file ID, size and timestamps,
and refuses directories and reparse points. These checks cannot eliminate a race after verification.
Windows requests shell undo with a fully qualified path and leaves shell confirmation enabled.
Only explicit permanent removal calls DeleteFileW after a Cancel-default warning.

Disposable-file tests cover replacement, Linux symlinks and unavailable Trash, Windows read-only failure,
and navigation after removal. GTK under Xvfb and Windows x64 under Wine passed keyboard checks for default
cancellation, middle and last selection and final close. Holding Delete in GTK produced one Trash entry.
All 13 Linux tests and five Wine suites per architecture passed, along with both XP import checks.
Windows shell results use a test double. Verify actual recycling and unavailable-bin prompts on native
Windows, including XP and removable media, and repeat the secondary-display workflow on hardware.

### Settings persistence and desktop integration

Both viewers use [LanguagePreference](../../src/app/LanguagePreference.h) for saved language codes and
the slideshow state machine for interval validation. Windows keeps the existing registry values.
Linux merges each changed preference into the latest version 1 file, preserving unrelated settings
and dropping obsolete window dimensions. An unknown version is left untouched. The same
[configuration helper](../../src/platform/linux/ConfigFile.h) supplies paths and atomic writes for
settings and the custom CMYK profile, including the fallback for relative XDG configuration paths.

The GTK application ID, X11 window class, launcher, icon and AppStream entry use
`io.github.macote.ImgVw`. Native installs can add a Dolphin action for local folders. The Flatpak
configuration omits it. Both launchers support installation paths with spaces.

A staged install under Xvfb launched via `gtk4-launch` with a file and a folder outside Pictures.
Sibling navigation reached an accented filename. Closing and reopening restored the interval and
kept the language and an unrelated key. Removing the staged manifest files left settings intact.
A separate `/app` staging check verified the package launcher and absence of the Dolphin action.
Desktop and AppStream validation passed, along with 16 Linux tests, both Windows XP import checks
and five Wine suites per architecture. Repeat in a real Flatpak sandbox, Nautilus, Dolphin and
Wayland, on removable storage and on native Windows.

### ICC and CMYK profiles

[Shared transforms](../../src/image/IccTransform.cpp) convert to sRGB. For CMYK and YCCK JPEGs,
a usable embedded profile wins, followed by the saved override and then the bundled CGATS21 CRPC5
profile. The fallback does not override embedded RGB or grayscale profiles. F11 validates the actual
CMYK transform and applies the shared 16 MiB limit. Both viewers replace the saved copy only after
validation. F12 removes the override and is safe to repeat.

[Linux](../../src/platform/linux/CmykProfile.cpp) keeps asynchronous GIO selection and storage under
the XDG configuration directory. [Windows](../../src/platform/win32/ImgItemProfiles.cpp) uses a
temporary file in the destination directory and replaces the AppData copy with MoveFileExW.
Windows clears each active loader generation once, drops inactive size caches and requests the current
frames before preloading neighbors. GTK refreshes all open browser sessions and their displays.

A test profile maps paper white to black so the tests can distinguish profile selection from a successful
decode. Keyboard checks under Xvfb on GTK and x64 Wine covered cancellation, selection of an ICM file,
navigation to a cached sibling, restart and F12 restoration. Both ran outside the source directory.
Automated tests cover embedded precedence, invalid and oversized profiles, storage failure and two
successive profile changes with pending frames on two displays. Check native multi-monitor color
presentation, desktop portals and installed packages separately.

### Image caching, preloading and background workers

[ImgFileList](../../src/browse/ImgFileList.cpp) walks forward, backward and forward again, wrapping
at the ends. Linux bounds preloading to 24 neighbors per distinct display size while a scan is
streaming, then queues the full folder outward from the current selection once discovery finishes.
Windows uses the same ordering for new target sizes and secondary displays, retaining full-folder
preloading and round-robin dispatch between sizes.

[CachePolicy](../../src/image/CachePolicy.h) sets the default to two workers and a 500 MiB disk reserve.
Windows estimates a padded target bitmap before speculative decoding. A skipped item can still load on
selection. Linux checks actual pixel bytes, evicts least-recently-used frames for foreground requests,
and can display from memory if storage fails. Background work leaves one worker available for visible
requests when there are multiple workers. A single worker can still preload.

Cold Linux requests defer source metadata reads to workers. Warm lookups still check the source stamp
and backing file. A changed source cannot publish a completed decode. A foreground delivery holds its
own mapping through eviction. Speculative requests skip previous failures until an explicit retry or
invalidation. On Windows, shutdown checks all retained thread handles against one timeout budget,
including active workers following completed handles.

A local Xvfb smoke test opened the middle of a 1,200-file folder of tiny GIF copies, navigated rapidly
and closed the viewer. GTK showed pixels after about 0.25 s and held 84 temporary frames after navigation.
Wine x64 showed pixels after about 0.71 s and cached all 1,200 frames. Sampled process peak RSS was
129 MiB for GTK and 59 MiB for the Wine process. Both left zero new frame files after exit. These are
single-run observations with different runtimes and screen sizes. Repeat on native installations with
matching hardware, real photographs and comparable cold and warm caches before comparing performance.

## Improvements to evaluate for Windows

These are separate proposals, not prerequisites for Linux 1.14. Keep the Linux implementation while measuring
the Windows alternative. Prefer a small adapter change or a shared test before replacing working native code.

| Order | Linux evidence and Windows comparison | Proposed Windows experiment and decision rule |
| --- | --- | --- |
| 1 | Implemented. Windows checks the identity captured during decode. | Verify network-share file IDs and refusal of reparse points on native Windows. |
| 2 | Implemented confirmation and error feedback. GTK removal remains asynchronous. | Evaluate moving synchronous Windows shell work off the UI thread while preserving modal ownership and XP support. |
| 3 | Implemented on Windows. Iterative traversal skips child directory reparse points, including during deferred F9 searches. | Verify junctions on native Windows. Compare order, cancellation, handle counts, inaccessible children and cycle handling on disposable trees. |
| 4 | GTK supports windowed viewing by double-click and opening multiple arguments independently. | Trial each separately. Preserve existing fullscreen startup, monitor drag and single-item drop behavior. Adopt only if focus, DPI and slideshow tests pass. |
| 5 | Windows now accepts .icm in the profile picker. GTK exposes per-target cache data. | Compare picker discoverability and overlay fields. Add missing useful details only, preserving legibility and localized labels. |
| 6 | The portable controller rejects stale completions and GTK separates platform services from presentation. | Port regression tests for late scans, stale frames and closed windows first. Extract shared policy only where the Windows implementation benefits without latency or memory regressions. |

## Execution and release evidence

1. **Restore missing UI.** Verify welcome, About, language and cursor behavior in installed builds.
   Add tests for no-match reasons, action visibility, focus, localization fallback and preference persistence.
2. **Verify functional behavior.** Extend [portable tests](../../tests/PortableCoreTests.cpp) and
   [Linux adapter tests](../../tests/platform/linux) for any uncovered cases. Use the same fixture set on
   Windows and Linux. Prioritize incorrect file operations, wrong-image display, crashes and inaccessible actions.
3. **Exercise installed builds.** Compare a Windows release build with native Arch on Wayland and X11, then
   the Arch package and Flatpak. Use a clean profile and a migrated profile. Repeat display cases with mixed
   scaling. Record unavailable environments as untested. Do not infer GUI success from passing unit tests.
4. **Review differences.** For each row record commit, OS, backend, package, fixture, observed result on both
   platforms and disposition (pass, fix, accepted native difference, or deferred with reason). Attach paired
   screenshots for welcome, empty, searching, About, French, menus, diagnostics and mixed-monitor rendering.
   Use disposable files for removal tests and retain originals outside the test tree.
5. **Prepare 1.14.** Resolve data-loss and wrong-target defects before publication. Review remaining gaps with
   the maintainer, document accepted differences in the README and capture final GTK screenshots for
   [publishing](flatpak_aur_publishing_handoff.md). Track Windows candidates independently in the
   [Windows migration plan](windows_native_frontend_migration_plan.md) if accepted.

Run `cmake --preset linux-release`, `cmake --build artifacts/linux --parallel` and
`ctest --test-dir artifacts/linux --output-on-failure` after implementation changes. For shared or Windows changes
also run x86 and x64 builds, native Windows tests and the x86 XP import check described in [AGENTS.md](../../AGENTS.md).
Use CI for missing toolchains. Keep this plan active until each comparison has a recorded disposition.
