# The build's version string, written into mm_version.cpp (CMakeLists.txt: at configure, and again at every build, so a
# commit made since the last configure is the one named). -DOUT=<file> -DSRC=<repo> -DVERSION=<release tag, or empty>
# A release tag (v1.2.3) is said as it is; anything else is "dev", with the commit when git can say it.
if(VERSION MATCHES "^v[0-9][0-9A-Za-z.+-]*$")
    set(_v "${VERSION}")
else()
    execute_process(COMMAND git rev-parse --short=8 HEAD WORKING_DIRECTORY "${SRC}"
                    OUTPUT_VARIABLE _c OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE _r)
    if(_r EQUAL 0 AND _c MATCHES "^[0-9a-f]+$")
        set(_v "dev \\xC2\\xB7 \" \"${_c}")       # (split: a hex escape would run on into the commit's digits)
    else()
        set(_v "dev")
    endif()
endif()
file(CONFIGURE OUTPUT "${OUT}" CONTENT "// generated: tools/version.cmake
namespace mm { extern const char* const BUILD_VERSION; const char* const BUILD_VERSION = \"${_v}\"; }
" @ONLY)
