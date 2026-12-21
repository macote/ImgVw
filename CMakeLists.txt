cmake_minimum_required(VERSION 3.20)

project(ImgVw LANGUAGES CXX)

option(IMGVW_BUILD_PORTABLE_TESTS "Build portable core tests" ON)

add_library(imgvw_core STATIC
    src/app/AppCommand.h
    src/app/AppController.cpp
    src/app/AppController.h
    src/app/AppServices.h
    src/app/AppViewState.h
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
    src/image/ImageFrame.cpp
    src/image/ImageFrame.h
    src/image/ImageGeometry.cpp
    src/image/ImageGeometry.h
    src/image/ImgResampler.cpp
    src/image/ImgResampler.h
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
    src/image/ImgJPEGDecoder.h
    src/image/PngDecoder.cpp
    src/image/PngDecoder.h
    src/app/AppCommand.h
    src/app/AppController.cpp
    src/app/AppController.h
    src/app/AppServices.h
    src/app/AppViewState.h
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
    src/image/ImageFrame.cpp
    src/image/ImageFrame.h
    src/image/ImageGeometry.cpp
    src/image/ImageGeometry.h
    src/image/ImgResampler.cpp
    src/image/ImgResampler.h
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
    add_test(NAME imgvw_core_tests COMMAND imgvw_core_tests)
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
    find_package(PNG REQUIRED)
    find_package(JPEG REQUIRED)
    find_package(libheif CONFIG REQUIRED)
    add_library(imgvw_decoders STATIC
        src/image/ColorProfile.cpp
        src/image/IccTransform.cpp
        src/image/HeifDecoder.cpp
        src/image/ImageDecoder.cpp
        src/image/ImgJPEGDecoder.cpp
        src/image/PngDecoder.cpp
    )
    target_link_libraries(imgvw_decoders PUBLIC imgvw_core PkgConfig::LCMS
        PRIVATE PNG::PNG JPEG::JPEG heif PkgConfig::PIXBUF PkgConfig::GIO)

    enable_language(C)
    find_program(GLIB_COMPILE_RESOURCES glib-compile-resources REQUIRED)
    set(IMGVW_RESOURCES "${CMAKE_CURRENT_BINARY_DIR}/imgvw-resources.c")
    add_custom_command(
        OUTPUT "${IMGVW_RESOURCES}"
        COMMAND "${GLIB_COMPILE_RESOURCES}" linux.gresource.xml --generate-source
            --c-name imgvw --target "${IMGVW_RESOURCES}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/resources"
        DEPENDS resources/linux.gresource.xml resources/color/CGATS21_CRPC5.icc resources/color/CGATS21_CRPC5_LICENSE.txt
        VERBATIM
    )
    add_library(imgvw_linux STATIC
        src/platform/linux/LinuxSettings.cpp
        src/platform/linux/LinuxFolder.cpp
        src/platform/linux/LinuxFrameCache.cpp
        src/platform/linux/LinuxPixelStore.cpp
        src/platform/linux/LinuxImageFile.cpp
        src/platform/linux/LinuxCmykProfile.cpp
        "${IMGVW_RESOURCES}"
    )
    target_include_directories(imgvw_linux PUBLIC src/platform/linux)
    target_link_libraries(imgvw_linux PUBLIC imgvw_decoders PkgConfig::GIO)

    add_executable(imgvw
        src/ui/gtk/GtkApplication.cpp
        src/ui/gtk/GtkViewerWindow.cpp
        src/ui/gtk/GtkViewerWindow.h
        src/ui/gtk/GtkMenusAndDialogs.cpp
    )
    target_link_libraries(imgvw PRIVATE imgvw_linux imgvw_decoders PkgConfig::GTK4)
    target_compile_options(imgvw PRIVATE -Wall -Wextra -Wpedantic)

    include(GNUInstallDirs)
    set(IMGVW_DESKTOP_EXEC "${CMAKE_INSTALL_FULL_BINDIR}/imgvw")
    configure_file(
        packaging/linux/com.macote.ImgVw.desktop.in
        "${CMAKE_CURRENT_BINARY_DIR}/com.macote.ImgVw.desktop"
        @ONLY
    )
    configure_file(
        packaging/linux/com.macote.ImgVw.servicemenu.desktop.in
        "${CMAKE_CURRENT_BINARY_DIR}/com.macote.ImgVw.servicemenu.desktop"
        @ONLY
    )
    install(TARGETS imgvw RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/com.macote.ImgVw.desktop"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/com.macote.ImgVw.servicemenu.desktop"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/kio/servicemenus"
        RENAME com.macote.ImgVw.desktop
        PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
    install(FILES resources/ImgVw.svg
        DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps"
        RENAME com.macote.ImgVw.svg)

    if(IMGVW_BUILD_PORTABLE_TESTS)
        add_executable(imgvw_removal_tests tests/LinuxRemovalTests.cpp)
        target_link_libraries(imgvw_removal_tests PRIVATE imgvw_linux)
        add_test(NAME imgvw_removal_tests COMMAND imgvw_removal_tests)
        add_executable(imgvw_settings_tests tests/LinuxSettingsTests.cpp)
        target_link_libraries(imgvw_settings_tests PRIVATE imgvw_linux)
        add_test(NAME imgvw_settings_tests COMMAND imgvw_settings_tests)
        add_executable(imgvw_format_tests tests/LinuxFormatTests.cpp)
        target_link_libraries(imgvw_format_tests PRIVATE imgvw_decoders PkgConfig::GIO)
        add_test(NAME imgvw_format_tests COMMAND imgvw_format_tests)
        add_executable(imgvw_folder_tests tests/LinuxFolderTests.cpp)
        target_link_libraries(imgvw_folder_tests PRIVATE imgvw_linux)
        add_test(NAME imgvw_folder_tests COMMAND imgvw_folder_tests)
        add_executable(imgvw_pixel_store_tests tests/LinuxPixelStoreTests.cpp)
        target_link_libraries(imgvw_pixel_store_tests PRIVATE imgvw_linux)
        add_test(NAME imgvw_pixel_store_tests COMMAND imgvw_pixel_store_tests)
        add_executable(imgvw_cache_tests tests/LinuxFrameCacheTests.cpp)
        target_link_libraries(imgvw_cache_tests PRIVATE imgvw_linux PNG::PNG JPEG::JPEG)
        add_test(NAME imgvw_cache_tests COMMAND imgvw_cache_tests)
        add_executable(imgvw_png_tests tests/PngDecoderTests.cpp)
        target_link_libraries(imgvw_png_tests PRIVATE imgvw_decoders PNG::PNG)
        add_test(NAME imgvw_png_tests COMMAND imgvw_png_tests)
        add_executable(imgvw_heif_tests tests/HeifDecoderTests.cpp)
        target_link_libraries(imgvw_heif_tests PRIVATE imgvw_decoders)
        add_test(NAME imgvw_heif_tests COMMAND imgvw_heif_tests
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/two-colors.heic"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/linear-rgb.heic")
        add_executable(imgvw_color_tests tests/JpegColorTests.cpp)
        target_link_libraries(imgvw_color_tests PRIVATE imgvw_linux JPEG::JPEG)
        add_test(NAME imgvw_color_tests COMMAND imgvw_color_tests
            "${CMAKE_CURRENT_SOURCE_DIR}/resources/color/CGATS21_CRPC5.icc")
        add_executable(imgvw_jpeg_tests tests/JpegDecoderTests.cpp)
        target_link_libraries(imgvw_jpeg_tests PRIVATE imgvw_decoders JPEG::JPEG)
        add_test(NAME imgvw_jpeg_tests COMMAND imgvw_jpeg_tests)
    endif()
endif()
