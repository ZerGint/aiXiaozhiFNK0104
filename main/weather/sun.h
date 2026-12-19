// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef WEATHER_SUN_H
#define WEATHER_SUN_H

#include <cmath>
#include <cstdint>

// Where the sun is, from the time and the place alone: MET Norway marks day
// and night only with a clear or partly cloudy sky and gives no sunrise.
// Low-precision formulas of the Astronomical Almanac, about a minute off.
// Plain C++ without ESP-IDF.
namespace sun {

constexpr double kRad = 3.14159265358979323846 / 180.0;
// The upper edge of the disc on the horizon, with refraction.
constexpr double kHorizon = -0.833;
constexpr double kDegreesPerSecond = 360.98564736629 / 86400.0;

struct Position {
    double declination;  // degrees
    double hour_angle;   // degrees, -180..180, 0 = the highest point of the day
};

inline Position At(int64_t utc, double longitude) {
    const double days = static_cast<double>(utc - 946728000) / 86400.0;  // since 2000-01-01 12:00
    const double anomaly = (357.529 + 0.98560028 * days) * kRad;
    const double ecliptic =
        (280.459 + 0.98564736 * days + 1.915 * std::sin(anomaly) + 0.020 * std::sin(2 * anomaly)) * kRad;
    const double tilt = (23.439 - 0.00000036 * days) * kRad;
    const double ascension = std::atan2(std::cos(tilt) * std::sin(ecliptic), std::cos(ecliptic)) / kRad;
    const double sidereal = 280.46061837 + 360.98564736629 * days;
    return {std::asin(std::sin(tilt) * std::sin(ecliptic)) / kRad,
            std::remainder(sidereal + longitude - ascension, 360.0)};
}

inline bool IsUp(int64_t utc, double latitude, double longitude) {
    const Position position = At(utc, longitude);
    const double sine = std::sin(latitude * kRad) * std::sin(position.declination * kRad) +
                        std::cos(latitude * kRad) * std::cos(position.declination * kRad) *
                            std::cos(position.hour_angle * kRad);
    return sine > std::sin(kHorizon * kRad);
}

// Sunrise and sunset of the local day of `utc`, minutes after its midnight.
// False when the sun does not rise or set that day.
inline bool RiseAndSet(int64_t utc, int64_t local_offset_s, double latitude, double longitude, int16_t* rise,
                       int16_t* set) {
    const int64_t local = utc + local_offset_s;
    const int64_t midnight = local - ((local % 86400) + 86400) % 86400 - local_offset_s;
    const int64_t noon = midnight + 43200;
    const Position position = At(noon, longitude);
    const double cosine =
        (std::sin(kHorizon * kRad) - std::sin(latitude * kRad) * std::sin(position.declination * kRad)) /
        (std::cos(latitude * kRad) * std::cos(position.declination * kRad));
    if (!(cosine > -1.0 && cosine < 1.0)) return false;
    const double half_day = std::acos(cosine) / kRad / kDegreesPerSecond;
    const double highest = 43200 - position.hour_angle / kDegreesPerSecond;
    const double rise_minute = std::round((highest - half_day) / 60);
    const double set_minute = std::round((highest + half_day) / 60);
    if (rise_minute < 0 || set_minute >= 1440) return false;
    *rise = static_cast<int16_t>(rise_minute);
    *set = static_cast<int16_t>(set_minute);
    return true;
}

}  // namespace sun

#endif
