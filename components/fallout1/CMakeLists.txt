# Fallout (fallout1-ce) as an ESP-IDF component.
#
# The engine comes from the fallout1-ce/ submodule, unchanged. The source
# list is read from upstream's own CMakeLists.txt (every "src/....cc" in
# it), so that a submodule bump picks up added or removed files. The
# platform (SDL2, the panel, sound, input, files) comes from
# components/fallout_port.
#
# Fallout 2 goes into the same binary (components/fallout2), so the two
# engines must not clash: nearly all of each engine is in namespace
# fallout, which is renamed here with -Dfallout=fo1, and main() becomes
# fallout1_main(), which port/fo_tanmatsu.cpp starts.

set(FO ${CMAKE_CURRENT_LIST_DIR}/fallout1-ce)
if(NOT EXISTS ${FO}/src/game/game.cc)
    message(FATAL_ERROR "fallout1-ce is missing. Run: git submodule update --init")
endif()

file(READ ${FO}/CMakeLists.txt upstream_cmake)
string(REGEX MATCHALL "\"src/[^\"]+\\.cc\"" quoted "${upstream_cmake}")
# Not for the badge: the iOS and Android platform files.
list(FILTER quoted EXCLUDE REGEX "src/platform/")
set(engine_srcs "")
foreach(q ${quoted})
    string(REPLACE "\"" "" rel "${q}")
    list(APPEND engine_srcs ${FO}/${rel})
endforeach()
list(LENGTH engine_srcs n)
if(n LESS 100)
    message(FATAL_ERROR "Read only ${n} sources from ${FO}/CMakeLists.txt")
endif()

# A patched copy of an upstream file: each pair is text to find and text to
# put in its place. If upstream changes and a text is gone, configure stops.
set(GEN ${CMAKE_CURRENT_BINARY_DIR}/generated)
function(fo1_patched_copy rel)
    file(READ ${FO}/${rel} text)
    set(pairs ${ARGN})
    list(LENGTH pairs n)
    math(EXPR last "${n} - 1")
    foreach(i RANGE 0 ${last} 2)
        math(EXPR j "${i} + 1")
        list(GET pairs ${i} from)
        list(GET pairs ${j} to)
        string(FIND "${text}" "${from}" at)
        if(at EQUAL -1)
            message(FATAL_ERROR "${rel} changed upstream: \"${from}\" is gone. Check the patch in ${CMAKE_CURRENT_LIST_FILE}")
        endif()
        string(REPLACE "${from}" "${to}" text "${text}")
    endforeach()
    get_filename_component(name ${rel} NAME)
    file(WRITE ${GEN}/${name}.new "${text}")
    configure_file(${GEN}/${name}.new ${GEN}/${name} COPYONLY)
endfunction()

# The films' decoder: getOffset() returns uint8_t, so a negative motion
# offset wraps and blocks land in the wrong place (blocky films; upstream
# issues #194, #136, #241; fixed by the open pull requests #188 and #195,
# this is #195's change).
fo1_patched_copy(src/movie_lib.cc
    "static uint8_t getOffset(uint16_t v);" "static int getOffset(uint16_t v);"
    "uint8_t getOffset(uint16_t v)\n{" "int getOffset(uint16_t v)\n{")
list(REMOVE_ITEM engine_srcs ${FO}/src/movie_lib.cc)
list(APPEND engine_srcs ${GEN}/movie_lib.cc)

# compat_resolve_path() finds the case of each part of a path by reading
# the whole folder (opendir, readdir), for every file the game opens or
# looks for. FatFS on the card ignores case, so on the badge it does
# nothing. (Fallout 2 looked for patch000.dat to patch999.dat that way:
# 20 s before the first picture.)
fo1_patched_copy(src/platform_compat.cc
    "void compat_resolve_path(char* path)\n{\n#ifndef _WIN32"
    "void compat_resolve_path(char* path)\n{\n#if 0 // Tanmatsu: FatFS ignores case")
list(REMOVE_ITEM engine_srcs ${FO}/src/platform_compat.cc)
list(APPEND engine_srcs ${GEN}/platform_compat.cc)

idf_component_register(
    SRCS ${engine_srcs}
    PRIV_REQUIRES fallout_port
    LDFRAGMENTS linker.lf
)

# Upstream's options: C++17, its src/ folder on the include path. The folder
# is given per file (-I), not to the component, so that the two engines'
# headers of the same name never meet.
set_property(SOURCE ${engine_srcs} APPEND PROPERTY COMPILE_OPTIONS
    -std=gnu++17 -I${FO}/src -w -Dfallout=fo1 -Dmain=fallout1_main)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)

# port/fo_tanmatsu.cpp refers to fallout1_main() weakly, so that a build
# without this engine still links; a weak reference does not pull the
# object out of the library, so name it here.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--undefined=_Z13fallout1_mainiPPc")
