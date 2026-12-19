// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "time_offset.h"

#include <esp_log.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>

#include "settings.h"

namespace {

constexpr char kTag[] = "TimeOffset";
constexpr char kNamespace[] = "display";
constexpr char kKey[] = "time_offset_h";
constexpr int kNotLoaded = 1000;

std::atomic<int> g_hours{kNotLoaded};

}  // namespace

namespace TimeOffset {

void ApplySystemTimezone() {
    // POSIX TZ uses the inverted sign: "ICT-7" means UTC+7.
    char tz[16];
    std::snprintf(tz, sizeof(tz), "ICT-%d", kDefaultUtcOffsetHours);
    setenv("TZ", tz, 1);
    tzset();
    ESP_LOGI(kTag, "TIMEZONE_SET tz=%s", tz);
}

int GetHours() {
    int hours = g_hours.load(std::memory_order_acquire);
    if (hours == kNotLoaded) {
        Settings settings(kNamespace, false);
        hours = std::clamp(static_cast<int>(settings.GetInt(kKey, 0)), kMinHours, kMaxHours);
        g_hours.store(hours, std::memory_order_release);
    }
    return hours;
}

int SetHours(int hours) {
    hours = std::clamp(hours, kMinHours, kMaxHours);
    {
        Settings settings(kNamespace, true);
        settings.SetInt(kKey, hours);
    }
    g_hours.store(hours, std::memory_order_release);
    ESP_LOGI(kTag, "TIME_OFFSET_SET hours=%d", hours);
    return hours;
}

void ToLocalTime(time_t value, struct tm* out) {
    const time_t shifted = value + static_cast<time_t>(GetHours()) * 3600;
    localtime_r(&shifted, out);
}

}  // namespace TimeOffset
