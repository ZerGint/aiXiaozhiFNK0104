// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef TIME_OFFSET_H
#define TIME_OFFSET_H

#include <ctime>

// User correction for the clock shown on the device, in whole hours. The
// system time keeps the value received from the server; only times presented
// to the user (clock, weather date) are shifted. Persisted in NVS namespace
// "display", key "time_offset_h".
namespace TimeOffset {

constexpr int kMinHours = -10;
constexpr int kMaxHours = 10;

// The clock on this device always uses Thailand time (UTC+7). The weather
// city has its own timezone for forecasts and must not change this.
constexpr int kDefaultUtcOffsetHours = 7;

// Sets the C library timezone to UTC+kDefaultUtcOffsetHours. Call it at boot
// and after every SNTP sync so the shown time never falls back to UTC.
void ApplySystemTimezone();

int GetHours();
// Clamps to [kMinHours, kMaxHours], persists and returns the stored value.
int SetHours(int hours);
// Converts a timestamp to broken-down local time with the user correction.
void ToLocalTime(time_t value, struct tm* out);

}  // namespace TimeOffset

#endif  // TIME_OFFSET_H
