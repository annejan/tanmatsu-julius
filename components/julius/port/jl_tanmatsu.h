// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: AGPL-3.0-only
//
// Julius (Caesar III) on the Tanmatsu: the game task, the way back to the
// launcher and the paths on the SD card.

#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define JL_SD_MOUNT "/sd"
// The folder of Caesar III on the card, with c3.eng, C3.sg2, wavs/, smk/ in
// it. The user sees it as /caesar3. The log, the settings and the saved
// games are in it too, as on a PC.
#define JL_FOLDER   "/caesar3"
#define JL_GAME_DIR JL_SD_MOUNT JL_FOLDER

typedef void (*jl_fatal_fn)(const char* message);

// Starts the game in its own task. Does not return. fatal shows a message
// for errors the engine reports late.
void jl_tanmatsu_start(jl_fatal_fn fatal);

// Asks the game to quit (power button). A second call while the game does
// not react goes to the launcher at once.
void jl_tanmatsu_leave(void);

// Stops sound, display and USB, flushes the log and goes to the launcher.
void jl_tanmatsu_quit(void) __attribute__((noreturn));

// Shows a message, waits for a key and goes to the launcher.
void jl_tanmatsu_fatal(const char* message) __attribute__((noreturn));

#ifdef __cplusplus
}
#endif
