// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: AGPL-3.0-only
//
// Input for Julius on the Tanmatsu, in place of platform/keyboard_input.c,
// mouse.c and virtual_keyboard.c.
//
// Caesar III is a mouse game. A USB mouse works; without one the pointer is
// on the badge's keys:
//   arrows            move the pointer (faster while held)
//   Enter, Backspace  left and right mouse button; while a text box takes
//                     the keys (a name, the file window) they are themselves
//   Fn + arrows       the real arrow keys: scroll the map
//   Fn + Enter,       the other of the two: the real key, or in a text box
//   Fn + Backspace    the mouse button
//   Fn + , and .      Home and End: turn the map
//   Fn + - and =      Page Down and Page Up: game speed
//   Fn + Esc, power   back to the launcher
//   volume keys       the speaker's volume
// The badge has no Home, End or Page keys, and F1 to F6 only.
//
// One task reads the BSP's queue and the USB mouse 100 times a second and
// keeps the pointer. The engine's input functions are not safe to call from
// another task: events wait in a queue for the game task (jl_input_pump()).
// The task's shape is tanmatsu-themehospital's main/platform.c (259482e).

#include "jl_input.h"

#include <fcntl.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "badge_hid_host.h"
#include "bsp/input.h"
#include "bsp/power.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "game/system.h"
#include "input/hotkey.h"
#include "input/keyboard.h"
#include "input/keys.h"
#include "input/mouse.h"
#include "jl_autorun.h"
#include "jl_sound.h"
#include "jl_tanmatsu.h"
#include "tpk_audio.h"

static const char TAG[] = "jl-input";

// ---------------------------------------------------------------- events for the game task

typedef enum { EV_KEY_DOWN, EV_KEY_UP, EV_TEXT, EV_BUTTON, EV_WHEEL } event_type_t;

typedef struct {
    uint8_t type;
    uint8_t a;        // key_type, or the button (0 left, 1 right)
    uint8_t b;        // modifiers, or down
    int8_t  wheel;
    char    text[8];
} event_t;

static QueueHandle_t bsp_queue, game_queue;
static TaskHandle_t  input_handle;
static atomic_bool   stopping;

static void push(const event_t* event) {
    if (game_queue != NULL && xQueueSend(game_queue, event, 0) != pdTRUE) {
        ESP_LOGW(TAG, "The game does not take its input: an event is lost");
    }
}

// ---------------------------------------------------------------- the pointer

static float      pointer_x = 400, pointer_y = 240;
static atomic_int shown_x = 400, shown_y = 240;
static atomic_int screen_width = 800, screen_height = 480;
static atomic_int relative_x, relative_y;   // movement the game has not asked for yet
static atomic_bool relative_mode;
static bool       arrow_held[4];            // left, right, up, down
static int64_t    arrow_since_us, pointer_last_us;

void jl_input_set_screen(int width, int height) {
    atomic_store(&screen_width, width);
    atomic_store(&screen_height, height);
}

void jl_input_pointer(int* x, int* y) {
    *x = atomic_load(&shown_x);
    *y = atomic_load(&shown_y);
}

static void pointer_move(float dx, float dy) {
    const int before_x = (int)pointer_x, before_y = (int)pointer_y;
    if (atomic_load(&relative_mode)) {
        // The game drags the map: the pointer stays where it is.
        static float rest_x, rest_y;
        rest_x += dx;
        rest_y += dy;
        const int whole_x = (int)rest_x, whole_y = (int)rest_y;
        rest_x -= whole_x;
        rest_y -= whole_y;
        atomic_fetch_add(&relative_x, whole_x);
        atomic_fetch_add(&relative_y, whole_y);
        return;
    }
    pointer_x = fminf(fmaxf(pointer_x + dx, 0), (float)(atomic_load(&screen_width) - 1));
    pointer_y = fminf(fmaxf(pointer_y + dy, 0), (float)(atomic_load(&screen_height) - 1));
    atomic_fetch_add(&relative_x, (int)pointer_x - before_x);
    atomic_fetch_add(&relative_y, (int)pointer_y - before_y);
    atomic_store(&shown_x, (int)pointer_x);
    atomic_store(&shown_y, (int)pointer_y);
}

