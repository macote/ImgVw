cmake_minimum_required(VERSION 3.20)

project(ImgVw VERSION 1.13.0 LANGUAGES CXX)

option(IMGVW_BUILD_PORTABLE_TESTS "Build portable core tests" ON)

add_library(imgvw_core STATIC
    src/app/AppCommand.h
    src/app/AppController.cpp
    src/app/AppController.h
    src/app/AppServices.h
    src/app/AppViewState.h
    src/app/CursorIdlePolicy.h
    src/app/InfoOverlayVisibility.h
    src/app/OverlayStatistics.h
    src/app/LanguagePreference.h
    src/app/AppError.h
    src/app/PlatformPath.cpp
    src/app/PlatformPath.h
    src/app/Result.h
    src/browse/ImgFileList.cpp
    src/browse/ImgFileList.h
    src/browse/SlideShowStateMachine.h
    src/browse/SlideSequence.h
    src/image/ExifOrientation.cpp
    src/image/ExifOrientation.h
    src/image/FrameCache.cpp
    src/image/FrameCache.h
    src/image/PixelStorage.h
    src/image/CachePolicy.h
    src/image/ImageFrame.cpp
    src/image/ImageFrame.h
    src/image/ImageExtensions.h
    src/image/ImageSignature.cpp
    src/image/ImageSignature.h
    src/image/ImageGeometry.cpp
    src/image/ImageGeometry.h
    src/image/ImgResampler.cpp
    src/image/ImgResampler.h
    src/image/RgbaFrame.cpp
    src/image/RgbaFrame.h
)

target_compile_features(imgvw_core PUBLIC cxx_std_17)
target_include_directories(imgvw_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/app"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/browse"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/image"
)

if(MSVC)
    target_compile_options(imgvw_core PRIVATE /W4 /WX)
else()
    target_compile_options(imgvw_core PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

set(IMGVW_PORTABLE_BOUNDARY_FILES
    src/image/ColorProfile.cpp
    src/image/ColorProfile.h
    src/image/IccTransform.cpp
    src/image/IccTransform.h
    src/image/HeifDecoder.cpp
    src/image/HeifDecoder.h
    src/image/ImageDecoder.cpp
    src/image/ImageDecoder.h
    src/image/ImgJPEGDecoder.cpp
    src/image/JpegFrame.cpp
    src/image/ImgJPEGDecoder.h
    src/image/JpegFrame.h
    src/image/PngDecoder.cpp
    src/image/IconDecoder.cpp
    src/image/TiffDecoder.cpp
    src/image/PngDecoder.h
    src/image/RasterFormat.h
    src/image/IconDecoder.h
    src/image/TiffDecoder.h
    src/app/AppCommand.h
    src/app/AppController.cpp
    src/app/AppController.h
    src/app/AppServices.h
    src/app/AppViewState.h
    src/app/CursorIdlePolicy.h
    src/app/InfoOverlayVisibility.h
    src/app/OverlayStatistics.h
    src/app/LanguagePreference.h
    src/app/AppError.h
    src/app/PlatformPath.cpp
    src/app/PlatformPath.h
    src/app/Result.h
    src/browse/ImgFileList.cpp
    src/browse/ImgFileList.h
    src/browse/SlideShowStateMachine.h
    src/browse/SlideSequence.h
    src/image/ExifOrientation.cpp
    src/image/ExifOrientation.h
    src/image/FrameCache.cpp
    src/image/FrameCache.h
    src/image/PixelStorage.h
    src/image/CachePolicy.h
    src/image/ImageFrame.cpp
    src/image/ImageFrame.h
    src/image/ImageExtensions.h
    src/image/ImageSignature.cpp
    src/image/ImageSignature.h
    src/image/ImageGeometry.cpp
    src/image/ImageGeometry.h
    src/image/ImgResampler.cpp
    src/image/ImgResampler.h
    src/image/RgbaFrame.cpp
    src/image/RgbaFrame.h
)

set(IMGVW_PORTABLE_BOUNDARY_STAMP "${CMAKE_CURRENT_BINARY_DIR}/portable-boundary.stamp")
add_custom_command(
    OUTPUT "${IMGVW_PORTABLE_BOUNDARY_STAMP}"
    COMMAND "${CMAKE_COMMAND}"
        "-DREPO_ROOT=${CMAKE_CURRENT_SOURCE_DIR}"
        "-DFILES=${IMGVW_PORTABLE_BOUNDARY_FILES}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckPortableBoundary.cmake"
    COMMAND "${CMAKE_COMMAND}" -E touch "${IMGVW_PORTABLE_BOUNDARY_STAMP}"
    DEPENDS
        ${IMGVW_PORTABLE_BOUNDARY_FILES}
        cmake/CheckPortableBoundary.cmake
    VERBATIM
)
add_custom_target(imgvw_check_portable_boundary ALL DEPENDS "${IMGVW_PORTABLE_BOUNDARY_STAMP}")
add_dependencies(imgvw_core imgvw_check_portable_boundary)

if(IMGVW_BUILD_PORTABLE_TESTS)
    enable_testing()
    add_executable(imgvw_core_tests tests/PortableCoreTests.cpp)
    target_link_libraries(imgvw_core_tests PRIVATE imgvw_core)
    if(MINGW)
        target_link_options(imgvw_core_tests PRIVATE -static)
    endif()
    add_test(NAME imgvw_core_tests COMMAND imgvw_core_tests)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME localization_catalog
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/generate-localizations.py" --check
        )
        add_test(NAME check_windows_xp_imports_tests
            COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/CheckWindowsXpImportsTests.py"
        )
    endif()
