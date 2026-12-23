// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <stdbool.h>

#ifndef JULIUS_RELEASE
// Reads JL_GAME_DIR/autorun.txt, if it is there, and renames it.
void jl_autorun_load(void);
// One frame of the script. On the game task, in place of the player's input.
void jl_autorun_frame(void);
bool jl_autorun_active(void);
#else
static inline void jl_autorun_load(void) {
}
static inline void jl_autorun_frame(void) {
}
static inline bool jl_autorun_active(void) {
    return false;
}
#endif
