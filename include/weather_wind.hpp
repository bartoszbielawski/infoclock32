#pragma once

// Wind for the weather scroll (issue #12). Pure C++, host-tested in
// tests/host/weather_wind_check.cpp.
//
// weather_wind=1 appends the CURRENT wind to every location's scroll:
//   "Geneva: 4.2^C (6.1^C, light rain) wind: 9.0m/s NNE"
// Both backends report m/s (OWM with units=metric, Open-Meteo with
// wind_speed_unit=ms) and the direction the wind blows FROM, in degrees.

#include <cmath>
#include <cstdio>
#include <string>

// 16-point compass name of a direction in degrees (0 = N, 90 = E), any
// value wrapped into 0..360. Each point covers 22.5 degrees centred on it.
inline const char* compass16(float deg)
{
    static const char* const kPoints[16] = {
        "N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE",
        "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW"};
    float d = std::fmod(deg, 360.0f);
    if (d < 0) d += 360.0f;
    int i = (int)std::floor(d / 22.5f + 0.5f) % 16;
    return kPoints[i];
}

// Below this the direction is noise (stations report a direction even in
// calm air), so only the speed is shown.
static const float kWindCalmMs = 0.3f;

// " <label>: 9.0m/s NNE" for the scroll, or "" when the speed is missing.
inline std::string wind_suffix(const char* label, float speedMs, float deg)
{
    if (std::isnan(speedMs) || speedMs < 0) return std::string();
    char buf[48];
    if (std::isnan(deg) || speedMs < kWindCalmMs)
        snprintf(buf, sizeof(buf), " %s: %.1fm/s", label, speedMs);
    else
        snprintf(buf, sizeof(buf), " %s: %.1fm/s %s", label, speedMs, compass16(deg));
    return buf;
}