endif()

if(WIN32)
    option(IMGVW_BUILD_WINDOWS_APP "Build the native Win32 viewer" ON)
    option(IMGVW_BUILD_WINDOWS_TESTS "Build the Win32 test suite" ON)
    set(IMGVW_DEPS_PREFIX "" CACHE PATH
        "Install prefix containing static libtiff, libpng, zlib, libjpeg-turbo, Little-CMS, libheif, and libde265")

    if(IMGVW_BUILD_WINDOWS_APP OR IMGVW_BUILD_WINDOWS_TESTS)
        include(cmake/CheckMinGWRuntime.cmake)
        enable_language(RC)

        set(_dep_find_opts "")
        set(_dep_include_hints "")
        set(_dep_lib_hints "")
        if(IMGVW_DEPS_PREFIX)
            get_filename_component(_deps_prefix_abs "${IMGVW_DEPS_PREFIX}" ABSOLUTE)
            list(APPEND _dep_include_hints "${_deps_prefix_abs}/include")
            list(APPEND _dep_lib_hints "${_deps_prefix_abs}/lib")
            set(_dep_find_opts NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
        endif()

        find_path(IMGVW_TIFF_INCLUDE_DIR NAMES tiffio.h HINTS ${_dep_include_hints} ${_dep_find_opts})
        find_library(IMGVW_TIFF_LIBRARY NAMES tiff HINTS ${_dep_lib_hints} ${_dep_find_opts})
        find_path(IMGVW_PNG_INCLUDE_DIR NAMES png.h HINTS ${_dep_include_hints} ${_dep_find_opts})
        find_library(IMGVW_PNG_LIBRARY NAMES png16 png HINTS ${_dep_lib_hints} ${_dep_find_opts})
        find_library(IMGVW_ZLIB_LIBRARY NAMES zs z HINTS ${_dep_lib_hints} ${_dep_find_opts})
        find_path(IMGVW_JPEG_INCLUDE_DIR NAMES jpeglib.h HINTS ${_dep_include_hints} ${_dep_find_opts})
        find_library(IMGVW_JPEG_LIBRARY NAMES jpeg jpeg-static HINTS ${_dep_lib_hints} ${_dep_find_opts})
        find_path(IMGVW_LCMS2_INCLUDE_DIR NAMES lcms2.h HINTS ${_dep_include_hints} ${_dep_find_opts})
        find_library(IMGVW_LCMS2_LIBRARY NAMES lcms2 lcms2_static HINTS ${_dep_lib_hints} ${_dep_find_opts})
        find_path(IMGVW_HEIF_INCLUDE_DIR NAMES libheif/heif.h HINTS ${_dep_include_hints} ${_dep_find_opts})
        find_library(IMGVW_HEIF_LIBRARY NAMES heif libheif HINTS ${_dep_lib_hints} ${_dep_find_opts})
        find_library(IMGVW_DE265_LIBRARY NAMES de265 libde265 HINTS ${_dep_lib_hints} ${_dep_find_opts})

        foreach(_req
            IMGVW_TIFF_INCLUDE_DIR IMGVW_TIFF_LIBRARY
            IMGVW_PNG_INCLUDE_DIR IMGVW_PNG_LIBRARY IMGVW_ZLIB_LIBRARY
            IMGVW_JPEG_INCLUDE_DIR IMGVW_JPEG_LIBRARY
            IMGVW_LCMS2_INCLUDE_DIR IMGVW_LCMS2_LIBRARY
            IMGVW_HEIF_INCLUDE_DIR IMGVW_HEIF_LIBRARY
            IMGVW_DE265_LIBRARY
        )
            if(NOT ${_req})
                message(FATAL_ERROR
                    "Missing required Windows dependency (${_req}). "
                    "Build dependencies first with cmake/deps and pass -DIMGVW_DEPS_PREFIX=<prefix>.")
            endif()
        endforeach()

        add_library(imgvw_win32_deps INTERFACE)
        target_include_directories(imgvw_win32_deps SYSTEM INTERFACE
            "${IMGVW_TIFF_INCLUDE_DIR}"
            "${IMGVW_PNG_INCLUDE_DIR}"
            "${IMGVW_JPEG_INCLUDE_DIR}"
            "${IMGVW_LCMS2_INCLUDE_DIR}"
            "${IMGVW_HEIF_INCLUDE_DIR}"
        )
        target_compile_definitions(imgvw_win32_deps INTERFACE
            LIBHEIF_STATIC_BUILD
            LIBDE265_STATIC_BUILD
        )
        target_link_libraries(imgvw_win32_deps INTERFACE
            "${IMGVW_TIFF_LIBRARY}"
            "${IMGVW_PNG_LIBRARY}"
            "${IMGVW_ZLIB_LIBRARY}"
            "${IMGVW_JPEG_LIBRARY}"
            "${IMGVW_LCMS2_LIBRARY}"
            "${IMGVW_HEIF_LIBRARY}"
            "${IMGVW_DE265_LIBRARY}"
        )

        set(IMGVW_WIN32_INCLUDE_DIRS
            "${CMAKE_CURRENT_SOURCE_DIR}"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/app"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/browse"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/image"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/platform/win32"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/win32"
            "${CMAKE_CURRENT_SOURCE_DIR}/resources"
        )

        set(IMGVW_WIN32_RESOURCE_DEPS
            "${CMAKE_CURRENT_SOURCE_DIR}/resources/resource.h"
            "${CMAKE_CURRENT_SOURCE_DIR}/resources/application.manifest"
            "${CMAKE_CURRENT_SOURCE_DIR}/resources/ImgVw.ico"
            "${CMAKE_CURRENT_SOURCE_DIR}/resources/small.ico"
            "${CMAKE_CURRENT_SOURCE_DIR}/resources/ImgVwWelcome.png"
            "${CMAKE_CURRENT_SOURCE_DIR}/resources/color/CGATS21_CRPC5.icc"
            "${CMAKE_CURRENT_SOURCE_DIR}/resources/lang/en.rc2"
            "${CMAKE_CURRENT_SOURCE_DIR}/resources/lang/fr.rc2"
        )
        set_source_files_properties(resources/ImgVw.rc PROPERTIES
            OBJECT_DEPENDS "${IMGVW_WIN32_RESOURCE_DEPS}"
        )
        if(MINGW)
            set_source_files_properties(resources/ImgVw.rc PROPERTIES
                COMPILE_FLAGS "--language 0x0409"
            )
        endif()

        if(IMGVW_BUILD_WINDOWS_APP)
            add_executable(ImgVw WIN32
                src/app/Program.cpp
                src/browse/BrowsePath.cpp
                src/browse/BrowseSession.cpp
                src/browse/FolderScanner.cpp
                src/browse/ImgBrowser.cpp
                src/browse/PreloadScheduler.cpp
                src/image/ColorProfile.cpp
                src/image/ColorTransform.cpp
                src/image/ImgBuffer.cpp
                src/image/ImgDispatcher.cpp
                src/image/ImgFormatDetector.cpp
                src/image/ImgFormatResolver.cpp
                src/image/ImgGDIItem.cpp
                src/image/ImgItem.cpp
                src/platform/win32/ImgItemProfiles.cpp
                src/image/IccTransform.cpp
                src/image/ImgItemHelper.cpp
                src/image/ImgJPEGDecoder.cpp
                src/image/JpegFrame.cpp
                src/image/ImgJPEGItem.cpp
                src/image/HeifDecoder.cpp
                src/image/ImgHEIFItem.cpp
                src/image/ImgRgbaBitmap.h
                src/image/ImgPNGItem.cpp
                src/image/PngDecoder.cpp
                src/image/IconDecoder.cpp
                src/image/TiffDecoder.cpp
                src/image/ImgLoader.cpp
                src/platform/win32/FileOperations.cpp
                src/platform/win32/ImgHeaderProbe.cpp
                src/platform/win32/PathPicker.cpp
                src/platform/win32/ProcessDpiAwareness.cpp
                src/ui/win32/DisplayPresenter.cpp
                src/ui/win32/EmptyStateView.cpp
                src/ui/win32/ImgRenderer.cpp
                src/ui/win32/ImgVwWindow.cpp
                src/ui/win32/InfoOverlay.cpp
                src/ui/win32/Localization.cpp
                src/ui/win32/Window.cpp
                resources/ImgVw.rc
            )
            target_include_directories(ImgVw PRIVATE ${IMGVW_WIN32_INCLUDE_DIRS})
            target_compile_definitions(ImgVw PRIVATE
                WINVER=0x0501
                _WIN32_WINNT=0x0501
                UNICODE
                _UNICODE
                $<$<CONFIG:Debug>:_DEBUG>
                $<$<AND:$<BOOL:${MINGW}>,$<NOT:$<CONFIG:Debug>>>:_FORTIFY_SOURCE=2>
                $<$<BOOL:${MINGW}>:_GLIBCXX_ASSERTIONS>
            )
            target_link_libraries(ImgVw PRIVATE
                imgvw_core
                imgvw_win32_deps
                msimg32
                comctl32
                comdlg32
                advapi32
                shell32
                shlwapi
                ole32
                uuid
                gdiplus
                uxtheme
            )
            if(MINGW)
                # Some MinGW GCC releases provide the fortified memcpy helpers in a separate static archive.
                execute_process(COMMAND "${CMAKE_CXX_COMPILER}" -print-file-name=libssp.a
                    OUTPUT_VARIABLE _imgvw_ssp OUTPUT_STRIP_TRAILING_WHITESPACE)
                if(IS_ABSOLUTE "${_imgvw_ssp}" AND EXISTS "${_imgvw_ssp}")
                    target_link_libraries(ImgVw PRIVATE "${_imgvw_ssp}")
                endif()
                target_compile_options(ImgVw PRIVATE
                    -Wall
                    -fmessage-length=0
                    -fasynchronous-unwind-tables
                )
                target_link_options(ImgVw PRIVATE
                    -static
                    -mwindows
                    $<$<NOT:$<CONFIG:Debug>>:-s>
                )
                if(CMAKE_SIZEOF_VOID_P EQUAL 4)
                    target_link_options(ImgVw PRIVATE
                        -Wl,--subsystem,windows:5.01
                        -Wl,--major-os-version,5
                        -Wl,--minor-os-version,1
                    )
                endif()
            endif()
        endif()

        if(IMGVW_BUILD_WINDOWS_TESTS)
            enable_testing()

            set_source_files_properties(tests/resources/TestResources.rc PROPERTIES
                OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/ImgVw.rc;${IMGVW_WIN32_RESOURCE_DEPS}"
            )
            if(MINGW)
                set_source_files_properties(tests/resources/TestResources.rc PROPERTIES
                    COMPILE_FLAGS "--language 0x0409"
                )
            endif()

            function(imgvw_add_win32_test_target target_name)
                cmake_parse_arguments(ARG "" "ENTRY" "SOURCES" ${ARGN})
                add_executable(${target_name} ${ARG_SOURCES})
                target_include_directories(${target_name} PRIVATE
                    ${IMGVW_WIN32_INCLUDE_DIRS}
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests"
                )
                target_compile_definitions(${target_name} PRIVATE
                    WINVER=0x0501
                    _WIN32_WINNT=0x0501
                    UNICODE
                    _UNICODE
                    IMGVW_TESTING
                )
                if(ARG_ENTRY)
                    target_compile_definitions(${target_name} PRIVATE
                        "IMGVW_TEST_ENTRY=${ARG_ENTRY}"
                    )
                endif()
                target_link_libraries(${target_name} PRIVATE
                    imgvw_core
                    imgvw_win32_deps
                    shell32
                    ole32
                    gdi32
                    gdiplus
                    msimg32
                    shlwapi
                )
                if(MINGW)
                    target_compile_options(${target_name} PRIVATE
                        -Wall
                        -Wextra
                        -Werror
                        -Wno-missing-field-initializers
                    )
                    target_link_options(${target_name} PRIVATE -static)
                endif()
            endfunction()

            set(IMGVW_WIN32_TEST_MAIN
                tests/support/TestHarness.cpp
                tests/support/TestMain.cpp
            )

            imgvw_add_win32_test_target(ImgVwTests
                SOURCES
                    tests/ImgVwTests.cpp
                    tests/concurrency/ConcurrencyTests.cpp
                    tests/image/ImgTests.cpp
                    tests/PngDecoderTests.cpp
                    tests/platform/PlatformTests.cpp
                    tests/ui/RendererTests.cpp
                    tests/unit/EmptyStateViewTests.cpp
                    tests/unit/ImgPolicyTests.cpp
                    tests/unit/ImgFileListTests.cpp
                    tests/unit/LocalizationTests.cpp
                    tests/unit/WindowPresentationTests.cpp
                    tests/support/JpegFixture.cpp
                    tests/support/TempFile.cpp
                    ${IMGVW_WIN32_TEST_MAIN}
                    src/browse/BrowsePath.cpp
                    src/browse/BrowseSession.cpp
                    src/browse/FolderScanner.cpp
                    src/browse/ImgBrowser.cpp
                    src/browse/PreloadScheduler.cpp
                    src/image/ColorProfile.cpp
                    src/image/ColorTransform.cpp
                    src/image/ImgDispatcher.cpp
                    src/image/ImgLoader.cpp
                    src/image/ImgFormatDetector.cpp
                    src/image/ImgFormatResolver.cpp
                    src/image/ImgBuffer.cpp
                    src/image/ImgGDIItem.cpp
                    src/image/ImgItem.cpp
                    src/platform/win32/ImgItemProfiles.cpp
                    src/image/IccTransform.cpp
                    src/image/ImgItemHelper.cpp
                    src/image/ImgJPEGDecoder.cpp
                    src/image/JpegFrame.cpp
                    src/image/ImgJPEGItem.cpp
                    src/image/HeifDecoder.cpp
                    src/image/ImgHEIFItem.cpp
                    src/image/ImgRgbaBitmap.h
                    src/image/ImgPNGItem.cpp
                    src/image/PngDecoder.cpp
                    src/image/IconDecoder.cpp
                    src/image/TiffDecoder.cpp
                    src/platform/win32/FileOperations.cpp
                    src/platform/win32/ImgHeaderProbe.cpp
                    src/ui/win32/EmptyStateView.cpp
                    src/ui/win32/ImgRenderer.cpp
                    src/ui/win32/Localization.cpp
                    tests/resources/TestResources.rc
            )
            add_test(NAME ImgVwTests
                COMMAND ImgVwTests
                WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            )

            imgvw_add_win32_test_target(ImgVwCoreTests
                ENTRY RunCoreTests
                SOURCES
                    tests/unit/CoreTests.cpp
                    tests/unit/EmptyStateViewTests.cpp
                    tests/unit/ImgPolicyTests.cpp
                    tests/unit/ImgFileListTests.cpp
                    tests/unit/WindowPresentationTests.cpp
                    tests/support/TempFile.cpp
                    ${IMGVW_WIN32_TEST_MAIN}
                    src/image/ColorProfile.cpp
                    src/image/ColorTransform.cpp
                    src/image/ImgItem.cpp
                    src/platform/win32/ImgItemProfiles.cpp
                    src/image/IccTransform.cpp
                    src/image/ImgLoader.cpp
                    src/image/ImgFormatDetector.cpp
                    src/image/ImgFormatResolver.cpp
                    src/image/ImgBuffer.cpp
                    src/image/ImgItemHelper.cpp
                    src/platform/win32/ImgHeaderProbe.cpp
                    src/ui/win32/EmptyStateView.cpp
                    src/ui/win32/Localization.cpp
            )

            imgvw_add_win32_test_target(ImgVwPlatformTests
                ENTRY RunPlatformTests
                SOURCES
                    tests/platform/PlatformTests.cpp
                    tests/support/TempFile.cpp
                    ${IMGVW_WIN32_TEST_MAIN}
                    src/browse/BrowsePath.cpp
                    src/image/ImgBuffer.cpp
                    src/platform/win32/FileOperations.cpp
            )

            imgvw_add_win32_test_target(ImgVwImageTests
                ENTRY RunImageTests
                SOURCES
                    tests/image/ImgTests.cpp
                    tests/PngDecoderTests.cpp
                    tests/support/JpegFixture.cpp
                    tests/support/TempFile.cpp
                    ${IMGVW_WIN32_TEST_MAIN}
                    src/image/ColorProfile.cpp
                    src/image/ColorTransform.cpp
                    src/image/ImgBuffer.cpp
                    src/image/ImgGDIItem.cpp
                    src/image/ImgItem.cpp
                    src/platform/win32/ImgItemProfiles.cpp
                    src/image/IccTransform.cpp
                    src/image/ImgItemHelper.cpp
                    src/image/ImgJPEGDecoder.cpp
                    src/image/JpegFrame.cpp
                    src/image/ImgJPEGItem.cpp
                    src/image/HeifDecoder.cpp
                    src/image/ImgHEIFItem.cpp
                    src/image/ImgRgbaBitmap.h
                    src/image/ImgPNGItem.cpp
                    src/image/PngDecoder.cpp
                    src/image/IconDecoder.cpp
                    src/image/TiffDecoder.cpp
            )

            imgvw_add_win32_test_target(ImgVwConcurrencyTests
                ENTRY RunConcurrencyTests
                SOURCES
                    tests/concurrency/ConcurrencyTests.cpp
                    tests/support/JpegFixture.cpp
                    tests/support/TempFile.cpp
                    ${IMGVW_WIN32_TEST_MAIN}
                    src/browse/BrowsePath.cpp
                    src/browse/BrowseSession.cpp
                    src/browse/FolderScanner.cpp
                    src/browse/ImgBrowser.cpp
                    src/browse/PreloadScheduler.cpp
                    src/image/ColorProfile.cpp
                    src/image/ColorTransform.cpp
                    src/image/ImgDispatcher.cpp
                    src/image/ImgLoader.cpp
                    src/image/ImgFormatDetector.cpp
                    src/image/ImgFormatResolver.cpp
                    src/image/ImgBuffer.cpp
                    src/image/ImgGDIItem.cpp
                    src/image/ImgItem.cpp
                    src/platform/win32/ImgItemProfiles.cpp
                    src/image/IccTransform.cpp
                    src/image/ImgItemHelper.cpp
                    src/image/ImgJPEGDecoder.cpp
                    src/image/JpegFrame.cpp
                    src/image/ImgJPEGItem.cpp
                    src/image/HeifDecoder.cpp
                    src/image/ImgHEIFItem.cpp
                    src/image/ImgRgbaBitmap.h
                    src/image/ImgPNGItem.cpp
                    src/image/PngDecoder.cpp
                    src/image/IconDecoder.cpp
                    src/image/TiffDecoder.cpp
                    src/platform/win32/ImgHeaderProbe.cpp
            )

            imgvw_add_win32_test_target(ImgVwUiTests
                ENTRY RunUiTests
                SOURCES
                    tests/ui/RendererTests.cpp
                    ${IMGVW_WIN32_TEST_MAIN}
                    src/ui/win32/ImgRenderer.cpp
            )
        endif()
    endif()
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    option(IMGVW_BUILD_LINUX_APP "Build the native GTK4 viewer" ON)
endif()

if(IMGVW_BUILD_LINUX_APP AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(PIXBUF REQUIRED IMPORTED_TARGET gdk-pixbuf-2.0)
    pkg_check_modules(GTK4 REQUIRED IMPORTED_TARGET gtk4>=4.10)
    pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-2.0)
    pkg_check_modules(LCMS REQUIRED IMPORTED_TARGET lcms2)
    find_package(TIFF 4.5 REQUIRED)
    find_package(PNG REQUIRED)
    find_package(JPEG REQUIRED)
    find_package(libheif CONFIG REQUIRED)
    if(NOT libheif_VERSION OR libheif_VERSION VERSION_LESS "1.23.0")
        message(FATAL_ERROR
            "libheif >= 1.23.0 is required (found '${libheif_VERSION}'). "
            "Build pinned libheif with cmake/deps and pass -DCMAKE_PREFIX_PATH=<prefix>.")
    endif()
    add_library(imgvw_decoders STATIC
        src/image/ColorProfile.cpp
        src/image/IccTransform.cpp
        src/image/HeifDecoder.cpp
        src/image/ImageDecoder.cpp
        src/image/ImgJPEGDecoder.cpp
        src/image/JpegFrame.cpp
        src/image/PngDecoder.cpp
        src/image/IconDecoder.cpp
        src/image/TiffDecoder.cpp
    )
    target_link_libraries(imgvw_decoders PUBLIC imgvw_core PkgConfig::LCMS
        PRIVATE TIFF::TIFF PNG::PNG JPEG::JPEG heif PkgConfig::PIXBUF PkgConfig::GIO)

    enable_language(C)
    find_program(GLIB_COMPILE_RESOURCES glib-compile-resources REQUIRED)
    set(IMGVW_RESOURCES "${CMAKE_CURRENT_BINARY_DIR}/imgvw-resources.c")
    add_custom_command(
        OUTPUT "${IMGVW_RESOURCES}"
        COMMAND "${GLIB_COMPILE_RESOURCES}" linux.gresource.xml --generate-source
            --c-name imgvw --target "${IMGVW_RESOURCES}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/resources"
        DEPENDS resources/linux.gresource.xml resources/ImgVwWelcome.png
            resources/color/CGATS21_CRPC5.icc resources/color/CGATS21_CRPC5_LICENSE.txt
        VERBATIM
    )
    add_library(imgvw_linux STATIC
        src/platform/linux/ConfigFile.h
        src/platform/linux/Settings.cpp
        src/platform/linux/Folder.cpp
        src/platform/linux/PlatformFrameCache.cpp
        src/platform/linux/PixelStore.cpp
        src/platform/linux/ImageFile.cpp
        src/platform/linux/CmykProfile.cpp
        "${IMGVW_RESOURCES}"
    )
    target_include_directories(imgvw_linux PUBLIC src/platform/linux)
    target_link_libraries(imgvw_linux PUBLIC imgvw_decoders PkgConfig::GIO)

    add_executable(imgvw
        src/ui/gtk/GtkApplication.cpp
        src/ui/gtk/GtkViewerWindow.cpp
        src/ui/gtk/GtkViewerWindow.h
        src/ui/gtk/Messages.h
        src/ui/gtk/GtkMenusAndDialogs.cpp
    )
    target_link_libraries(imgvw PRIVATE imgvw_linux imgvw_decoders PkgConfig::GTK4)
    target_compile_definitions(imgvw PRIVATE IMGVW_VERSION="${PROJECT_VERSION}")
    target_compile_options(imgvw PRIVATE -Wall -Wextra -Wpedantic)

    include(GNUInstallDirs)
    set(IMGVW_DESKTOP_EXEC "" CACHE STRING "Override the executable for Linux desktop entries")
    if(NOT IMGVW_DESKTOP_EXEC)
        set(IMGVW_DESKTOP_EXEC "${CMAKE_INSTALL_FULL_BINDIR}/imgvw")
    endif()
    # Desktop field codes are expanded even inside executable paths. Quote reserved characters separately.
    string(REPLACE "%" "%%" IMGVW_DESKTOP_EXEC "${IMGVW_DESKTOP_EXEC}")
    if(NOT IMGVW_DESKTOP_EXEC MATCHES "^[a-zA-Z0-9_./+-]+$")
        string(REPLACE [=[\]=] [=[\\\\]=] IMGVW_DESKTOP_EXEC "${IMGVW_DESKTOP_EXEC}")
        foreach(character IN ITEMS "\"" "$" "`")
            string(REPLACE "${character}" "\\\\${character}" IMGVW_DESKTOP_EXEC "${IMGVW_DESKTOP_EXEC}")
        endforeach()
        set(IMGVW_DESKTOP_EXEC "\"${IMGVW_DESKTOP_EXEC}\"")
    endif()
    option(IMGVW_INSTALL_KDE_SERVICEMENU "Install the Dolphin folder action" ON)
    configure_file(
        packaging/linux/io.github.macote.ImgVw.desktop.in
        "${CMAKE_CURRENT_BINARY_DIR}/io.github.macote.ImgVw.desktop"
        @ONLY
    )
    configure_file(
        packaging/linux/io.github.macote.ImgVw.servicemenu.desktop.in
        "${CMAKE_CURRENT_BINARY_DIR}/io.github.macote.ImgVw.servicemenu.desktop"
        @ONLY
    )
    install(TARGETS imgvw RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/io.github.macote.ImgVw.desktop"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
    install(FILES packaging/linux/io.github.macote.ImgVw.metainfo.xml
        DESTINATION "${CMAKE_INSTALL_DATADIR}/metainfo")
    if(IMGVW_INSTALL_KDE_SERVICEMENU)
        install(FILES "${CMAKE_CURRENT_BINARY_DIR}/io.github.macote.ImgVw.servicemenu.desktop"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/kio/servicemenus"
            RENAME io.github.macote.ImgVw.desktop
            PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
    endif()
    install(FILES resources/ImgVw.svg
        DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps"
        RENAME io.github.macote.ImgVw.svg)

    if(IMGVW_BUILD_PORTABLE_TESTS)
        if(Python3_Interpreter_FOUND)
            add_test(NAME imgvw_desktop_tests
                COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/platform/linux/DesktopIntegrationTests.py"
                        "${CMAKE_CURRENT_BINARY_DIR}")
        endif()
        find_program(IMGVW_DESKTOP_VALIDATE desktop-file-validate)
        if(IMGVW_DESKTOP_VALIDATE)
            add_test(NAME imgvw_desktop_validate
                COMMAND "${IMGVW_DESKTOP_VALIDATE}" "${CMAKE_CURRENT_BINARY_DIR}/io.github.macote.ImgVw.desktop")
        endif()
        add_executable(imgvw_removal_tests tests/platform/linux/RemovalTests.cpp)
        target_link_libraries(imgvw_removal_tests PRIVATE imgvw_linux)
        add_test(NAME imgvw_removal_tests COMMAND imgvw_removal_tests)
        add_executable(imgvw_settings_tests tests/platform/linux/SettingsTests.cpp)
        target_link_libraries(imgvw_settings_tests PRIVATE imgvw_linux)
        add_test(NAME imgvw_settings_tests COMMAND imgvw_settings_tests)
        add_test(NAME imgvw_relative_config_tests COMMAND imgvw_settings_tests relative)
        add_executable(imgvw_format_tests tests/platform/linux/FormatTests.cpp)
        target_link_libraries(imgvw_format_tests PRIVATE imgvw_decoders PkgConfig::GIO)
        add_test(NAME imgvw_format_tests COMMAND imgvw_format_tests "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
        add_executable(imgvw_folder_tests tests/platform/linux/FolderTests.cpp)
        target_link_libraries(imgvw_folder_tests PRIVATE imgvw_linux)
        add_test(NAME imgvw_folder_tests COMMAND imgvw_folder_tests)
        add_executable(imgvw_pixel_store_tests tests/platform/linux/PixelStoreTests.cpp)
        target_link_libraries(imgvw_pixel_store_tests PRIVATE imgvw_linux)
        add_test(NAME imgvw_pixel_store_tests COMMAND imgvw_pixel_store_tests)
        add_executable(imgvw_cache_tests tests/platform/linux/FrameCacheTests.cpp)
        target_link_libraries(imgvw_cache_tests PRIVATE imgvw_linux PNG::PNG JPEG::JPEG)
        add_test(NAME imgvw_cache_tests COMMAND imgvw_cache_tests)
        add_executable(imgvw_png_tests tests/PngDecoderTests.cpp)
        target_link_libraries(imgvw_png_tests PRIVATE imgvw_decoders PNG::PNG)
        add_test(NAME imgvw_png_tests COMMAND imgvw_png_tests)
        add_executable(imgvw_heif_tests tests/HeifDecoderTests.cpp)
        target_link_libraries(imgvw_heif_tests PRIVATE imgvw_decoders)
        add_test(NAME imgvw_heif_tests COMMAND imgvw_heif_tests
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/two-colors.heic"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/linear-rgb.heic"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/rotated.heic"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mirrored.heif"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/av1.avif")
        add_executable(imgvw_color_tests tests/JpegColorTests.cpp)
        target_link_libraries(imgvw_color_tests PRIVATE imgvw_linux JPEG::JPEG)
        add_test(NAME imgvw_color_tests COMMAND imgvw_color_tests
            "${CMAKE_CURRENT_SOURCE_DIR}/resources/color/CGATS21_CRPC5.icc")
        add_executable(imgvw_jpeg_tests tests/JpegDecoderTests.cpp)
        target_link_libraries(imgvw_jpeg_tests PRIVATE imgvw_decoders JPEG::JPEG)
        add_test(NAME imgvw_jpeg_tests COMMAND imgvw_jpeg_tests)
    endif()
endif()
