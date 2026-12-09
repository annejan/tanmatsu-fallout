// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// What the SDL2 shim files (sdl2_*.c) share with each other and with the
// rest of the port.

#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/// How many frames the game has shown.
unsigned sdl2_video_frame_number(void);

/// Show or hide the frame rate in the corner of the picture.
void sdl2_video_toggle_fps(void);

/// Size of the game's picture, or 640x480 before it set one.
void sdl2_video_size(int* w, int* h);

// Fallout 2: the next present shows only this part of the screen (a film).
void sdl2_video_film_rect(int x, int y, int w, int h);

/// Stop taking the badge's input events, so that the error screen can.
void sdl2_events_stop(void);

/// Keep the reason the game stops: exit() shows it on the panel
/// (fo_tanmatsu.cpp).
void sdl2_tanmatsu_error_text(const char* text);

/// The power button, from the game's task: ask the game to stop.
void sdl2_tanmatsu_leave(void);

/// Back to the launcher at once. Does not return.
void sdl2_tanmatsu_quit(void);

#ifdef __cplusplus
}
#endif
