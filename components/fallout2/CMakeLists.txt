# Fallout 2 (fallout2-ce) as an ESP-IDF component, beside Fallout
# (components/fallout1) in the same binary.
#
# The engine comes from the fallout2-ce/ submodule, unchanged. The source
# list is read from upstream's own CMakeLists.txt (every "src/....cc" in
# it), so that a submodule bump picks up added or removed files. The
# platform (SDL2, the panel, sound, input, files) comes from
# components/fallout_port, as for Fallout.
#
# The two engines must not clash: nearly all of each engine is in
# namespace fallout, which is renamed here with -Dfallout=fo2, and main()
# becomes fallout2_main(), which port/fo_tanmatsu.cpp starts.
#
# Fallout 2 also needs zlib (saved games and some data are gzip files):
# the 3rdparty/zlib submodule, zlib 1.3.1, as upstream fetches it.

set(FO ${CMAKE_CURRENT_LIST_DIR}/fallout2-ce)
set(ZL ${CMAKE_CURRENT_LIST_DIR}/3rdparty/zlib)
if(NOT EXISTS ${FO}/src/game.cc OR NOT EXISTS ${ZL}/zlib.h)
    message(FATAL_ERROR "fallout2-ce or zlib is missing. Run: git submodule update --init")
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
function(fo2_patched_copy rel)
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

# compat_resolve_path() finds the case of each part of a path by reading
# the whole folder (opendir, readdir), for every file the game opens or
# looks for. FatFS on the card ignores case, so on the badge it does
# nothing. gameDbInit() looks for patch000.dat to patch999.dat: that took
# 20 s before the first picture.
fo2_patched_copy(src/platform_compat.cc
    "void compat_resolve_path(char* path)\n{\n#ifndef _WIN32"
    "void compat_resolve_path(char* path)\n{\n#if 0 // Tanmatsu: FatFS ignores case")
list(REMOVE_ITEM engine_srcs ${FO}/src/platform_compat.cc)
list(APPEND engine_srcs ${GEN}/platform_compat.cc)

# The films (movie.cc, direct mode) are drawn into the game's screen at
# their own size. Tell the display where, so that it shows only the film,
# scaled to the panel's height, as it does for Fallout's films
# (port/sdl2_video.c).
# (No semicolons in the texts: CMake would split them. The declaration
# comes from sdl2_tanmatsu.h, included for this file only.)
fo2_patched_copy(src/movie.cc
    "    _scr_blit(pixels, src_width, src_height, src_x, src_y, dst_width, dst_height, dst_x, dst_y)"
    "    sdl2_video_film_rect(dst_x, dst_y, dst_width, dst_height), _scr_blit(pixels, src_width, src_height, src_x, src_y, dst_width, dst_height, dst_x, dst_y)")
set_property(SOURCE ${GEN}/movie.cc APPEND PROPERTY COMPILE_OPTIONS
    -include ${CMAKE_CURRENT_LIST_DIR}/../fallout_port/port/sdl2_tanmatsu.h)
list(REMOVE_ITEM engine_srcs ${FO}/src/movie.cc)
list(APPEND engine_srcs ${GEN}/movie.cc)

set(zlib_srcs
    ${ZL}/adler32.c ${ZL}/compress.c ${ZL}/crc32.c ${ZL}/deflate.c
    ${ZL}/gzclose.c ${ZL}/gzlib.c ${ZL}/gzread.c ${ZL}/gzwrite.c
    ${ZL}/infback.c ${ZL}/inffast.c ${ZL}/inflate.c ${ZL}/inftrees.c
    ${ZL}/trees.c ${ZL}/uncompr.c ${ZL}/zutil.c
)

idf_component_register(
    SRCS ${engine_srcs} ${zlib_srcs}
    PRIV_REQUIRES fallout_port
    LDFRAGMENTS linker.lf
)

# Upstream's options: C++17, its src/ folder on the include path. The folder
# is given per file (-I), not to the component, so that the two engines'
# headers of the same name never meet.
set_property(SOURCE ${engine_srcs} APPEND PROPERTY COMPILE_OPTIONS
    -std=gnu++17 -I${FO}/src -I${ZL} -w -Dfallout=fo2 -Dmain=fallout2_main)
# zlib: its POSIX file functions come from unistd.h.
set_property(SOURCE ${zlib_srcs} APPEND PROPERTY COMPILE_OPTIONS
    -I${ZL} -w -DZ_HAVE_UNISTD_H)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)

# port/fo_tanmatsu.cpp refers to fallout2_main() weakly, so that a build
# without this engine still links; a weak reference does not pull the
# object out of the library, so name it here.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--undefined=_Z13fallout2_mainiPPc")
