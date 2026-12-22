// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

// Starts the input task: the badge's keys, a USB mouse or keyboard, the
// pointer on the arrow keys, the volume keys and the power button.
void jl_input_start(void);
void jl_input_stop(void);

// The size of the picture the pointer moves in.
void jl_input_set_screen(int width, int height);

// Where the pointer is now.
void jl_input_pointer(int* x, int* y);

// Hands what came in since the last call to the game. On the game task.
void jl_input_pump(void);
