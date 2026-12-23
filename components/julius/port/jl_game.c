// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: AGPL-3.0-only
//
// Julius' main loop and screen for the Tanmatsu, in place of platform/
// julius.c, screen.c, cursor.c and mouse.c: game/system.h, the canvas, the
// pointer's picture and the frame loop.
//
// The canvas is one 800x480 picture of RGB565 pixels (port/jl_pixel.h) that
// the game keeps between frames: it draws a window's background only when
// the window changes. So the canvas itself never goes to the display. Each
// frame is copied to one of two pictures, the pointer is drawn on the copy,
// and tpk_display turns the copy onto the panel.

#include "jl_game.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "core/config.h"
#include "core/encoding.h"
#include "core/time.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "game/game.h"
#include "game/settings.h"
#include "game/system.h"
#include "graphics/screen.h"
#include "input/cursor.h"
#include "input/mouse.h"
#include "jl_autorun.h"
#include "jl_input.h"
#include "jl_pixel.h"
#include "tpk_crashlog.h"
#include "tpk_display.h"

static const char TAG[] = "jl-game";

#define PICTURES 2

static pixel_t*       canvas;
static int            canvas_width, canvas_height;
static uint16_t*      pictures[PICTURES];
static atomic_bool    quit_asked;
static cursor_shape   pointer_shape = CURSOR_ARROW;
static cursor_scale   pointer_scale = CURSOR_SCALE_1;
static jl_game_stats_t stats;

// ---------------------------------------------------------------- game/system.h

void system_exit(void) {
    // Called from inside a window's draw or input handler: the loop ends
    // after this frame.
    atomic_store(&quit_asked, true);
}

void jl_game_ask_quit(void) {
    atomic_store(&quit_asked, true);
}

void system_resize(int width, int height) {
    (void)width;
    (void)height;
}

void system_center(void) {
}

int system_is_fullscreen_only(void) {
    return 1;
}

void system_set_fullscreen(int fullscreen) {
    (void)fullscreen;
}

int system_scale_display(int scale_percentage) {
    (void)scale_percentage;
    return 100;
}

int system_can_scale_display(int* min_scale, int* max_scale) {
    (void)min_scale;
    (void)max_scale;
    return 0;
}

void system_init_cursors(int scale_percentage) {
    pointer_scale =
        scale_percentage <= 100 ? CURSOR_SCALE_1 : scale_percentage <= 150 ? CURSOR_SCALE_1_5 : CURSOR_SCALE_2;
}

void system_set_cursor(int cursor_id) {
    if (cursor_id >= 0 && cursor_id < CURSOR_MAX) {
        pointer_shape = (cursor_shape)cursor_id;
    }
}

