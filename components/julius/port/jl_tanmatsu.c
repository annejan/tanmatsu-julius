// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Starts Julius on its own task and gives it a way out: quitting the game
// and the power button go back to the launcher. The shape is
// tanmatsu-dethrace's port/dr_tanmatsu.c (e25862f); the heartbeat logs free
// sizes only, as tanmatsu-fallout's does (a2c5c46).

#include "jl_tanmatsu.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "badge_hid_host.h"
#include "bsp/device.h"
#include "bsp/power.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "jl_game.h"
#include "jl_input.h"
#include "jl_sound.h"
#include "sdkconfig.h"
#include "tpk_crashlog.h"
#include "tpk_display.h"
#include "tpk_profiler.h"
#include "tpk_sdlog.h"

static const char TAG[] = "julius";

// The game keeps some large structures on the stack (the empire's cities,
// file names). The stack lives in PSRAM.
#define GAME_STACK_SIZE  (128 * 1024)
// How long the game gets to stop after the power button.
#define LEAVE_TIMEOUT_MS 5000

#define PICTURE_WIDTH  800
#define PICTURE_HEIGHT 480

static TaskHandle_t game_handle;
static jl_fatal_fn  show_error;
static atomic_bool  game_ended;

void jl_tanmatsu_fatal(const char* message) {
    tpk_crashlog_pause(true);
    jl_sound_shutdown();
    tpk_sdlog_flush();
    tpk_display_present_wait_ms(500);
    jl_input_stop();
    if (show_error != NULL) {
        show_error(message);  // waits for a key and goes to the launcher
    }
    jl_tanmatsu_quit();
}

static void game_task(void* arg) {
    (void)arg;
    ESP_LOGI(TAG, "Starting Julius, data in %s", JL_GAME_DIR);
    tpk_sdlog_flush();
    const char* error = jl_game_run(PICTURE_WIDTH, PICTURE_HEIGHT);
    atomic_store(&game_ended, true);
    if (error != NULL) {
        jl_tanmatsu_fatal(error);
    }
    jl_tanmatsu_quit();
}

// A failed allocation is logged at once, at most 5 lines a second
// (tanmatsu-fallout: alloc_failed(), a2c5c46).
static void alloc_failed(size_t size, uint32_t caps, const char* function) {
    static int64_t window_us;
    static int     lines;
    const int64_t  now = esp_timer_get_time();
    if (now - window_us > 1000000) {
        window_us = now;
        lines     = 0;
    }
    if (++lines > 5) {
        return;
    }
    ESP_LOGW(TAG, "Allocation of %u bytes (caps 0x%x) failed in %s; internal %u free, PSRAM %u free", (unsigned)size,
             (unsigned)caps, function ? function : "?", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

#ifndef JULIUS_RELEASE
// Every few seconds: the frame split, free memory, the game's stack. Free
// sizes only: walking the heap for the largest block made the panel blink
// in tanmatsu-fallout.
static void heartbeat_task(void* arg) {
    (void)arg;
    uint32_t           last_shown = 0;
    int64_t            last_us    = esp_timer_get_time();
    unsigned long long last_mix   = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(4000));
        const int64_t       now = esp_timer_get_time();
        tpk_display_stats_t shown;
        tpk_display_get_stats(&shown);
        jl_game_stats_t frames;
        jl_game_take_stats(&frames);
        const float secs = (float)(now - last_us) / 1e6f;
        const float n    = frames.frames ? (float)frames.frames : 1.0f;
        ESP_LOGI(TAG,
                 "alive: %.1f frames/s made, %.1f shown; run %.1f ms, draw %.1f ms, present %.1f ms a frame; "
                 "mixing %.1f ms a second; internal %u free, PSRAM %u free, game stack %u left",
                 frames.frames / secs, (float)(shown.presented - last_shown) / secs, frames.run_us / 1000.0f / n,
                 frames.draw_us / 1000.0f / n, frames.present_us / 1000.0f / n,
                 (float)(jl_sound_mix_us - last_mix) / 1000.0f / secs,
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                 game_handle ? (unsigned)uxTaskGetStackHighWaterMark(game_handle) : 0u);
        last_shown = shown.presented;
        last_us    = now;
        last_mix   = jl_sound_mix_us;
        tpk_sdlog_sync();
    }
}
#endif

