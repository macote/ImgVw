if(NOT DEFINED CACHE_FILE OR NOT EXISTS "${CACHE_FILE}")
    message(FATAL_ERROR "libheif CMakeCache.txt was not found: ${CACHE_FILE}")
endif()

file(READ "${CACHE_FILE}" _cache_content)

set(_required_entries
    "BUILD_SHARED_LIBS:BOOL=OFF"
    "ENABLE_PLUGIN_LOADING:BOOL=OFF"
    "PLUGIN_DIRECTORY:STRING=libheif"
    "WITH_LIBDE265:BOOL=ON"
    "WITH_LIBDE265_PLUGIN:BOOL=OFF"
    "WITH_X265:BOOL=OFF"
    "WITH_AOM_DECODER:BOOL=OFF"
    "WITH_DAV1D:BOOL=OFF"
)

foreach(_entry IN LISTS _required_entries)
    string(FIND "${_cache_content}" "${_entry}" _pos)
    if(_pos EQUAL -1)
        message(FATAL_ERROR "Unexpected libheif configuration: '${_entry}' was not found in ${CACHE_FILE}")
    endif()
endforeach()
