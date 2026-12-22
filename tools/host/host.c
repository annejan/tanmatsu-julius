// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: AGPL-3.0-only
//
// Julius on the PC with the badge's 16-bit pixels and no window: runs the
// game for a script of frames, clicks and keys, writes pictures of the
// canvas as PPM files and prints how much memory the engine asked for.
// For checking components/julius/patch_engine.py before a build goes to
// the badge.
//
//   jl_host <game folder> <output folder> [script]
//
// Script, one step a line:
//   frames N        run N frames (each 20 ms of game time)
//   click X Y       left click
//   rclick X Y      right click
//   move X Y        move the pointer
//   key NAME        press and release a key (keys.c names: "Enter", "P")
//   shot NAME       write <output folder>/NAME.ppm
//   mem             print the heap in use and its peak

#include <dirent.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "core/time.h"
#include "game/game.h"
#include "game/settings.h"
#include "game/system.h"
#include "graphics/graphics.h"
#include "graphics/screen.h"
#include "input/hotkey.h"
#include "input/keys.h"
#include "input/mouse.h"
#include "jl_pixel.h"
#include "platform/file_manager.h"
#include "sound/device.h"

#define WIDTH  800
#define HEIGHT 480

static char     base[512];
static pixel_t* canvas;
static int      quit;
static unsigned clock_ms = 1000;

// ---- memory: every malloc of the engine, by its usable size

static size_t heap_now, heap_peak;
void*         __real_malloc(size_t);
void          __real_free(void*);
void*         __real_calloc(size_t, size_t);
void*         __real_realloc(void*, size_t);

static void count(void* p, int sign) {
    if (p) {
        const size_t n = malloc_usable_size(p);
        heap_now       = sign > 0 ? heap_now + n : heap_now - n;
        if (heap_now > heap_peak) heap_peak = heap_now;
    }
}
void* __wrap_malloc(size_t n) {
    void* p = __real_malloc(n);
    count(p, 1);
    return p;
}
void* __wrap_calloc(size_t a, size_t b) {
    void* p = __real_calloc(a, b);
    count(p, 1);
    return p;
}
void* __wrap_realloc(void* old, size_t n) {
    count(old, -1);
    void* p = __real_realloc(old, n);
    count(p, 1);
    return p;
}
void __wrap_free(void* p) {
    count(p, -1);
    __real_free(p);
}

// ---- core/log.h, version, screenshot

void log_info(const char* msg, const char* s, int i) { fprintf(stderr, "INFO: %s %s %d\n", msg, s ? s : "", i); }
void log_error(const char* msg, const char* s, int i) { fprintf(stderr, "ERROR: %s %s %d\n", msg, s ? s : "", i); }
const char* system_version(void) { return "host"; }
void        graphics_save_screenshot(int full_city) { (void)full_city; }

// ---- platform/file_manager.h

static const char* full(const char* name, char* out) {
    if (!name || !*name || !strcmp(name, ".")) return strcpy(out, base);
    snprintf(out, 1024, "%s/%s", base, name);
    for (char* c = out; *c; c++)
        if (*c == '\\') *c = '/';
    return out;
}
int platform_file_manager_set_base_path(const char* path) {
    strcpy(base, path);
    return 1;
}
int platform_file_manager_list_directory_contents(const char* dir, int type, const char* ext, int (*cb)(const char*)) {
    char path[1024];
    DIR* d = opendir(full(dir, path));
    if (!d) return LIST_ERROR;
    int            match = LIST_NO_MATCH;
    struct dirent* e;
    while ((e = readdir(d))) {
        const int is_dir = e->d_type == DT_DIR;
        if (is_dir ? (!(type & TYPE_DIR) || e->d_name[0] == '.') : !(type & TYPE_FILE)) continue;
        if (!is_dir && ext && *ext) {
            const char* dot = strrchr(e->d_name, '.');
            if (!dot || strcasecmp(dot + 1, ext)) continue;
        }
        if ((match = cb(e->d_name)) == LIST_MATCH) break;
    }
    closedir(d);
    return match;
}
// The PC's file system minds the case of names, the card's does not.
int   platform_file_manager_should_case_correct_file(void) { return 1; }
int   platform_file_manager_compare_filename(const char* a, const char* b) { return strcasecmp(a, b); }
int   platform_file_manager_compare_filename_prefix(const char* f, const char* p, int n) { return strncasecmp(f, p, n); }
FILE* platform_file_manager_open_file(const char* name, const char* mode) {
    char path[1024];
    return fopen(full(name, path), mode);
}
int platform_file_manager_close_file(FILE* f) { return fclose(f); }
int platform_file_manager_remove_file(const char* name) {
    char path[1024];
    return remove(full(name, path)) == 0;
}

// ---- sound/device.h: none

void sound_device_open(void) {}
void sound_device_close(void) {}
void sound_device_init_channels(int n, char names[][CHANNEL_FILENAME_MAX]) { (void)n, (void)names; }
int  sound_device_is_channel_playing(int c) { return (void)c, 0; }
void sound_device_set_music_volume(int v) { (void)v; }
void sound_device_set_channel_volume(int c, int v) { (void)c, (void)v; }
int  sound_device_play_music(const char* f, int v) { return (void)f, (void)v, 1; }
void sound_device_play_file_on_channel(const char* f, int c, int v) { (void)f, (void)c, (void)v; }
void sound_device_play_channel(int c, int v) { (void)c, (void)v; }
void sound_device_play_channel_panned(int c, int v, int l, int r) { (void)c, (void)v, (void)l, (void)r; }
void sound_device_stop_music(void) {}
void sound_device_stop_channel(int c) { (void)c; }
void sound_device_use_custom_music_player(int b, int c, int r, const unsigned char* d, int l) { (void)b, (void)c, (void)r, (void)d, (void)l; }
void sound_device_write_custom_music_data(const unsigned char* d, int l) { (void)d, (void)l; }
void sound_device_use_default_music_player(void) {}

