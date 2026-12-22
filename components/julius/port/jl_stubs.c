// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: AGPL-3.0-only
//
// The small parts of Julius' platform layer: the log (platform/log.c), the
// version string (platform/version.c, which upstream's CMake generates) and
// the screenshot (graphics/screenshot.c needs libpng and, for a whole city,
// a canvas of tens of megabytes: left out).

#include "core/log.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "game/system.h"
#include "graphics/screenshot.h"

static const char TAG[] = "julius";

void log_info(const char* msg, const char* param_str, int param_int) {
    ESP_LOGI(TAG, "%s %s %d", msg, param_str ? param_str : "", param_int);
}

void log_error(const char* msg, const char* param_str, int param_int) {
    ESP_LOGE(TAG, "%s %s %d", msg, param_str ? param_str : "", param_int);
}

const char* system_version(void) {
    return JULIUS_VERSION;
}

void graphics_save_screenshot(int full_city) {
    (void)full_city;
}