// The canvas, as graphics/graphics.c (patched) uses it: 16-bit pixels.
color_t* system_create_framebuffer(int width, int height) {
    heap_caps_free(canvas);
    canvas        = heap_caps_aligned_calloc(128, 1, ((size_t)width * height * sizeof(pixel_t) + 127) & ~(size_t)127,
                                             MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    canvas_width  = width;
    canvas_height = height;
    return (color_t*)canvas;
}

// ---------------------------------------------------------------- the pointer

// Julius' pointers are text: one character a pixel, ' ' and the next two
// see-through, then black, three greys and white (platform/cursor.c).
static void draw_pointer(uint16_t* picture) {
    static const pixel_t colours[8] = {0, 0, 0, 0x0000, 0x39E7, 0x738E, 0xB596, 0xFFFF};
    const cursor*        c          = input_cursor_data(pointer_shape, pointer_scale);
    if (c == NULL) {
        return;
    }
    int px, py;
    jl_input_pointer(&px, &py);
    if (jl_autorun_active()) {
        px = mouse_get()->x;
        py = mouse_get()->y;
    }
    px -= c->hotspot_x;
    py -= c->hotspot_y;
    for (int y = 0; y < c->height; y++) {
        const int sy = py + y;
        if (sy < 0 || sy >= canvas_height) {
            continue;
        }
        const char* row = c->data + y * c->width;
        uint16_t*   dst = picture + (size_t)sy * canvas_width;
        for (int x = 0; x < c->width; x++) {
            const int sx    = px + x;
            const int index = row[x] - 32;
            if (index >= 3 && index < 8 && sx >= 0 && sx < canvas_width) {
                dst[sx] = colours[index];
            }
        }
    }
}

// ---------------------------------------------------------------- frames

static void present(void) {
    uint16_t* picture = NULL;
    for (int tries = 0; picture == NULL; tries++) {
        for (int i = 0; i < PICTURES; i++) {
            if (!tpk_display_picture_busy(pictures[i])) {
                picture = pictures[i];
                break;
            }
        }
        if (picture == NULL) {
            if (tries >= 100) {
                return;  // the display hangs: skip this frame
            }
            // Both are on their way to the panel: this is the frame pacing.
            vTaskDelay(1);
        }
    }
    memcpy(picture, canvas, (size_t)canvas_width * canvas_height * sizeof(pixel_t));
    draw_pointer(picture);
    tpk_display_present_async(picture);
}

void jl_game_take_stats(jl_game_stats_t* out) {
    *out = stats;
    memset(&stats, 0, sizeof(stats));
}

static uint32_t now_ms(void) {
    return (uint32_t)(esp_timer_get_time() / 1000);
}

const char* jl_game_run(int width, int height) {
    if (!game_pre_init()) {
        return "The game's files are not complete: c3.eng or c3_mm.eng could not be read.";
    }
    switch (encoding_get()) {
        case ENCODING_TRADITIONAL_CHINESE:
        case ENCODING_SIMPLIFIED_CHINESE:
        case ENCODING_KOREAN:
        case ENCODING_JAPANESE:
            // Their fonts take 7 to 11 MB and an alpha per pixel.
            return "The Chinese, Japanese and Korean versions of Caesar III\nare not supported on the Tanmatsu.";
        default:
            break;
    }
    for (int i = 0; i < PICTURES; i++) {
        pictures[i] = tpk_display_alloc_buffer(width, height);
        if (pictures[i] == NULL) {
            return "Not enough memory for the picture.";
        }
    }
    if (tpk_display_init(width, height) != ESP_OK) {
        return "The display did not start.";
    }
    // The whole panel, and no window to resize: "fullscreen" also turns on
    // scrolling at the screen's edge (input/scroll.c).
    setting_set_display(1, width, height);
    screen_set_resolution(width, height);
    if (canvas == NULL) {
        return "Not enough memory for the canvas.";
    }
    system_init_cursors(config_get(CONFIG_SCREEN_CURSOR_SCALE));
    jl_input_set_screen(width, height);
    time_set_millis(now_ms());
    ESP_LOGI(TAG, "game_init: PSRAM %u free", (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    // One open of c3.555 is 12 MB read and 13 MB converted, with no file
    // call in between to tell the stall detector that this is progress.
    tpk_crashlog_pause(true);
    const int started = game_init();
    tpk_crashlog_pause(false);
    if (!started) {
#ifdef JULIUS_RELEASE
        // A release build writes no log file.
        return "The game did not start: check the Caesar III files in /caesar3 on the SD card.";
#else
        return "The game did not start: see julius-log.txt in /caesar3 on the SD card.";
#endif
    }
    ESP_LOGI(TAG, "game_init done: PSRAM %u free", (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    mouse_set_inside_window(1);
    mouse_set_window_focus(1);
    jl_autorun_load();

    while (!atomic_load(&quit_asked)) {
        const int64_t t0 = esp_timer_get_time();
        tpk_crashlog_progress();
        jl_input_pump();
        jl_autorun_frame();
        jl_image_frame();
        time_set_millis(now_ms());
        game_run();
        const int64_t t1 = esp_timer_get_time();
        game_draw();
        const int64_t t2 = esp_timer_get_time();
        present();
        const int64_t t3 = esp_timer_get_time();
        stats.frames++;
        stats.run_us     += (uint32_t)(t1 - t0);
        stats.draw_us    += (uint32_t)(t2 - t1);
        stats.present_us += (uint32_t)(t3 - t2);
    }
    ESP_LOGI(TAG, "Leaving the game");
    game_exit();  // writes the settings, closes the sound
    return NULL;
}
