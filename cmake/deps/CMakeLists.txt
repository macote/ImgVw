cmake_minimum_required(VERSION 3.20)

project(ImgVwDeps LANGUAGES C CXX)

include("${CMAKE_CURRENT_LIST_DIR}/../CheckMinGWRuntime.cmake")
include(ExternalProject)

set(IMGVW_DEPS_PREFIX "${CMAKE_BINARY_DIR}/install" CACHE PATH
    "Install prefix for built static third-party libraries")

set(IMGVW_LIBJPEG_TURBO_VERSION "3.1.4.1" CACHE STRING "libjpeg-turbo release version")
set(IMGVW_LIBJPEG_TURBO_URL
    "https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/${IMGVW_LIBJPEG_TURBO_VERSION}/libjpeg-turbo-${IMGVW_LIBJPEG_TURBO_VERSION}.tar.gz"
    CACHE STRING "libjpeg-turbo source archive URL")
set(IMGVW_LIBJPEG_TURBO_SHA256
    "ecae8008e2cc9ade2f2c1bb9d5e6d4fb73e7c433866a056bd82980741571a022"
    CACHE STRING "libjpeg-turbo archive SHA-256")
set(IMGVW_LIBJPEG_TURBO_SOURCE_DIR "" CACHE PATH
    "Optional local libjpeg-turbo source directory override")

set(IMGVW_LCMS2_VERSION "2.19.1" CACHE STRING "Little-CMS release version")
set(IMGVW_LCMS2_URL
    "https://github.com/mm2/Little-CMS/releases/download/lcms${IMGVW_LCMS2_VERSION}/lcms2-${IMGVW_LCMS2_VERSION}.tar.gz"
    CACHE STRING "Little-CMS source archive URL")
set(IMGVW_LCMS2_SHA256
    "bfc54f7bab59fbc921012014a8032e4cba4abd46db47d46b76416a8c0b2815c8"
    CACHE STRING "Little-CMS archive SHA-256")
set(IMGVW_LCMS2_SOURCE_DIR "" CACHE PATH
    "Optional local Little-CMS source directory override")

set(IMGVW_LIBDE265_VERSION "1.1.1" CACHE STRING "libde265 release version")
set(IMGVW_LIBDE265_URL
    "https://github.com/strukturag/libde265/releases/download/v${IMGVW_LIBDE265_VERSION}/libde265-${IMGVW_LIBDE265_VERSION}.tar.gz"
    CACHE STRING "libde265 source archive URL")
set(IMGVW_LIBDE265_SHA256
    "fd48a927e94ed74fc7ce8829d222b9d8599fcbfe8b6448ba66705babc56ab219"
    CACHE STRING "libde265 archive SHA-256")
set(IMGVW_LIBDE265_SOURCE_DIR "" CACHE PATH
    "Optional local libde265 source directory override (for LGPL relinking)")

set(IMGVW_LIBHEIF_VERSION "1.23.0" CACHE STRING "libheif release version")
set(IMGVW_LIBHEIF_URL
    "https://github.com/strukturag/libheif/releases/download/v${IMGVW_LIBHEIF_VERSION}/libheif-${IMGVW_LIBHEIF_VERSION}.tar.gz"
    CACHE STRING "libheif source archive URL")
set(IMGVW_LIBHEIF_SHA256
    "4c9182b18897617182eed12ab5eb9f9d855b3aa3a736d6bdb31abc034ec7d393"
    CACHE STRING "libheif archive SHA-256")
set(IMGVW_LIBHEIF_SOURCE_DIR "" CACHE PATH
    "Optional local libheif source directory override (for LGPL relinking)")

option(IMGVW_DEPS_REQUIRE_SIMD "Require NASM and libjpeg-turbo SIMD support" OFF)
option(IMGVW_DEPS_WITH_SIMD "Enable SIMD assembly in libjpeg-turbo when NASM is available" ON)

