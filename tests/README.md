# ImgVw Tests

ImgVw builds and runs tests through CMake and `ctest` on both Linux and Windows.

## Linux (portable core + GTK4 + decoders)

Configure, build, and run all Linux and portable core tests:

```sh
cmake --preset linux-release
cmake --build artifacts/linux --parallel
ctest --test-dir artifacts/linux --output-on-failure
```

To run one test target while iterating:

```sh
ctest --test-dir artifacts/linux -R imgvw_heif_tests --output-on-failure
```

## Windows (manual native MinGW-w64 build)

After building the static dependency prefix with `cmake/deps/` (see the root `README.md`), configure, build, and run
the full Win32 and portable core test suites:

```powershell
cmake --preset windows-native-mingw
cmake --build artifacts/windows-native --parallel
ctest --test-dir artifacts/windows-native --output-on-failure
```

Build and run a focused Win32 subsystem test executable directly when iterating on one area:

```powershell
cmake --build artifacts/windows-native --target ImgVwCoreTests --parallel
.\artifacts\windows-native\ImgVwCoreTests.exe
```

Available focused Win32 targets:

- `ImgVwCoreTests`
- `ImgVwPlatformTests`
- `ImgVwImageTests`
- `ImgVwConcurrencyTests`
- `ImgVwUiTests`
- `ImgVwTests` (complete Win32 suite, registered with `ctest`)
- `imgvw_core_tests` (portable core suite, registered with `ctest`)

## Windows (Linux MinGW-w64 cross-build + GitHub Actions)

Linux cross-builds (`windows-x86-cross` and `windows-x64-cross`) compile `imgvw_core_tests.exe`, `ImgVwTests.exe`, and
all focused Win32 test targets with `-static` so the executables run directly on Windows without MinGW runtime DLLs.
`.github/workflows/ci.yml` runs `imgvw_core_tests.exe` and `ImgVwTests.exe` natively on `windows-latest` for both `x86`
and `x64`.