// ---- game/system.h

void        system_exit(void) { quit = 1; }
void        system_resize(int w, int h) { (void)w, (void)h; }
void        system_center(void) {}
int         system_is_fullscreen_only(void) { return 1; }
void        system_set_fullscreen(int f) { (void)f; }
int         system_scale_display(int p) { return (void)p, 100; }
int         system_can_scale_display(int* a, int* b) { return (void)a, (void)b, 0; }
void        system_init_cursors(int p) { (void)p; }
void        system_set_cursor(int id) { (void)id; }
key_type    system_keyboard_key_for_symbol(const char* n) { return (void)n, KEY_TYPE_NONE; }
const char* system_keyboard_key_name(key_type k) { return (void)k, ""; }
const char* system_keyboard_key_modifier_name(key_modifier_type m) { return (void)m, ""; }
void        system_keyboard_set_input_rect(int x, int y, int w, int h) { (void)x, (void)y, (void)w, (void)h; }
void        system_keyboard_show(void) {}
void        system_keyboard_hide(void) {}
void        system_start_text_input(void) {}
void        system_stop_text_input(void) {}
void        system_mouse_set_relative_mode(int e) { (void)e; }
void        system_mouse_get_relative_state(int* x, int* y) {
    if (x) *x = 0;
    if (y) *y = 0;
}
void     system_move_mouse_cursor(int dx, int dy) { (void)dx, (void)dy; }
void     system_set_mouse_position(int* x, int* y) { (void)x, (void)y; }
color_t* system_create_framebuffer(int w, int h) {
    free(canvas);
    canvas = calloc((size_t)w * h, sizeof(pixel_t));
    return (color_t*)canvas;
}

// ---- the script

static void frame(void) {
    clock_ms += 20;
    time_set_millis(clock_ms);
    game_run();
    game_draw();
}

static void shot(const char* dir, const char* name) {
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s.ppm", dir, name);
    FILE* f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", WIDTH, HEIGHT);
    for (int i = 0; i < WIDTH * HEIGHT; i++) {
        const pixel_t       p      = canvas[i];
        const unsigned char rgb[3] = {(p >> 11) << 3 | (p >> 13), ((p >> 5) & 0x3f) << 2 | ((p >> 9) & 3), (p & 0x1f) << 3 | ((p >> 2) & 7)};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s <game folder> <output folder> [script]\n", argv[0]);
        return 2;
    }
    platform_file_manager_set_base_path(argv[1]);
    if (!game_pre_init()) return fprintf(stderr, "game_pre_init failed\n"), 1;
    setting_set_display(1, WIDTH, HEIGHT);
    screen_set_resolution(WIDTH, HEIGHT);
    time_set_millis(clock_ms);
    if (!game_init()) return fprintf(stderr, "game_init failed\n"), 1;
    mouse_set_inside_window(1);
    mouse_set_window_focus(1);
    printf("after game_init: heap %.2f MB, peak %.2f MB\n", heap_now / 1e6, heap_peak / 1e6);

    FILE* script = argc > 3 ? fopen(argv[3], "r") : NULL;
    char  line[256];
    while (script && !quit && fgets(line, sizeof(line), script)) {
        char word[32], arg[64] = "";
        int  x = 0, y = 0;
        if (sscanf(line, "%31s", word) != 1 || word[0] == '#') continue;
        if (!strcmp(word, "frames") && sscanf(line, "%*s %d", &x) == 1) {
            while (x-- > 0 && !quit) frame();
        } else if ((!strcmp(word, "click") || !strcmp(word, "rclick")) && sscanf(line, "%*s %d %d", &x, &y) == 2) {
            const int right = word[0] == 'r';
            mouse_set_position(x, y);
            frame();
            right ? mouse_set_right_down(1) : mouse_set_left_down(1);
            frame();
            right ? mouse_set_right_down(0) : mouse_set_left_down(0);
            frame();
        } else if (!strcmp(word, "move") && sscanf(line, "%*s %d %d", &x, &y) == 2) {
            mouse_set_position(x, y);
            frame();
        } else if (!strcmp(word, "key") && sscanf(line, "%*s %63[^\n]", arg) == 1) {
            key_type          key;
            key_modifier_type mods;
            if (key_combination_from_name(arg, &key, &mods)) {
                hotkey_key_pressed(key, mods, 0);
                frame();
                hotkey_key_released(key, mods);
                frame();
            } else {
                fprintf(stderr, "no key %s\n", arg);
            }
        } else if (!strcmp(word, "shot") && sscanf(line, "%*s %63s", arg) == 1) {
            shot(argv[2], arg);
        } else if (!strcmp(word, "mem")) {
            printf("heap %.2f MB, peak %.2f MB\n", heap_now / 1e6, heap_peak / 1e6);
        }
    }
    printf("end: heap %.2f MB, peak %.2f MB\n", heap_now / 1e6, heap_peak / 1e6);
    return 0;
}
