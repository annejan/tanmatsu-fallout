# The port layer shared by Fallout and Fallout 2: an SDL2 shim on the badge
# (port/sdl2_*.c, with SDL 2.26.1's headers in shim/), the display, sound,
# log and crash record shared with the other Tanmatsu ports, the start-up
# glue (port/fo_tanmatsu.cpp), and the two small libraries the engines
# fetch at configure time upstream: fpattern (both) and adecode (Fallout's
# sound decoder), as pinned submodules in 3rdparty/.

set(TP ${CMAKE_CURRENT_LIST_DIR}/3rdparty)
if(NOT EXISTS ${TP}/fpattern/src/fpattern.c OR NOT EXISTS ${TP}/adecode/src/adecode.c)
    message(FATAL_ERROR "fpattern or adecode is missing. Run: git submodule update --init")
endif()

set(port_srcs
    port/audio_out.c
    port/crashlog.c
    port/display.c
    port/fo_tanmatsu.cpp
    port/panel_refresh.c
    port/sdl2_audio.c
    port/sdl2_core.c
    port/sdl2_events.c
    port/sdl2_video.c
    port/sdlog.c
    port/usb_mouse.c
)
set(lib_srcs
    ${TP}/fpattern/src/fpattern.c
    ${TP}/adecode/src/adecode.c
)

idf_component_register(
    SRCS ${port_srcs} ${lib_srcs}
    INCLUDE_DIRS port shim ${TP}/fpattern/include ${TP}/adecode/include
    REQUIRES badge-bsp
    PRIV_REQUIRES badge_hid esp_driver_i2s esp_driver_ppa esp_lcd esp_mm esp_pm esp_timer esp_app_format appfs
    LDFRAGMENTS linker.lf
)

set_property(SOURCE ${lib_srcs} APPEND PROPERTY COMPILE_OPTIONS -w)
# fpattern picks its path rules from the O/S macros: Unix ones here.
set_property(SOURCE ${TP}/fpattern/src/fpattern.c APPEND PROPERTY COMPILE_DEFINITIONS unix=1)
set_property(SOURCE port/fo_tanmatsu.cpp APPEND PROPERTY COMPILE_OPTIONS -std=gnu++17)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)

# exit() goes back to the launcher; the file functions put the game's
# folder in front of a relative path, and fclose() keeps .dat archives
# open for the next fopen(), getcwd() and chdir() stand in for a working
# folder (port/fo_tanmatsu.cpp); the panel
# driver's callbacks go through port/panel_refresh.c.
foreach(sym exit fopen fclose open opendir stat access unlink remove rename mkdir getcwd chdir
        esp_lcd_dpi_panel_register_event_callbacks)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${sym}")
endforeach()
if(NOT FO_RELEASE)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler")
endif()
