// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <stdint.h>

typedef struct {
    uint32_t frames;
    uint32_t run_us, draw_us, present_us;  // sums over the frames
} jl_game_stats_t;

// Runs Julius with a canvas of this size until the player quits. Returns
// NULL, or the reason it could not start.
const char* jl_game_run(int width, int height);

// Makes jl_game_run() return after the frame it is in (power button).
void jl_game_ask_quit(void);

// The frame times since the last call, for the heartbeat.
void jl_game_take_stats(jl_game_stats_t* out);