// 150 pixels a second at first, 600 after a second on the key.
static void pointer_keys(void) {
    const int64_t now = esp_timer_get_time();
    float         dt  = (float)(now - pointer_last_us) / 1e6f;
    pointer_last_us   = now;
    if (!(arrow_held[0] || arrow_held[1] || arrow_held[2] || arrow_held[3])) {
        arrow_since_us = now;
        return;
    }
    if (dt > 0.1f) {
        dt = 0.1f;
    }
    const float held  = (float)(now - arrow_since_us) / 1e6f;
    const float speed = 150.0f + 450.0f * fminf(held, 1.0f);
    pointer_move((arrow_held[1] - arrow_held[0]) * speed * dt, (arrow_held[3] - arrow_held[2]) * speed * dt);
}

// game/system.h, on the game task.

void system_mouse_set_relative_mode(int enabled) {
    atomic_store(&relative_mode, enabled != 0);
}

void system_mouse_get_relative_state(int* x, int* y) {
    const int dx = atomic_exchange(&relative_x, 0);
    const int dy = atomic_exchange(&relative_y, 0);
    if (x != NULL) {
        *x = dx;
    }
    if (y != NULL) {
        *y = dy;
    }
}

void system_set_mouse_position(int* x, int* y) {
    const int w = atomic_load(&screen_width), h = atomic_load(&screen_height);
    *x          = *x < 0 ? 0 : *x >= w ? w - 1 : *x;
    *y          = *y < 0 ? 0 : *y >= h ? h - 1 : *y;
    // Only touch and joystick code moves the pointer this way: the input
    // task does not read these two while it does.
    pointer_x = (float)*x;
    pointer_y = (float)*y;
    atomic_store(&shown_x, *x);
    atomic_store(&shown_y, *y);
}

void system_move_mouse_cursor(int delta_x, int delta_y) {
    int x = atomic_load(&shown_x) + delta_x;
    int y = atomic_load(&shown_y) + delta_y;
    system_set_mouse_position(&x, &y);
    mouse_set_position(x, y);
}

// ---------------------------------------------------------------- keys

