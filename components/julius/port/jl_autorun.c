// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: AGPL-3.0-only
//
// Debug builds: a script that plays the game with nobody at the badge, for
// measuring. JL_GAME_DIR/autorun.txt is renamed to autorun.done.txt before
// it runs, so a script that crashes the game does not run again. One step
// a line, the same words as tools/host/host.c:
//   wait MS         play for MS milliseconds
//   frames N        play for N frames
//   move X Y        move the pointer
//   click X Y       left click
//   rclick X Y      right click
//   key NAME        press and release a key ("P", "Ctrl S"; input/keys.c)
//   mem             log the free memory
//   quit            leave the game, as the power button does
// A click or key takes three frames. Everything else is the game's own
// input path: mouse_set_position() and hotkey_key_pressed().

#include "jl_autorun.h"

#ifndef JULIUS_RELEASE

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "input/hotkey.h"
#include "input/keys.h"
#include "input/mouse.h"
#include "jl_tanmatsu.h"

static const char TAG[] = "jl-autorun";

#define SCRIPT      JL_GAME_DIR "/autorun.txt"
#define SCRIPT_DONE JL_GAME_DIR "/autorun.done.txt"

static char*   script;       // the whole file
static char*   next_line;
static int     frames_left;  // of a "frames" step
static int64_t wait_until_us;
static int     phase;        // of a click or key: 1 down next, 2 up next
static bool    right;
static int     x, y;
static key_type          key;
static key_modifier_type mods;
static bool    is_key;

void jl_autorun_load(void) {
    FILE* f = fopen(SCRIPT, "r");
    if (f == NULL) {
        return;
    }
    script = calloc(1, 8192);
    if (script != NULL) {
        fread(script, 1, 8191, f);
    }
    fclose(f);
    remove(SCRIPT_DONE);
    rename(SCRIPT, SCRIPT_DONE);
    next_line = script;
    ESP_LOGI(TAG, "Running %s", SCRIPT);
}

bool jl_autorun_active(void) {
    return next_line != NULL;
}

void jl_autorun_frame(void) {
    if (next_line == NULL) {
        return;
    }
    // A pointer that the script put somewhere stays there.
    mouse_set_position(x, y);
    if (phase == 1) {
        if (is_key) {
            hotkey_key_pressed(key, mods, 0);
        } else if (right) {
            mouse_set_right_down(1);
        } else {
            mouse_set_left_down(1);
        }
        phase = 2;
        return;
    }
    if (phase == 2) {
        if (is_key) {
            hotkey_key_released(key, mods);
        } else if (right) {
            mouse_set_right_down(0);
        } else {
            mouse_set_left_down(0);
        }
        phase = 0;
        return;
    }
    if (frames_left > 0) {
        frames_left--;
        return;
    }
    if (esp_timer_get_time() < wait_until_us) {
        return;
    }
    while (*next_line != '\0') {
        char* line = next_line;
        char* end  = strchr(line, '\n');
        if (end != NULL) {
            *end      = '\0';
            next_line = end + 1;
        } else {
            next_line = line + strlen(line);
        }
        char word[16] = "", arg[48] = "";
        int  a = 0, b = 0;
        if (sscanf(line, "%15s", word) != 1 || word[0] == '#') {
            continue;
        }
        ESP_LOGI(TAG, "%s", line);
        if (strcmp(word, "wait") == 0 && sscanf(line, "%*s %d", &a) == 1) {
            wait_until_us = esp_timer_get_time() + (int64_t)a * 1000;
            return;
        } else if (strcmp(word, "frames") == 0 && sscanf(line, "%*s %d", &a) == 1) {
            frames_left = a;
            return;
        } else if ((strcmp(word, "click") == 0 || strcmp(word, "rclick") == 0 || strcmp(word, "move") == 0) &&
                   sscanf(line, "%*s %d %d", &a, &b) == 2) {
            x = a;
            y = b;
            if (word[0] != 'm') {
                right  = word[0] == 'r';
                is_key = false;
                phase  = 1;
            }
            return;
        } else if (strcmp(word, "key") == 0 && sscanf(line, "%*s %47[^\r\n]", arg) == 1) {
            if (key_combination_from_name(arg, &key, &mods)) {
                is_key = true;
                phase  = 1;
                return;
            }
            ESP_LOGW(TAG, "No key %s", arg);
        } else if (strcmp(word, "mem") == 0) {
            ESP_LOGI(TAG, "internal %u free, PSRAM %u free", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        } else if (strcmp(word, "quit") == 0) {
            next_line = NULL;
            jl_tanmatsu_leave();
            return;
        }
    }
    ESP_LOGI(TAG, "Script done");
    next_line = NULL;
    free(script);
    script = NULL;
}

#endif