set(_download_timestamp_arg "")
if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.24")
    set(_download_timestamp_arg DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
endif()

set(_common_c_flags "${CMAKE_C_FLAGS}")
set(_common_cxx_flags "${CMAKE_CXX_FLAGS}")
if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Windows")
    string(APPEND _common_c_flags " -DWINVER=0x0501 -D_WIN32_WINNT=0x0501")
    string(APPEND _common_cxx_flags " -DWINVER=0x0501 -D_WIN32_WINNT=0x0501")
endif()

set(_common_cmake_args
    "-DCMAKE_BUILD_TYPE=Release"
    "-DCMAKE_INSTALL_PREFIX=${IMGVW_DEPS_PREFIX}"
    "-DCMAKE_INSTALL_LIBDIR=lib"
    "-DCMAKE_C_FLAGS=${_common_c_flags}"
)
if(NOT (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Windows"))
    list(APPEND _common_cmake_args "-DCMAKE_POSITION_INDEPENDENT_CODE=ON")
endif()

if(CMAKE_TOOLCHAIN_FILE)
    get_filename_component(_toolchain_abs "${CMAKE_TOOLCHAIN_FILE}" ABSOLUTE)
    list(APPEND _common_cmake_args "-DCMAKE_TOOLCHAIN_FILE=${_toolchain_abs}")
else()
    foreach(_var
        CMAKE_C_COMPILER
        CMAKE_CXX_COMPILER
        CMAKE_RC_COMPILER
        CMAKE_SYSTEM_NAME
        CMAKE_SYSTEM_PROCESSOR
        CMAKE_OSX_ARCHITECTURES
        CMAKE_OSX_DEPLOYMENT_TARGET
    )
        if(DEFINED ${_var} AND NOT "${${_var}}" STREQUAL "")
            list(APPEND _common_cmake_args "-D${_var}=${${_var}}")
        endif()
    endforeach()
endif()

if(CMAKE_MAKE_PROGRAM)
    list(APPEND _common_cmake_args "-DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}")
endif()

set(_jpeg_simd_flag "OFF")
if(IMGVW_DEPS_REQUIRE_SIMD)
    find_program(IMGVW_REQUIRED_NASM NAMES nasm REQUIRED)
    set(IMGVW_NASM_EXECUTABLE "${IMGVW_REQUIRED_NASM}")
    set(_jpeg_simd_flag "ON")
elseif(IMGVW_DEPS_WITH_SIMD)
    find_program(IMGVW_NASM_EXECUTABLE NAMES nasm yasm)
    if(IMGVW_NASM_EXECUTABLE)
        set(_jpeg_simd_flag "ON")
    else()
        message(WARNING "NASM/YASM not found; building libjpeg-turbo without SIMD acceleration.")
    endif()
endif()

if(IMGVW_LIBJPEG_TURBO_SOURCE_DIR)
    set(_jpeg_source_args SOURCE_DIR "${IMGVW_LIBJPEG_TURBO_SOURCE_DIR}")
else()
    set(_jpeg_source_args
        URL "${IMGVW_LIBJPEG_TURBO_URL}"
        URL_HASH "SHA256=${IMGVW_LIBJPEG_TURBO_SHA256}"
        ${_download_timestamp_arg}
    )
endif()

set(_jpeg_extra_args
    "-DENABLE_SHARED=OFF"
    "-DENABLE_STATIC=ON"
    "-DWITH_TURBOJPEG=ON"
    "-DWITH_JAVA=OFF"
    "-DWITH_TESTS=OFF"
    "-DWITH_TOOLS=OFF"
    "-DWITH_SIMD=${_jpeg_simd_flag}"
    "-DREQUIRE_SIMD=${IMGVW_DEPS_REQUIRE_SIMD}"
)
if(IMGVW_NASM_EXECUTABLE)
    list(APPEND _jpeg_extra_args "-DCMAKE_ASM_NASM_COMPILER=${IMGVW_NASM_EXECUTABLE}")
endif()

ExternalProject_Add(imgvw_dep_libjpeg_turbo
    PREFIX "${CMAKE_BINARY_DIR}/ep/libjpeg-turbo"
    ${_jpeg_source_args}
    CMAKE_ARGS
        ${_common_cmake_args}
        "-DCMAKE_CXX_FLAGS=${_common_cxx_flags}"
        ${_jpeg_extra_args}
)

if(IMGVW_LCMS2_SOURCE_DIR)
    set(_lcms_source_args SOURCE_DIR "${IMGVW_LCMS2_SOURCE_DIR}")
else()
    set(_lcms_source_args
        URL "${IMGVW_LCMS2_URL}"
        URL_HASH "SHA256=${IMGVW_LCMS2_SHA256}"
        ${_download_timestamp_arg}
    )
endif()

ExternalProject_Add(imgvw_dep_lcms2
    PREFIX "${CMAKE_BINARY_DIR}/ep/lcms2"
    ${_lcms_source_args}
    CMAKE_ARGS
        ${_common_cmake_args}
        "-DCMAKE_CXX_FLAGS=${_common_cxx_flags}"
        "-DLCMS2_BUILD_SHARED=OFF"
        "-DLCMS2_BUILD_STATIC=ON"
        "-DLCMS2_BUILD_TOOLS=OFF"
        "-DLCMS2_BUILD_TESTS=OFF"
        "-DLCMS2_WITH_FASTFLOAT=OFF"
        "-DLCMS2_WITH_THREADED_PLUGIN=OFF"
)

if(IMGVW_LIBDE265_SOURCE_DIR)
    set(_de265_source_args SOURCE_DIR "${IMGVW_LIBDE265_SOURCE_DIR}")
else()
    set(_de265_source_args
        URL "${IMGVW_LIBDE265_URL}"
        URL_HASH "SHA256=${IMGVW_LIBDE265_SHA256}"
        ${_download_timestamp_arg}
    )
endif()

ExternalProject_Add(imgvw_dep_libde265
    PREFIX "${CMAKE_BINARY_DIR}/ep/libde265"
    ${_de265_source_args}
    CMAKE_ARGS
        ${_common_cmake_args}
        "-DCMAKE_CXX_FLAGS=${_common_cxx_flags}"
        "-DBUILD_SHARED_LIBS=OFF"
        "-DENABLE_DECODER=ON"
        "-DENABLE_ENCODER=OFF"
        "-DENABLE_SDL=OFF"
        "-DENABLE_SHERLOCK265=OFF"
        "-DENABLE_INTERNAL_DEVELOPMENT_TOOLS=OFF"
        "-DWITH_FUZZERS=OFF"
        "-DFORCE_FULL_VISIBILITY=ON"
        "-DENABLE_AVX2=OFF"
        "-DENABLE_AVX512=OFF"
)

if(IMGVW_LIBHEIF_SOURCE_DIR)
    set(_heif_source_args SOURCE_DIR "${IMGVW_LIBHEIF_SOURCE_DIR}")
else()
    set(_heif_source_args
        URL "${IMGVW_LIBHEIF_URL}"
        URL_HASH "SHA256=${IMGVW_LIBHEIF_SHA256}"
        ${_download_timestamp_arg}
    )
endif()

set(_heif_cxx_flags "${_common_cxx_flags} -DLIBDE265_STATIC_BUILD")
set(_heif_find_roots "${IMGVW_DEPS_PREFIX}")
if(CMAKE_FIND_ROOT_PATH)
    list(APPEND _heif_find_roots ${CMAKE_FIND_ROOT_PATH})
endif()
string(REPLACE ";" "|" _heif_find_roots_escaped "${_heif_find_roots}")

set(_heif_de265_lib_arg "")
if(NOT MSVC)
    set(_heif_de265_lib_arg
        "-DLIBDE265_LIBRARY=${IMGVW_DEPS_PREFIX}/lib/${CMAKE_STATIC_LIBRARY_PREFIX}de265${CMAKE_STATIC_LIBRARY_SUFFIX}"
    )
endif()

# heifio probes optional host packages even with the command-line tools disabled.
# ImgVw links its own target TIFF library and does not use heifio converters.
if(WIN32 AND CMAKE_CROSSCOMPILING)
    set(_heif_io_args "-DCMAKE_DISABLE_FIND_PACKAGE_TIFF=ON" "-DCMAKE_DISABLE_FIND_PACKAGE_WEBP=ON")
endif()

ExternalProject_Add(imgvw_dep_libheif
    DEPENDS imgvw_dep_libde265
    PREFIX "${CMAKE_BINARY_DIR}/ep/libheif"
    ${_heif_source_args}
    LIST_SEPARATOR |
    CMAKE_ARGS
        ${_common_cmake_args}
        "-DCMAKE_CXX_FLAGS=${_heif_cxx_flags}"
        "-DCMAKE_PREFIX_PATH=${IMGVW_DEPS_PREFIX}"
        "-DCMAKE_FIND_ROOT_PATH=${_heif_find_roots_escaped}"
        "-DLIBDE265_INCLUDE_DIR=${IMGVW_DEPS_PREFIX}/include"
        ${_heif_de265_lib_arg}
        ${_heif_io_args}
        "-DPLUGIN_DIRECTORY=libheif"
        "-DBUILD_SHARED_LIBS=OFF"
        "-DBUILD_TESTING=OFF"
        "-DBUILD_DOCUMENTATION=OFF"
        "-DBUILD_DEVELOPMENT_TOOLS=OFF"
        "-DENABLE_PLUGIN_LOADING=OFF"
        "-DENABLE_EXPERIMENTAL_FEATURES=OFF"
        "-DENABLE_MULTITHREADING_SUPPORT=ON"
        "-DENABLE_PARALLEL_TILE_DECODING=OFF"
        "-DWITH_EXAMPLES=OFF"
        "-DWITH_EXAMPLE_HEIF_THUMB=OFF"
        "-DWITH_EXAMPLE_HEIF_VIEW=OFF"
        "-DWITH_GDK_PIXBUF=OFF"
        "-DWITH_LIBDE265=ON"
        "-DWITH_LIBDE265_PLUGIN=OFF"
        "-DWITH_X265=OFF"
        "-DWITH_KVAZAAR=OFF"
        "-DWITH_AOM_DECODER=OFF"
        "-DWITH_AOM_ENCODER=OFF"
        "-DWITH_DAV1D=OFF"
        "-DWITH_SvtEnc=OFF"
        "-DWITH_RAV1E=OFF"
        "-DWITH_JPEG_DECODER=OFF"
        "-DWITH_JPEG_ENCODER=OFF"
        "-DWITH_OpenJPEG_DECODER=OFF"
        "-DWITH_OpenJPEG_ENCODER=OFF"
        "-DWITH_OPENJPH_ENCODER=OFF"
        "-DWITH_FFMPEG_DECODER=OFF"
        "-DWITH_OpenH264_DECODER=OFF"
        "-DWITH_X264=OFF"
        "-DWITH_VVDEC=OFF"
        "-DWITH_VVENC=OFF"
        "-DWITH_UVG266=OFF"
        "-DWITH_UNCOMPRESSED_CODEC=OFF"
        "-DWITH_HEADER_COMPRESSION=OFF"
        "-DWITH_LIBSHARPYUV=OFF"
)

ExternalProject_Add_Step(imgvw_dep_libheif verify_config
    DEPENDEES configure
    DEPENDERS build
    COMMAND "${CMAKE_COMMAND}"
        "-DCACHE_FILE=<BINARY_DIR>/CMakeCache.txt"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/VerifyLibheifConfig.cmake"
)

# Linux uses the distribution's libpng. MinGW links the codec archives statically.
if(WIN32)
    set(IMGVW_ZLIB_URL "https://codeload.github.com/madler/zlib/tar.gz/refs/tags/v1.4" CACHE STRING "zlib source")
    set(IMGVW_ZLIB_SHA256 "4331355048e286908260fdbeaa0b8cf75ceaf2907c75855a093a6487c7032aaa" CACHE STRING "zlib SHA-256")
    set(IMGVW_LIBPNG_URL "https://codeload.github.com/pnggroup/libpng/tar.gz/refs/tags/v1.6.59" CACHE STRING "libpng source")
    set(IMGVW_LIBPNG_SHA256 "2540302a1844ad2b2b501977abecfa850f265f97b78f065a712ab4074a89f5b5" CACHE STRING "libpng SHA-256")
    set(IMGVW_TIFF_URL "https://download.osgeo.org/libtiff/tiff-4.7.2.tar.xz" CACHE STRING "libtiff source")
    set(IMGVW_TIFF_SHA256 "4996f0c4f93094719b1ca5c6279b20e588773ba8a247533e486416fb662ddb88"
        CACHE STRING "libtiff SHA-256")
    foreach(dep IN ITEMS ZLIB LIBPNG TIFF)
        set(IMGVW_${dep}_SOURCE_DIR "" CACHE PATH "Optional local ${dep} source directory override")
        if(IMGVW_${dep}_SOURCE_DIR)
            set(_${dep}_source_args SOURCE_DIR "${IMGVW_${dep}_SOURCE_DIR}")
        else()
            set(_${dep}_source_args URL "${IMGVW_${dep}_URL}" URL_HASH "SHA256=${IMGVW_${dep}_SHA256}"
                DOWNLOAD_NAME "${dep}.tar.gz" ${_download_timestamp_arg})
        endif()
    endforeach()
    ExternalProject_Add(imgvw_zlib
        ${_ZLIB_source_args}
        CMAKE_ARGS ${_common_cmake_args} -DZLIB_BUILD_SHARED=OFF -DZLIB_BUILD_TESTING=OFF
    )
    ExternalProject_Add(imgvw_tiff
        DEPENDS imgvw_zlib imgvw_dep_libjpeg_turbo
        ${_TIFF_source_args}
        CMAKE_ARGS ${_common_cmake_args}
            "-DZLIB_INCLUDE_DIR=${IMGVW_DEPS_PREFIX}/include"
            "-DZLIB_LIBRARY=${IMGVW_DEPS_PREFIX}/lib/libzs.a"
            "-DJPEG_INCLUDE_DIR=${IMGVW_DEPS_PREFIX}/include"
            "-DJPEG_LIBRARY=${IMGVW_DEPS_PREFIX}/lib/libjpeg.a"
            -DBUILD_SHARED_LIBS=OFF -Djpeg-prefer-standard=ON -Dtiff-tools=OFF -Dtiff-tests=OFF -Dtiff-contrib=OFF
            -Dtiff-docs=OFF -Dtiff-cxx=OFF -Dtiff-opengl=OFF -Dwin32-io=OFF
            -Dlibdeflate=OFF -Djbig=OFF -Dlerc=OFF -Dlzma=OFF -Dzstd=OFF -Dwebp=OFF
    )
    ExternalProject_Add(imgvw_png
        DEPENDS imgvw_zlib
        ${_LIBPNG_source_args}
        CMAKE_ARGS ${_common_cmake_args}
            "-DZLIB_INCLUDE_DIR=${IMGVW_DEPS_PREFIX}/include"
            "-DZLIB_LIBRARY=${IMGVW_DEPS_PREFIX}/lib/libzs.a"
            -DPNG_SHARED=OFF -DPNG_TESTS=OFF -DPNG_TOOLS=OFF
    )
endif()