static key_type scancode_to_key(uint32_t scancode) {
    static const uint8_t set1[0x59] = {
        [0x01] = KEY_TYPE_ESCAPE,      [0x02] = KEY_TYPE_1,           [0x03] = KEY_TYPE_2,
        [0x04] = KEY_TYPE_3,           [0x05] = KEY_TYPE_4,           [0x06] = KEY_TYPE_5,
        [0x07] = KEY_TYPE_6,           [0x08] = KEY_TYPE_7,           [0x09] = KEY_TYPE_8,
        [0x0A] = KEY_TYPE_9,           [0x0B] = KEY_TYPE_0,           [0x0C] = KEY_TYPE_MINUS,
        [0x0D] = KEY_TYPE_EQUALS,      [0x0E] = KEY_TYPE_BACKSPACE,   [0x0F] = KEY_TYPE_TAB,
        [0x10] = KEY_TYPE_Q,           [0x11] = KEY_TYPE_W,           [0x12] = KEY_TYPE_E,
        [0x13] = KEY_TYPE_R,           [0x14] = KEY_TYPE_T,           [0x15] = KEY_TYPE_Y,
        [0x16] = KEY_TYPE_U,           [0x17] = KEY_TYPE_I,           [0x18] = KEY_TYPE_O,
        [0x19] = KEY_TYPE_P,           [0x1A] = KEY_TYPE_LEFTBRACKET, [0x1B] = KEY_TYPE_RIGHTBRACKET,
        [0x1C] = KEY_TYPE_ENTER,       [0x1E] = KEY_TYPE_A,           [0x1F] = KEY_TYPE_S,
        [0x20] = KEY_TYPE_D,           [0x21] = KEY_TYPE_F,           [0x22] = KEY_TYPE_G,
        [0x23] = KEY_TYPE_H,           [0x24] = KEY_TYPE_J,           [0x25] = KEY_TYPE_K,
        [0x26] = KEY_TYPE_L,           [0x27] = KEY_TYPE_SEMICOLON,   [0x28] = KEY_TYPE_APOSTROPHE,
        [0x29] = KEY_TYPE_GRAVE,       [0x2B] = KEY_TYPE_BACKSLASH,   [0x2C] = KEY_TYPE_Z,
        [0x2D] = KEY_TYPE_X,           [0x2E] = KEY_TYPE_C,           [0x2F] = KEY_TYPE_V,
        [0x30] = KEY_TYPE_B,           [0x31] = KEY_TYPE_N,           [0x32] = KEY_TYPE_M,
        [0x33] = KEY_TYPE_COMMA,       [0x34] = KEY_TYPE_PERIOD,      [0x35] = KEY_TYPE_SLASH,
        [0x37] = KEY_TYPE_KP_MULTIPLY, [0x39] = KEY_TYPE_SPACE,       [0x3B] = KEY_TYPE_F1,
        [0x3C] = KEY_TYPE_F2,          [0x3D] = KEY_TYPE_F3,          [0x3E] = KEY_TYPE_F4,
        [0x3F] = KEY_TYPE_F5,          [0x40] = KEY_TYPE_F6,          [0x41] = KEY_TYPE_F7,
        [0x42] = KEY_TYPE_F8,          [0x43] = KEY_TYPE_F9,          [0x44] = KEY_TYPE_F10,
        [0x47] = KEY_TYPE_KP_7,        [0x48] = KEY_TYPE_KP_8,        [0x49] = KEY_TYPE_KP_9,
        [0x4A] = KEY_TYPE_KP_MINUS,    [0x4B] = KEY_TYPE_KP_4,        [0x4C] = KEY_TYPE_KP_5,
        [0x4D] = KEY_TYPE_KP_6,        [0x4E] = KEY_TYPE_KP_PLUS,     [0x4F] = KEY_TYPE_KP_1,
        [0x50] = KEY_TYPE_KP_2,        [0x51] = KEY_TYPE_KP_3,        [0x52] = KEY_TYPE_KP_0,
        [0x53] = KEY_TYPE_KP_PERIOD,   [0x56] = KEY_TYPE_NON_US,      [0x57] = KEY_TYPE_F11,
        [0x58] = KEY_TYPE_F12,
    };
    if (scancode < 0x59) {
        return (key_type)set1[scancode];
    }
    switch (scancode) {
        case 0xe01c:
            return KEY_TYPE_ENTER;
        case 0xe035:
            return KEY_TYPE_KP_DIVIDE;
        case 0xe047:
            return KEY_TYPE_HOME;
        case 0xe048:
            return KEY_TYPE_UP;
        case 0xe049:
            return KEY_TYPE_PAGEUP;
        case 0xe04b:
            return KEY_TYPE_LEFT;
        case 0xe04d:
            return KEY_TYPE_RIGHT;
        case 0xe04f:
            return KEY_TYPE_END;
        case 0xe050:
            return KEY_TYPE_DOWN;
        case 0xe051:
            return KEY_TYPE_PAGEDOWN;
        case 0xe052:
            return KEY_TYPE_INSERT;
        case 0xe053:
            return KEY_TYPE_DELETE;
        default:
            return KEY_TYPE_NONE;
    }
}

// The modifier bit of a scancode, or 0.
static int scancode_modifier(uint32_t scancode) {
    switch (scancode) {
        case 0x2A:
        case 0x36:
            return KEY_MOD_SHIFT;
        case 0x1D:
        case 0xe01d:
            return KEY_MOD_CTRL;
        case 0x38:
        case 0xe038:
            return KEY_MOD_ALT;
        case 0xe05b:
        case 0xe05c:
            return KEY_MOD_GUI;
        default:
            return 0;
    }
}

static int arrow_index(key_type key) {
    switch (key) {
        case KEY_TYPE_LEFT:
            return 0;
        case KEY_TYPE_RIGHT:
            return 1;
        case KEY_TYPE_UP:
            return 2;
        case KEY_TYPE_DOWN:
            return 3;
        default:
            return -1;
    }
}

// Fn + a key that the badge has, for a key that it does not have.
static key_type fn_layer(key_type key) {
    switch (key) {
        case KEY_TYPE_COMMA:
            return KEY_TYPE_HOME;
        case KEY_TYPE_PERIOD:
            return KEY_TYPE_END;
        case KEY_TYPE_MINUS:
            return KEY_TYPE_PAGEDOWN;
        case KEY_TYPE_EQUALS:
            return KEY_TYPE_PAGEUP;
        default:
            return key;
    }
}