void jl_tanmatsu_start(jl_fatal_fn fatal) {
    show_error = fatal;
#if CONFIG_PM_ENABLE
    // The sdkconfig turns on frequency scaling. The game wants full speed.
    static esp_pm_lock_handle_t pm_lock;
    if (esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "julius", &pm_lock) == ESP_OK) {
        esp_pm_lock_acquire(pm_lock);
    }
#endif
    heap_caps_register_failed_alloc_callback(alloc_failed);
    jl_input_start();

    BaseType_t res = xTaskCreatePinnedToCoreWithCaps(game_task, "jl-game", GAME_STACK_SIZE, NULL, 5, &game_handle, 0,
                                                     MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (res != pdPASS) {
        ESP_LOGE(TAG, "Could not start the game task");
        if (show_error != NULL) {
            show_error("Not enough memory to start the game.");
        }
        jl_tanmatsu_quit();
    }
#ifndef JULIUS_RELEASE
    xTaskCreatePinnedToCore(heartbeat_task, "jl-heartbeat", 3072, NULL, 2, NULL, 1);
    // The last minute before the quit, for port-kit/tools/profile_report.py.
    tpk_profiler_start(game_handle, 0);
#endif
    tpk_crashlog_watch();
}

void jl_tanmatsu_quit(void) {
    // The game that stops and the power button's timer can both get here.
    static atomic_flag quitting = ATOMIC_FLAG_INIT;
    if (atomic_flag_test_and_set(&quitting)) {
        for (;;) {
            vTaskDelay(portMAX_DELAY);
        }
    }
    tpk_crashlog_pause(true);
    ESP_LOGI(TAG, "Quitting to the launcher");
#ifndef JULIUS_RELEASE
    tpk_profiler_stop(JL_GAME_DIR "/julius-profile.bin");
#endif
    // Nothing may keep running that could hold the badge on a blank screen:
    // the sound, the last picture, USB (tanmatsu-supaplex efae91c).
    jl_sound_shutdown();
    if (!tpk_display_present_wait_ms(500)) {
        ESP_LOGW(TAG, "The last picture did not finish in 500 ms");
    }
    jl_input_stop();
    if (badge_hid_deinit() == ESP_OK) {
        bsp_power_set_usb_host_boost_enabled(false);
    }
    tpk_sdlog_flush();
    tpk_sdlog_stop();
    bsp_device_restart_to_launcher();
    for (;;) {
        vTaskDelay(portMAX_DELAY);
    }
}

// The power button and Fn + Esc: the game stops after the frame it is in
// and writes its settings. A game that is loading or hangs does not get
// there: this task waits, then goes. A second press wakes it at once. The
// quit runs here, never on the input task, whose stack is small.
static TaskHandle_t leave_handle;

static void leave_task(void* arg) {
    (void)arg;
    const bool pressed_again = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(LEAVE_TIMEOUT_MS)) != 0;
    if (pressed_again || !atomic_load(&game_ended)) {
        if (!pressed_again) {
            ESP_LOGW(TAG, "The game did not stop in %d ms", LEAVE_TIMEOUT_MS);
        }
        jl_tanmatsu_quit();
    }
    vTaskDelete(NULL);
}

void jl_tanmatsu_leave(void) {
    if (leave_handle != NULL) {
        ESP_LOGI(TAG, "Asked to leave again: leaving now");
        xTaskNotifyGive(leave_handle);
        return;
    }
    ESP_LOGI(TAG, "Asked to leave: the game stops after this frame");
    jl_game_ask_quit();
    // 8 KB: the quit flushes files and stops USB on this stack.
    if (xTaskCreatePinnedToCore(leave_task, "jl-leave", 8192, NULL, 7, &leave_handle, 1) != pdPASS) {
        leave_handle = NULL;
    }
}
