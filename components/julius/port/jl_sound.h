// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

// The codec's volume, 0 to 100, kept in JL_GAME_DIR/volume.txt (jl_input.c).
int jl_sound_volume(void);

// Stops the output before the badge goes back to the launcher.
void jl_sound_shutdown(void);

// Microseconds spent in the mixer since the start, for the heartbeat.
extern unsigned long long jl_sound_mix_us;