// ---------------------------------------------------------------- the volume keys

#define VOLUME_FILE JL_GAME_DIR "/volume.txt"
static int         volume = -1;
static atomic_bool volume_dirty;

int jl_sound_volume(void) {
    if (volume < 0) {
        volume      = 60;
        char buf[8] = {0};
        int  fd     = open(VOLUME_FILE, O_RDONLY);
        if (fd >= 0) {
            if (read(fd, buf, sizeof(buf) - 1) > 0) {
                const int v = atoi(buf);
                if (v >= 0 && v <= 100) {
                    volume = v;
                }
            }
            close(fd);
        }
    }
    return volume;
}

static void volume_step(int step) {
    volume = jl_sound_volume() + step;
    volume = volume < 0 ? 0 : volume > 100 ? 100 : volume;
    tpk_audio_set_volume(volume);
    // Not written here: the card can be busy for seconds while the game
    // loads, and this task must keep answering the power button.
    atomic_store(&volume_dirty, true);
}

// On the game task.
static void volume_save(void) {
    if (!atomic_exchange(&volume_dirty, false)) {
        return;
    }
    char      buf[8];
    const int n  = snprintf(buf, sizeof(buf), "%d\n", volume);
    int       fd = open(VOLUME_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) {
        write(fd, buf, n);
        close(fd);
    }
    ESP_LOGI(TAG, "Volume %d%%", volume);
}

// ---------------------------------------------------------------- the BSP's events

static bool     fn_held;
static int      modifiers;
static uint8_t  sent_as[KEY_TYPE_MAX_ITEMS];   // what a key that is down was sent as: its release matches
static bool     button_by_key[2];

static void translate(const bsp_input_event_t* event) {
    switch (event->type) {
        case INPUT_EVENT_TYPE_ACTION:
            // Here, not on the game task: it must also work while the game
            // loads or hangs.
            if (event->args_action.type == BSP_INPUT_ACTION_TYPE_POWER_BUTTON && event->args_action.state) {
                jl_tanmatsu_leave();
            }
            return;
        case INPUT_EVENT_TYPE_NAVIGATION:
            if (event->args_navigation.state) {
                if (event->args_navigation.key == BSP_INPUT_NAVIGATION_KEY_VOLUME_UP) {
                    volume_step(5);
                } else if (event->args_navigation.key == BSP_INPUT_NAVIGATION_KEY_VOLUME_DOWN) {
                    volume_step(-5);
                }
            }
            return;  // every other key also comes as a scancode
        case INPUT_EVENT_TYPE_SCANCODE: {
            const uint32_t raw     = event->args_scancode.scancode;
            const bool     release = (raw & BSP_INPUT_SCANCODE_RELEASE_MODIFIER) != 0;
            const uint32_t code    = raw & ~(uint32_t)BSP_INPUT_SCANCODE_RELEASE_MODIFIER;
            if (code == BSP_INPUT_SCANCODE_FN) {
                fn_held = !release;
                return;
            }
            const int modifier = scancode_modifier(code);
            if (modifier != 0) {
                modifiers = release ? modifiers & ~modifier : modifiers | modifier;
                return;
            }
            const key_type key = scancode_to_key(code);
            if (key == KEY_TYPE_NONE) {
                return;
            }
            if (key == KEY_TYPE_ESCAPE && fn_held && !release) {
                jl_tanmatsu_leave();
                return;
            }
            // The arrows move the pointer; with Fn they are the arrow keys.
            const int arrow = arrow_index(key);
            if (arrow >= 0 && ((!fn_held && !release) || (release && arrow_held[arrow]))) {
                if (!release) {
                    arrow_since_us = esp_timer_get_time();
                }
                arrow_held[arrow] = !release;
                return;
            }
            // Enter and Backspace are the mouse buttons, unless a text box
            // wants them or Fn is down.
            if (key == KEY_TYPE_ENTER || key == KEY_TYPE_BACKSPACE) {
                const int button = key == KEY_TYPE_ENTER ? 0 : 1;
                if (release ? button_by_key[button] : (fn_held == (keyboard_is_capturing() != 0))) {
                    button_by_key[button] = !release;
                    const event_t e       = {.type = EV_BUTTON, .a = (uint8_t)button, .b = !release};
                    push(&e);
                    return;
                }
            }
            event_t e = {.type = release ? EV_KEY_UP : EV_KEY_DOWN, .b = (uint8_t)modifiers};
            if (release) {
                e.a          = sent_as[key] ? sent_as[key] : (uint8_t)key;
                sent_as[key] = 0;
            } else {
                e.a          = (uint8_t)(fn_held ? fn_layer(key) : key);
                sent_as[key] = e.a;
            }
            push(&e);
            return;
        }
        case INPUT_EVENT_TYPE_KEYBOARD: {
            if (event->args_keyboard.modifiers & (BSP_INPUT_MODIFIER_CTRL | BSP_INPUT_MODIFIER_ALT)) {
                return;
            }
            event_t e = {.type = EV_TEXT};
            if (event->args_keyboard.utf8[0] == '\0' && event->args_keyboard.ascii != '\0') {
                e.text[0] = event->args_keyboard.ascii;
            } else {
                strlcpy(e.text, event->args_keyboard.utf8, sizeof(e.text));
            }
            if ((unsigned char)e.text[0] < ' ' || e.text[0] == 0x7f) {
                return;
            }
            push(&e);
            return;
        }
        default:
            return;
    }
}

