# Static MinGW linking still imports the C runtime selected by the toolchain.
if(MINGW)
    include(CheckCXXSourceCompiles)
    check_cxx_source_compiles([=[
        #include <_mingw.h>
        #ifdef _UCRT
        #error The standalone Windows build requires MSVCRT
        #endif
        int main() { return 0; }
    ]=] IMGVW_MINGW_USES_MSVCRT)
    if(NOT IMGVW_MINGW_USES_MSVCRT)
        message(FATAL_ERROR
            "The standalone Windows build requires MinGW-w64 targeting MSVCRT. "
            "Select an MSVCRT toolchain instead of UCRT and use fresh build directories "
            "and a separate dependency prefix for both ImgVw and its static dependencies.")
    endif()
endif()
