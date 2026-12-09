// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Fallout and Fallout 2 on the Tanmatsu: which game, where its files are,
// and how it starts (fo_tanmatsu.cpp).

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#define FO_SD_MOUNT "/sd"

typedef struct {
    int         number;      // 1 or 2
    const char* title;       // "Fallout"
    const char* data_dir;    // the game's folder on the card: data, saves, config
    const char* master_dat;  // a file that must be there
} fo_game_t;

/// The game to start: from the launcher's boot argument, or the first game
/// in this build whose data is on the card. NULL when the game file names a
/// game that is not in this build. Call once the card is mounted.
const fo_game_t* fo_tanmatsu_select(void);

/// Starts the selected game on a task of its own and returns at once.
/// `show_error` shows a text and waits for a key.
void fo_tanmatsu_start(void (*show_error)(const char* message));

#ifdef __cplusplus
}
#endif