// ---------------------------------------------------------------- the USB mouse

static bool     usb_ok, usb_seen;
static uint32_t usb_sequence;
static int      usb_x, usb_y, usb_scroll;

static void usb_start(void) {
    if (bsp_power_set_usb_host_boost_enabled(true) != ESP_OK) {
        ESP_LOGW(TAG, "USB host: the port cannot be switched to the P4");
        return;
    }
    // A USB keyboard's keys go straight into the BSP's queue.
    const esp_err_t err = badge_hid_init(bsp_queue);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "USB host failed: %s", esp_err_to_name(err));
        return;
    }
    usb_ok = true;
}

static void usb_mouse_poll(void) {
    if (!usb_ok) {
        return;
    }
    badge_hid_state_t state;
    badge_hid_take_state(&state, true, false);
    if (!state.mouse_seen || (state.sequence == usb_sequence && !state.mouse_pressed && !state.mouse_released)) {
        return;
    }
    usb_sequence = state.sequence;
    if (!usb_seen) {
        usb_seen   = true;
        usb_x      = state.mouse_x;
        usb_y      = state.mouse_y;
        usb_scroll = state.mouse_scroll;
        ESP_LOGI(TAG, "USB mouse: %s %s", state.manufacturer, state.product);
    }
    const int dx = state.mouse_x - usb_x, dy = state.mouse_y - usb_y, dz = state.mouse_scroll - usb_scroll;
    usb_x        = state.mouse_x;
    usb_y        = state.mouse_y;
    usb_scroll   = state.mouse_scroll;
    if (dx != 0 || dy != 0) {
        pointer_move((float)dx, (float)dy);
    }
    if (dz != 0) {
        const event_t e = {.type = EV_WHEEL, .wheel = (int8_t)(dz > 0 ? 1 : -1)};
        push(&e);
    }
    // HID bits: left, right.
    for (int b = 0; b < 2; b++) {
        const bool now      = (state.mouse.buttons.val & (1 << b)) != 0;
        const bool pressed  = (state.mouse_pressed & (1 << b)) != 0;
        const bool released = (state.mouse_released & (1 << b)) != 0;
        if (pressed && released && !now) {
            // A tap between two reads: both.
            const event_t down = {.type = EV_BUTTON, .a = (uint8_t)b, .b = 1};
            const event_t up   = {.type = EV_BUTTON, .a = (uint8_t)b, .b = 0};
            push(&down);
            push(&up);
        } else if (pressed || released) {
            const event_t e = {.type = EV_BUTTON, .a = (uint8_t)b, .b = now};
            push(&e);
        }
    }
}

// ---------------------------------------------------------------- the task

static void input_task(void* arg) {
    (void)arg;
    pointer_last_us = esp_timer_get_time();
    while (!atomic_load(&stopping)) {
        bsp_input_event_t event;
        // One tick, never 0: pdMS_TO_TICKS() of less than a tick is 0, and
        // a task that does not sleep starves the others on its core.
        if (xQueueReceive(bsp_queue, &event, 1) == pdTRUE) {
            do {
                translate(&event);
            } while (xQueueReceive(bsp_queue, &event, 0) == pdTRUE);
        }
        usb_mouse_poll();
        pointer_keys();
    }
    input_handle = NULL;
    vTaskDelete(NULL);
}

void jl_input_start(void) {
    if (bsp_input_get_queue(&bsp_queue) != ESP_OK || bsp_queue == NULL) {
        ESP_LOGE(TAG, "No input queue");
        return;
    }
    game_queue = xQueueCreate(128, sizeof(event_t));
    usb_start();
    atomic_store(&stopping, false);
    xTaskCreatePinnedToCore(input_task, "jl-input", 4096, NULL, 6, &input_handle, 1);
}

void jl_input_stop(void) {
    atomic_store(&stopping, true);
    for (int i = 0; i < 20 && input_handle != NULL; i++) {
        vTaskDelay(1);
    }
}

// ---------------------------------------------------------------- the game task

// The keys that edit a text box (platform/keyboard_input.c).
static void edit_key(key_type key, int mods) {
    switch (key) {
        case KEY_TYPE_ENTER:
            if (!(mods & (KEY_MOD_CTRL | KEY_MOD_ALT | KEY_MOD_GUI))) {
                keyboard_return();
            }
            break;
        case KEY_TYPE_BACKSPACE:
            keyboard_backspace();
            break;
        case KEY_TYPE_DELETE:
            keyboard_delete();
            break;
        case KEY_TYPE_INSERT:
            keyboard_insert();
            break;
        case KEY_TYPE_LEFT:
        case KEY_TYPE_UP:
            keyboard_left();
            break;
        case KEY_TYPE_RIGHT:
        case KEY_TYPE_DOWN:
            keyboard_right();
            break;
        case KEY_TYPE_HOME:
            keyboard_home();
            break;
        case KEY_TYPE_END:
            keyboard_end();
            break;
        default:
            break;
    }
}

void jl_input_pump(void) {
    static bool down[KEY_TYPE_MAX_ITEMS];
    int         x, y;
    volume_save();
    jl_input_pointer(&x, &y);
    // A script holds the pointer (port/jl_autorun.c).
    if (!atomic_load(&relative_mode) && !jl_autorun_active()) {
        mouse_set_position(x, y);
    }
    event_t e;
    while (game_queue != NULL && xQueueReceive(game_queue, &e, 0) == pdTRUE) {
        switch (e.type) {
            case EV_KEY_DOWN:
                edit_key((key_type)e.a, e.b);
                hotkey_key_pressed((key_type)e.a, (key_modifier_type)e.b, down[e.a]);
                down[e.a] = true;
                break;
            case EV_KEY_UP:
                down[e.a] = false;
                hotkey_key_released((key_type)e.a, (key_modifier_type)e.b);
                break;
            case EV_TEXT:
                keyboard_text(e.text);
                break;
            case EV_BUTTON:
                if (e.a == 0) {
                    mouse_set_left_down(e.b);
                } else {
                    mouse_set_right_down(e.b);
                }
                break;
            case EV_WHEEL:
                mouse_set_scroll(e.wheel > 0 ? SCROLL_UP : SCROLL_DOWN);
                break;
            default:
                break;
        }
    }
}

// ---------------------------------------------------------------- game/system.h: the keyboard

key_type system_keyboard_key_for_symbol(const char* name) {
    (void)name;
    return KEY_TYPE_NONE;  // the engine then takes its default key
}

const char* system_keyboard_key_name(key_type key) {
    (void)key;
    return "";  // the engine then takes its own name for the key
}

const char* system_keyboard_key_modifier_name(key_modifier_type modifier) {
    switch (modifier) {
        case KEY_MOD_CTRL:
            return "Ctrl";
        case KEY_MOD_SHIFT:
            return "Shift";
        case KEY_MOD_ALT:
            return "Alt";
        case KEY_MOD_GUI:
            return "Gui";
        default:
            return "";
    }
}

void system_keyboard_set_input_rect(int x, int y, int width, int height) {
    (void)x;
    (void)y;
    (void)width;
    (void)height;
}

void system_keyboard_show(void) {
}

void system_keyboard_hide(void) {
}

void system_start_text_input(void) {
}

void system_stop_text_input(void) {
}
