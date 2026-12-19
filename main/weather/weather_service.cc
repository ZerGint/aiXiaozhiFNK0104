// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "weather_service.h"
#include "sun.h"
#include "time_offset.h"

#include "application.h"
#include "board.h"
#include "ota.h"
#include "mcp_server.h"
#include "media/internet_radio_player.h"
#include "settings.h"
#include "assets/lang_config.h"

#include <cJSON.h>
#include <esp_app_desc.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <functional>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <utility>

#include <sys/stat.h>
#include <unistd.h>

namespace {
constexpr char kTag[] = "Weather";
constexpr size_t kMaxResponseBytes = 64 * 1024;
constexpr time_t kMinimumValidTime = 1704067200;
constexpr char kCachePath[] = "/sdcard/weather_cache.dat";
constexpr char kCacheTmpPath[] = "/sdcard/weather_cache.tmp";
constexpr uint32_t kCacheMagic = 0x31544857;  // WTH1
constexpr uint16_t kCacheVersion = 4;
constexpr char kSettingsNamespace[] = "weather";
constexpr size_t kMaxSearchResults = 5;
constexpr uint32_t kCandidateGenerationLimit = 1000000;
constexpr time_t kMcpCacheTtlSeconds = 5 * 60;
constexpr uint32_t kWeatherTaskStackBytes = 10240;
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
constexpr UBaseType_t kWeatherTaskPriority = tskIDLE_PRIORITY + 1;
constexpr bool kRequiresReadyGate = true;
#else
constexpr UBaseType_t kWeatherTaskPriority = 2;
constexpr bool kRequiresReadyGate = false;
#endif
#if CONFIG_SPIRAM
constexpr UBaseType_t kWeatherTaskMemoryCaps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
constexpr char kWeatherTaskStackLocation[] = "PSRAM";
#else
constexpr UBaseType_t kWeatherTaskMemoryCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
constexpr char kWeatherTaskStackLocation[] = "internal RAM";
#endif

struct __attribute__((packed)) WeatherCacheDay {
    float temp_min;
    float temp_max;
    uint16_t weather_code;
    uint8_t precipitation_probability;
    uint8_t has_precipitation;
    float precipitation_mm;
};

struct __attribute__((packed)) WeatherCacheRecord {
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    int64_t updated_at;
    float temperature;
    float apparent_temperature;
    float wind_speed;
    uint16_t wind_direction;
    uint16_t weather_code;
    uint8_t humidity;
    uint8_t is_day;
    uint8_t has_apparent_temperature;
    uint8_t has_humidity;
    uint8_t has_precipitation;
    uint8_t reserved[3];
    float precipitation_mm;
    WeatherCacheDay days[3];
    // The place the data belong to: a cache of another city is not shown.
    double latitude;
    double longitude;
    int8_t provider;
    uint8_t details[sizeof(WeatherDetails)];
    uint32_t checksum;
};

uint32_t CacheChecksum(const void* data, size_t size) {
    const auto bytes = static_cast<const uint8_t*>(data);
    uint32_t hash = 2166136261U;
    for (size_t i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * 16777619U;
    return hash;
}

bool IsTimeValid() { return time(nullptr) >= kMinimumValidTime; }

void LogMemory(const char* phase) {
    ESP_LOGI(kTag,
             "WEATHER_MEM phase=%s internal_free=%u internal_largest=%u internal_min=%u "
             "dma_free=%u dma_largest=%u psram_free=%u psram_largest=%u",
             phase,
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
             static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_DMA)),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_DMA)),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
}

bool JsonNumber(cJSON* parent, const char* key, double& value) {
    auto item = cJSON_GetObjectItemCaseSensitive(parent, key);
    if (!cJSON_IsNumber(item) || !std::isfinite(item->valuedouble)) return false;
    value = item->valuedouble;
    return true;
}

bool JsonOptionalNumber(cJSON* parent, const char* key, double& value) {
    auto item = cJSON_GetObjectItemCaseSensitive(parent, key);
    if (item == nullptr) return false;
    return JsonNumber(parent, key, value);
}

bool JsonArrayNumber(cJSON* parent, const char* key, size_t index, double& value) {
    auto array = cJSON_GetObjectItemCaseSensitive(parent, key);
    auto item = cJSON_IsArray(array) ? cJSON_GetArrayItem(array, static_cast<int>(index)) : nullptr;
    if (!cJSON_IsNumber(item) || !std::isfinite(item->valuedouble)) return false;
    value = item->valuedouble;
    return true;
}

// "2026-12-11T08:42" (location local time) -> minutes after midnight, or -1.
int16_t LocalMinute(const char* text) {
    const char* t = strchr(text, 'T');
    if (t == nullptr || !isdigit((unsigned char)t[1]) || !isdigit((unsigned char)t[2]) || t[3] != ':' ||
        !isdigit((unsigned char)t[4]) || !isdigit((unsigned char)t[5])) {
        return -1;
    }
    const int hour = (t[1] - '0') * 10 + (t[2] - '0');
    const int minute = (t[4] - '0') * 10 + (t[5] - '0');
    if (hour > 23 || minute > 59) return -1;
    return static_cast<int16_t>(hour * 60 + minute);
}

int16_t JsonArrayLocalMinute(cJSON* parent, const char* key, size_t index) {
    auto array = cJSON_GetObjectItemCaseSensitive(parent, key);
    auto item = cJSON_IsArray(array) ? cJSON_GetArrayItem(array, static_cast<int>(index)) : nullptr;
    return cJSON_IsString(item) && item->valuestring ? LocalMinute(item->valuestring) : -1;
}

uint16_t MapOpenMeteoCode(uint16_t code) {
    switch (code) {
        case 0: return 1000;
        case 1:
        case 2: return 1003;
        case 3: return 1009;
        case 45:
        case 48: return 1030;
        case 51:
        case 53:
        case 55:
        case 56:
        case 57: return 1150;
        case 61:
        case 63:
        case 80:
        case 81: return 1183;
        case 65:
        case 82: return 1195;
        case 71:
        case 73:
        case 75:
        case 77:
        case 85:
        case 86: return 1066;
        case 95:
        case 96:
        case 99: return 1087;
        default: return 1009;
    }
}

constexpr uint8_t kUnknownProbability = 255;  // the source gave no probability

bool ParseOpenMeteoResponse(cJSON* root, uint8_t forecast_days, WeatherData& parsed,
                            WeatherDetails* details) {
    auto current = cJSON_GetObjectItemCaseSensitive(root, "current");
    auto daily = cJSON_GetObjectItemCaseSensitive(root, "daily");
    if (!cJSON_IsObject(current) || !cJSON_IsObject(daily)) return false;

    double temp = 0, code = 0, wind = 0, direction = 0, is_day = 0;
    if (!JsonNumber(current, "temperature_2m", temp) ||
        !JsonNumber(current, "weather_code", code) ||
        !JsonNumber(current, "wind_speed_10m", wind) ||
        !JsonNumber(current, "wind_direction_10m", direction) ||
        !JsonNumber(current, "is_day", is_day) || code < 0 || code > UINT16_MAX ||
        direction < 0 || direction > UINT16_MAX) {
        return false;
    }

    parsed.current.temperature = static_cast<float>(temp);
    parsed.current.wind_speed = static_cast<float>(wind);
    parsed.current.wind_direction = static_cast<uint16_t>(direction);
    parsed.current.weather_code = MapOpenMeteoCode(static_cast<uint16_t>(code));
    parsed.current.is_day = is_day != 0;
    double value = 0;
    if (JsonOptionalNumber(current, "apparent_temperature", value)) {
        parsed.current.apparent_temperature = static_cast<float>(value);
        parsed.current.has_apparent_temperature = true;
    }
    if (JsonOptionalNumber(current, "relative_humidity_2m", value) && value >= 0 && value <= 100) {
        parsed.current.humidity = static_cast<uint8_t>(value);
        parsed.current.has_humidity = true;
    }
    if (JsonOptionalNumber(current, "precipitation", value) && value >= 0) {
        parsed.current.precipitation_mm = static_cast<float>(value);
        parsed.current.has_precipitation = true;
    }

    auto min_array = cJSON_GetObjectItemCaseSensitive(daily, "temperature_2m_min");
    auto max_array = cJSON_GetObjectItemCaseSensitive(daily, "temperature_2m_max");
    auto code_array = cJSON_GetObjectItemCaseSensitive(daily, "weather_code");
    auto rain_array = cJSON_GetObjectItemCaseSensitive(daily, "precipitation_probability_max");
    if (!cJSON_IsArray(min_array) || !cJSON_IsArray(max_array) || !cJSON_IsArray(code_array) ||
        !cJSON_IsArray(rain_array)) {
        return false;
    }

    // The widget needs the first 3 days; the detailed page takes up to 7.
    const uint8_t days = std::min<uint8_t>(forecast_days, details ? WeatherDetails::kMaxDays : 3);
    for (size_t i = 0; i < days; ++i) {
        double min = 0, max = 0, daily_code = 0, rain = 0;
        WeatherDay day{};
        if (!JsonArrayNumber(daily, "temperature_2m_min", i, min) ||
            !JsonArrayNumber(daily, "temperature_2m_max", i, max) ||
            !JsonArrayNumber(daily, "weather_code", i, daily_code) ||
            !JsonArrayNumber(daily, "precipitation_probability_max", i, rain) ||
            daily_code < 0 || daily_code > UINT16_MAX || rain < 0 || rain > 100) {
            if (i < 3) return false;
            break;  // a short tail only shortens the detailed page
        }
        day.temp_min = static_cast<float>(min);
        day.temp_max = static_cast<float>(max);
        day.weather_code = MapOpenMeteoCode(static_cast<uint16_t>(daily_code));
        day.precipitation_probability = static_cast<uint8_t>(rain);
        if (JsonArrayNumber(daily, "precipitation_sum", i, value) && value >= 0) {
            day.precipitation_mm = static_cast<float>(value);
            day.has_precipitation = true;
        }
        if (i < 3) parsed.days[i] = day;
        if (details) {
            details->days[i] = day;
            details->day_count = static_cast<uint8_t>(i + 1);
        }
    }
    if (details) {
        if (JsonOptionalNumber(current, "pressure_msl", value) && value > 800 && value < 1200) {
            details->pressure_hpa = static_cast<float>(value);
            details->has_pressure = true;
        }
        if (JsonOptionalNumber(current, "wind_gusts_10m", value) && value >= 0) {
            details->wind_gusts = static_cast<float>(value);
            details->has_gusts = true;
        }
        if (JsonOptionalNumber(current, "cloud_cover", value) && value >= 0 && value <= 100) {
            details->cloud_cover = static_cast<uint8_t>(value);
            details->has_cloud_cover = true;
        }
        if (JsonArrayNumber(daily, "uv_index_max", 0, value) && value >= 0) {
            details->uv_index_max = static_cast<float>(value);
            details->has_uv = true;
        }
        details->sunrise_minute = JsonArrayLocalMinute(daily, "sunrise", 0);
        details->sunset_minute = JsonArrayLocalMinute(daily, "sunset", 0);
        details->valid = true;
    }
    return true;
}

// Yandex Weather (GraphQL, https://yandex.ru/dev/weather/doc/ru/concepts/spectaql),
// the free "smart home" tariff: 30 requests a day, today and tomorrow only, no
// humidity, pressure or cloud cover. The fields are a subset of the query in
// Yandex's own Home Assistant integration (github.com/yandex/pogoda-home-assistant),
// which is made for this tariff. Wind is in m/s by default.
constexpr char kYandexUrl[] = "https://api.weather.yandex.ru/graphql/query";
constexpr char kYandexQuery[] =
    "{weatherByPoint(request:{lat:%.4f,lon:%.4f}){"
    "now{temperature feelsLike condition daytime windSpeed windGust windAngle uv} "
    "forecast{days{sunriseTime sunsetTime summary{"
    "day{minTemperature maxTemperature condition precProbability} "
    "night{minTemperature maxTemperature condition precProbability}}}}}}";

const char* JsonString(cJSON* parent, const char* key) {
    auto item = cJSON_GetObjectItemCaseSensitive(parent, key);
    return cJSON_IsString(item) && item->valuestring ? item->valuestring : "";
}

uint16_t MapYandexCondition(const char* condition) {
    static constexpr struct { const char* name; uint16_t code; } kCodes[] = {
        {"CLEAR", 1000}, {"PARTLY_CLOUDY", 1003}, {"CLOUDY", 1006}, {"OVERCAST", 1009},
        {"LIGHT_RAIN", 1150}, {"RAIN", 1183}, {"HEAVY_RAIN", 1195}, {"SHOWERS", 1195},
        {"SLEET", 1069}, {"LIGHT_SNOW", 1066}, {"SNOW", 1066}, {"SNOWFALL", 1066}, {"HAIL", 1237},
        {"THUNDERSTORM", 1087}, {"THUNDERSTORM_WITH_RAIN", 1087}, {"THUNDERSTORM_WITH_HAIL", 1087}};
    for (const auto& entry : kCodes) {
        if (strcmp(condition, entry.name) == 0) return entry.code;
    }
    return 1009;
}

bool ParseYandexResponse(cJSON* root, WeatherData& parsed, WeatherDetails& details) {
    auto point = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(root, "data"), "weatherByPoint");
    auto now = cJSON_GetObjectItemCaseSensitive(point, "now");
    auto days = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(point, "forecast"), "days");
    double value = 0;
    if (!JsonNumber(now, "temperature", value)) return false;

    parsed.current = WeatherCurrent{};
    auto& current = parsed.current;
    current.temperature = static_cast<float>(value);
    current.weather_code = MapYandexCondition(JsonString(now, "condition"));
    current.is_day = strcmp(JsonString(now, "daytime"), "NIGHT") != 0;
    if (JsonNumber(now, "feelsLike", value)) {
        current.apparent_temperature = static_cast<float>(value);
        current.has_apparent_temperature = true;
    }
    if (JsonNumber(now, "windSpeed", value) && value >= 0) current.wind_speed = static_cast<float>(value);
    if (JsonNumber(now, "windAngle", value) && value >= 0 && value <= 360)
        current.wind_direction = static_cast<uint16_t>(value);
    if (JsonNumber(now, "windGust", value) && value >= 0) {
        details.wind_gusts = static_cast<float>(value);
        details.has_gusts = true;
    }
    if (JsonNumber(now, "uv", value) && value >= 0) {
        details.uv_index_max = static_cast<float>(value);
        details.has_uv = true;
    }

    const int count = std::min<int>(cJSON_GetArraySize(days), WeatherDetails::kMaxDays);
    for (int i = 0; i < count; ++i) {
        auto item = cJSON_GetArrayItem(days, i);
        if (i == 0) {
            details.sunrise_minute = LocalMinute(JsonString(item, "sunriseTime"));
            details.sunset_minute = LocalMinute(JsonString(item, "sunsetTime"));
        }
        auto summary = cJSON_GetObjectItemCaseSensitive(item, "summary");
        auto daypart = cJSON_GetObjectItemCaseSensitive(summary, "day");
        auto night = cJSON_GetObjectItemCaseSensitive(summary, "night");
        double day_low = 0, day_high = 0, night_low = 0, night_high = 0;
        if (!JsonNumber(daypart, "minTemperature", day_low) || !JsonNumber(daypart, "maxTemperature", day_high) ||
            !JsonNumber(night, "minTemperature", night_low) || !JsonNumber(night, "maxTemperature", night_high)) {
            break;
        }
        WeatherDay day{};
        day.temp_min = static_cast<float>(std::min(day_low, night_low));
        day.temp_max = static_cast<float>(std::max(day_high, night_high));
        day.weather_code = MapYandexCondition(JsonString(daypart, "condition"));
        double day_chance = -1, night_chance = -1;  // 0..1
        JsonNumber(daypart, "precProbability", day_chance);
        JsonNumber(night, "precProbability", night_chance);
        const double chance = std::max(day_chance, night_chance);
        day.precipitation_probability = chance >= 0 && chance <= 1 ? static_cast<uint8_t>(std::lround(chance * 100.0))
                                                                   : kUnknownProbability;
        details.days[i] = day;
        details.day_count = static_cast<uint8_t>(i + 1);
        if (i < 3) parsed.days[i] = day;
    }
    parsed.day_count = std::min<uint8_t>(details.day_count, 3);
    details.valid = true;
    return true;
}

std::string JsonError(const char* reason, const char* detail = nullptr) {
    cJSON* result = cJSON_CreateObject();
    cJSON_AddBoolToObject(result, "ok", false);
    cJSON_AddStringToObject(result, "error", reason ? reason : "weather_error");
    if (detail && *detail) cJSON_AddStringToObject(result, "detail", detail);
    char* text = cJSON_PrintUnformatted(result);
    std::string output = text ? text : "{\"ok\":false,\"error\":\"weather_error\"}";
    if (text) cJSON_free(text);
    cJSON_Delete(result);
    return output;
}

std::string JsonText(cJSON* root) {
    char* text = cJSON_PrintUnformatted(root);
    std::string output = text ? text : "{}";
    if (text) cJSON_free(text);
    cJSON_Delete(root);
    return output;
}

std::string UrlEncode(const std::string& input) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string output;
    output.reserve(input.size() + 16);
    for (unsigned char ch : input) {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
            output.push_back(static_cast<char>(ch));
        } else {
            output.push_back('%');
            output.push_back(kHex[ch >> 4]);
            output.push_back(kHex[ch & 0x0F]);
        }
    }
    return output;
}

std::string LanguageForQuery(const std::string& query) {
    if (query.find("а") != std::string::npos || query.find("я") != std::string::npos ||  // ui-strings: data
        query.find("Р") != std::string::npos) {  // ui-strings: data
        return "ru";
    }
    if (query.find("ą") != std::string::npos || query.find("ć") != std::string::npos ||
        query.find("ę") != std::string::npos || query.find("ł") != std::string::npos ||
        query.find("ń") != std::string::npos || query.find("ó") != std::string::npos ||
        query.find("ś") != std::string::npos || query.find("ź") != std::string::npos ||
        query.find("ż") != std::string::npos) {
        return "pl";
    }
    return "en";
}

bool ReadHttpJson(const char* operation, const std::string& url, std::string& body,
                  std::string& error, const char* user_agent = nullptr) {
    const int64_t start_us = esp_timer_get_time();
    ESP_LOGI(kTag, "WEATHER_HTTP_START op=%s", operation);
    LogMemory("http_before_open");
    auto network = Board::GetInstance().GetNetwork();
    auto http = network ? network->CreateHttp(0) : nullptr;
    if (!http) {
        error = "network_unavailable";
        ESP_LOGW(kTag, "WEATHER_HTTP_END op=%s ok=0 error=%s elapsed_ms=%u", operation,
                 error.c_str(), static_cast<unsigned>((esp_timer_get_time() - start_us) / 1000));
        return false;
    }
    http->SetTimeout(10000);
    http->SetHeader("Accept", "application/json");
    if (user_agent != nullptr) http->SetHeader("User-Agent", user_agent);
    if (!http->Open("GET", url)) {
        error = "http_open_failed";
        http.reset();
        ESP_LOGW(kTag, "WEATHER_HTTP_RELEASE op=%s opened=0 elapsed_ms=%u", operation,
                 static_cast<unsigned>((esp_timer_get_time() - start_us) / 1000));
        return false;
    }
    const int64_t opened_us = esp_timer_get_time();
    const int status = http->GetStatusCode();
    const size_t content_length = http->GetBodyLength();
    ESP_LOGI(kTag, "WEATHER_HTTP_HEADERS op=%s status=%d content_length=%u elapsed_ms=%u", operation,
             status, static_cast<unsigned>(content_length),
             static_cast<unsigned>((opened_us - start_us) / 1000));
    if (status != 200) {
        error = "http_status";
        http->Close();
        http.reset();
        ESP_LOGI(kTag, "WEATHER_HTTP_RELEASE op=%s elapsed_ms=%u", operation,
                 static_cast<unsigned>((esp_timer_get_time() - start_us) / 1000));
        return false;
    }
    if (content_length > kMaxResponseBytes) {
        error = "response_too_large";
        http->Close();
        http.reset();
        ESP_LOGI(kTag, "WEATHER_HTTP_RELEASE op=%s elapsed_ms=%u", operation,
                 static_cast<unsigned>((esp_timer_get_time() - start_us) / 1000));
        return false;
    }
    body.clear();
    if (content_length > 0) body.reserve(content_length);
    char chunk[2048];
    int bytes_read = 0;
    while ((bytes_read = http->Read(chunk, sizeof(chunk))) > 0) {
        if (body.size() + static_cast<size_t>(bytes_read) > kMaxResponseBytes) {
            error = "response_too_large";
            break;
        }
        body.append(chunk, static_cast<size_t>(bytes_read));
    }
    http->Close();
    const int64_t close_us = esp_timer_get_time();
    http.reset();
    LogMemory("http_after_release");
    ESP_LOGI(kTag, "WEATHER_HTTP_RELEASE op=%s bytes=%u elapsed_ms=%u", operation,
             static_cast<unsigned>(body.size()),
             static_cast<unsigned>((close_us - start_us) / 1000));
    if (!error.empty()) {
        ESP_LOGW(kTag, "WEATHER_HTTP_END op=%s ok=0 error=%s elapsed_ms=%u", operation,
                 error.c_str(), static_cast<unsigned>((close_us - start_us) / 1000));
        return false;
    }
    if (bytes_read < 0) {
        error = "http_read_failed";
        ESP_LOGW(kTag, "WEATHER_HTTP_END op=%s ok=0 error=%s elapsed_ms=%u", operation,
                 error.c_str(), static_cast<unsigned>((close_us - start_us) / 1000));
        return false;
    }
    ESP_LOGI(kTag, "WEATHER_HTTP_END op=%s ok=1 bytes=%u elapsed_ms=%u", operation,
             static_cast<unsigned>(body.size()),
             static_cast<unsigned>((close_us - start_us) / 1000));
    return true;
}

// ---------------------------------------------------------------------------
// MET Norway locationforecast (fallback provider, no API key).
//
// The compact response is tens of kilobytes (hourly for ~2.5 days, then
// 6-hourly up to 10 days). It is parsed while streaming with a small
// fixed-size tokenizer: no body buffer and no cJSON tree, so memory use does
// not depend on the response size.
// ---------------------------------------------------------------------------
constexpr uint8_t kUnknownPrecipitationProbability = kUnknownProbability;
constexpr size_t kMaxMetNoBytes = 512 * 1024;

int64_t DaysFromCivil(int64_t y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

// "2026-11-10T19:00:00Z" -> seconds since epoch (UTC).
bool ParseIsoUtc(const char* text, int64_t& out) {
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    if (sscanf(text, "%4d-%2d-%2dT%2d:%2d:%2d", &y, &mo, &d, &h, &mi, &s) != 6) return false;
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || s > 60) return false;
    out = DaysFromCivil(y, static_cast<unsigned>(mo), static_cast<unsigned>(d)) * 86400 + h * 3600 +
          mi * 60 + s;
    return true;
}

int64_t FloorDiv(int64_t a, int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

// Maps a met.no symbol_code to the internal (WeatherAPI-style) condition code.
uint16_t MapMetNoSymbol(const char* symbol) {
    std::string base(symbol);
    const char* suffixes[] = {"_day", "_night", "_polartwilight"};
    for (const char* suffix : suffixes) {
        const size_t len = strlen(suffix);
        if (base.size() > len && base.compare(base.size() - len, len, suffix) == 0) {
            base.resize(base.size() - len);
            break;
        }
    }
    if (base == "clearsky") return 1000;
    if (base == "fair" || base == "partlycloudy") return 1003;
    if (base == "cloudy") return 1009;
    if (base == "fog") return 1030;
    if (base.find("thunder") != std::string::npos) return 1087;
    if (base.find("sleet") != std::string::npos) return 1069;
    if (base.find("snow") != std::string::npos) return 1066;
    if (base.find("heavyrain") != std::string::npos) return 1195;
    if (base.find("rain") != std::string::npos) return 1183;
    return 1009;
}

class MetNoForecastParser {
public:
    // now_utc: current UTC time; local_offset_s: offset that turns UTC into the
    // device's displayed local time (days are split on that local midnight).
    MetNoForecastParser(int64_t now_utc, int64_t local_offset_s)
        : now_utc_(now_utc), local_offset_s_(local_offset_s),
          today_(FloorDiv(now_utc + local_offset_s, 86400)) {
        for (auto& day : days_) day = DayAccumulator{};
    }

    void Feed(const char* data, size_t size) {
        for (size_t i = 0; i < size; ++i) Step(data[i]);
    }

    bool Finish(WeatherData& out, WeatherDetails* details) {
        if (in_scalar_) {
            in_scalar_ = false;
            OnScalar();
        }
        FlushEntry();
        if (!have_current_ || entries_ == 0) return false;
        out.current = current_;
        for (int i = 0; i < 3; ++i) {
            const auto& acc = days_[i];
            if (!acc.has_temp) return false;
            out.days[i].temp_min = acc.temp_min;
            out.days[i].temp_max = acc.temp_max;
            out.days[i].weather_code = acc.has_symbol ? acc.code : 1009;
            out.days[i].precipitation_probability = kUnknownPrecipitationProbability;
            out.days[i].precipitation_mm = acc.precipitation_mm;
            out.days[i].has_precipitation = acc.has_precipitation;
        }
        if (details) {
            // met.no compact has no UV or gusts; days end where the
            // forecast stops covering a whole local day.
            details->day_count = 0;
            for (int i = 0; i < kDays && days_[i].has_temp; ++i) {
                details->days[i] = i < 3 ? out.days[i] : WeatherDay{};
                if (i >= 3) {
                    const auto& acc = days_[i];
                    details->days[i].temp_min = acc.temp_min;
                    details->days[i].temp_max = acc.temp_max;
                    details->days[i].weather_code = acc.has_symbol ? acc.code : 1009;
                    details->days[i].precipitation_probability = kUnknownPrecipitationProbability;
                    details->days[i].precipitation_mm = acc.precipitation_mm;
                    details->days[i].has_precipitation = acc.has_precipitation;
                }
                details->day_count = static_cast<uint8_t>(i + 1);
            }
            details->pressure_hpa = current_pressure_;
            details->has_pressure = has_current_pressure_;
            details->cloud_cover = static_cast<uint8_t>(std::lround(current_cloud_cover_));
            details->has_cloud_cover = has_current_cloud_cover_;
            details->valid = true;
        }
        return true;
    }

    bool syntax_overflow() const { return overflow_; }
    int entries() const { return entries_; }

private:
    static constexpr int kMaxDepth = 12;
    static constexpr size_t kTokenSize = 48;

    struct Level {
        bool is_object = false;
        bool expect_key = false;
        char key[kTokenSize] = {};
    };
    struct Entry {
        int64_t time = 0;
        bool valid = false;
        float temperature = 0, wind_speed = 0, wind_direction = 0, humidity = 0;
        bool has_temperature = false, has_wind = false, has_direction = false, has_humidity = false;
        float pressure = 0, cloud_cover = 0;
        bool has_pressure = false, has_cloud_cover = false;
        char symbol1[kTokenSize] = {}, symbol6[kTokenSize] = {}, symbol12[kTokenSize] = {};
        float precip1 = 0, precip6 = 0;
        bool has_precip1 = false, has_precip6 = false;
    };
    struct DayAccumulator {
        float temp_min = 0, temp_max = 0;
        bool has_temp = false;
        float precipitation_mm = 0;
        bool has_precipitation = false;
        uint16_t code = 1009;
        bool has_symbol = false;
        int symbol_distance = 99;  // hours from local noon of the chosen symbol
    };

    void Step(char c) {
        if (in_string_) {
            if (escape_) {
                escape_ = false;
                Append(c);
            } else if (c == '\\') {
                escape_ = true;
            } else if (c == '"') {
                in_string_ = false;
                OnString();
            } else {
                Append(c);
            }
            return;
        }
        if (in_scalar_) {
            if ((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.' || c == 'e' ||
                c == 'E' || (c >= 'a' && c <= 'z')) {
                if (scalar_len_ + 1 < sizeof(scalar_)) scalar_[scalar_len_++] = c;
                return;
            }
            in_scalar_ = false;
            OnScalar();
        }
        switch (c) {
            case '{':
                Push(true);
                break;
            case '[':
                Push(false);
                break;
            case '}':
            case ']':
                if (depth_ > 0) --depth_;
                break;
            case '"':
                in_string_ = true;
                token_len_ = 0;
                break;
            case ':':
                if (Top() && Top()->is_object) Top()->expect_key = false;
                break;
            case ',':
                if (Top() && Top()->is_object) Top()->expect_key = true;
                break;
            case ' ':
            case '\n':
            case '\r':
            case '\t':
                break;
            default:
                in_scalar_ = true;
                scalar_len_ = 0;
                scalar_[scalar_len_++] = c;
                break;
        }
    }

    Level* Top() { return depth_ > 0 && depth_ <= kMaxDepth ? &stack_[depth_ - 1] : nullptr; }
    const char* KeyAt(int level) const {
        return level >= 0 && level < depth_ && level < kMaxDepth ? stack_[level].key : "";
    }

    void Push(bool is_object) {
        ++depth_;
        if (depth_ > kMaxDepth) {
            overflow_ = true;
            return;
        }
        Level& level = stack_[depth_ - 1];
        level.is_object = is_object;
        level.expect_key = is_object;
        level.key[0] = '\0';
    }

    void Append(char c) {
        if (token_len_ + 1 < kTokenSize) token_[token_len_++] = c;
    }

    void OnString() {
        token_[token_len_] = '\0';
        Level* top = Top();
        if (top && top->is_object && top->expect_key) {
            memcpy(top->key, token_, token_len_ + 1);
            return;
        }
        OnValue(token_, true);
    }

    void OnScalar() {
        scalar_[scalar_len_] = '\0';
        OnValue(scalar_, false);
    }

    void OnValue(const char* value, bool is_string) {
        Level* top = Top();
        if (!top || !top->is_object) return;
        const char* key = top->key;
        const char* parent = KeyAt(depth_ - 2);
        const char* grand = KeyAt(depth_ - 3);
        if (is_string) {
            if (strcmp(key, "time") == 0) {
                FlushEntry();
                entry_ = Entry{};
                entry_.valid = ParseIsoUtc(value, entry_.time);
            } else if (strcmp(key, "symbol_code") == 0 && strcmp(parent, "summary") == 0) {
                char* target = strcmp(grand, "next_1_hours") == 0   ? entry_.symbol1
                               : strcmp(grand, "next_6_hours") == 0 ? entry_.symbol6
                               : strcmp(grand, "next_12_hours") == 0 ? entry_.symbol12
                                                                      : nullptr;
                if (target) {
                    strncpy(target, value, kTokenSize - 1);
                    target[kTokenSize - 1] = '\0';
                }
            }
            return;
        }
        if (strcmp(parent, "details") != 0) return;
        char* end = nullptr;
        const float number = strtof(value, &end);
        if (end == value || !std::isfinite(number)) return;
        if (strcmp(grand, "instant") == 0) {
            if (strcmp(key, "air_temperature") == 0) {
                entry_.temperature = number;
                entry_.has_temperature = true;
            } else if (strcmp(key, "wind_speed") == 0) {
                entry_.wind_speed = number;
                entry_.has_wind = true;
            } else if (strcmp(key, "wind_from_direction") == 0) {
                entry_.wind_direction = number;
                entry_.has_direction = true;
            } else if (strcmp(key, "relative_humidity") == 0) {
                entry_.humidity = number;
                entry_.has_humidity = true;
            } else if (strcmp(key, "air_pressure_at_sea_level") == 0) {
                entry_.pressure = number;
                entry_.has_pressure = true;
            } else if (strcmp(key, "cloud_area_fraction") == 0) {
                entry_.cloud_cover = number;
                entry_.has_cloud_cover = true;
            }
        } else if (strcmp(key, "precipitation_amount") == 0) {
            if (strcmp(grand, "next_1_hours") == 0) {
                entry_.precip1 = number;
                entry_.has_precip1 = true;
            } else if (strcmp(grand, "next_6_hours") == 0) {
                entry_.precip6 = number;
                entry_.has_precip6 = true;
            }
        }
    }

    void FlushEntry() {
        if (!entry_.valid || !entry_.has_temperature) {
            entry_.valid = false;
            return;
        }
        ++entries_;
        const int64_t local = entry_.time + local_offset_s_;
        const int day = static_cast<int>(FloorDiv(local, 86400) - today_);
        const int local_hour = static_cast<int>((local - FloorDiv(local, 86400) * 86400) / 3600);
        const char* symbol = entry_.symbol1[0] ? entry_.symbol1
                             : entry_.symbol6[0] ? entry_.symbol6
                                                 : entry_.symbol12;

        if (!have_current_ && entry_.time + 3600 > now_utc_) {
            have_current_ = true;
            current_.temperature = entry_.temperature;
            current_.wind_speed = entry_.has_wind ? entry_.wind_speed : 0.0f;
            current_.wind_direction =
                entry_.has_direction ? static_cast<uint16_t>(std::lround(entry_.wind_direction)) % 360 : 0;
            if (entry_.has_humidity && entry_.humidity >= 0 && entry_.humidity <= 100) {
                current_.humidity = static_cast<uint8_t>(std::lround(entry_.humidity));
                current_.has_humidity = true;
            }
            if (entry_.has_precip1) {
                current_.precipitation_mm = entry_.precip1;
                current_.has_precipitation = true;
            }
            current_.weather_code = symbol[0] ? MapMetNoSymbol(symbol) : 1009;
            current_.has_apparent_temperature = false;
            current_pressure_ = entry_.pressure;
            has_current_pressure_ = entry_.has_pressure && entry_.pressure > 800 && entry_.pressure < 1200;
            current_cloud_cover_ = entry_.cloud_cover;
            has_current_cloud_cover_ =
                entry_.has_cloud_cover && entry_.cloud_cover >= 0 && entry_.cloud_cover <= 100;
        }

        if (day >= 0 && day < kDays) {
            DayAccumulator& acc = days_[day];
            if (!acc.has_temp) {
                acc.temp_min = acc.temp_max = entry_.temperature;
                acc.has_temp = true;
            } else {
                acc.temp_min = std::min(acc.temp_min, entry_.temperature);
                acc.temp_max = std::max(acc.temp_max, entry_.temperature);
            }
            // Hourly section: 1 h amounts; 6-hourly section: 6 h amounts.
            if (entry_.has_precip1) {
                acc.precipitation_mm += entry_.precip1;
                acc.has_precipitation = true;
            } else if (entry_.has_precip6) {
                acc.precipitation_mm += entry_.precip6;
                acc.has_precipitation = true;
            }
            const char* day_symbol = entry_.symbol6[0] ? entry_.symbol6 : symbol;
            const int distance = std::abs(local_hour - 12);
            if (day_symbol[0] && distance < acc.symbol_distance) {
                acc.code = MapMetNoSymbol(day_symbol);
                acc.has_symbol = true;
                acc.symbol_distance = distance;
            }
        }
        entry_.valid = false;
    }

    const int64_t now_utc_;
    const int64_t local_offset_s_;
    const int64_t today_;
    Level stack_[kMaxDepth];
    int depth_ = 0;
    bool overflow_ = false;
    bool in_string_ = false;
    bool escape_ = false;
    char token_[kTokenSize] = {};
    size_t token_len_ = 0;
    bool in_scalar_ = false;
    char scalar_[24] = {};
    size_t scalar_len_ = 0;
    Entry entry_{};
    int entries_ = 0;
    bool have_current_ = false;
    WeatherCurrent current_{};
    float current_pressure_ = 0, current_cloud_cover_ = 0;
    bool has_current_pressure_ = false, has_current_cloud_cover_ = false;
    static constexpr int kDays = WeatherDetails::kMaxDays;
    DayAccumulator days_[kDays];
};

// Makes StreamHttp send a JSON POST with the Yandex key instead of a GET.
struct YandexPost {
    std::string key;
    std::string body;
    int status = -1;  // out: HTTP status, -1 without a connection
};

// Streams an HTTPS response body into `sink` in small chunks.
bool StreamHttp(const char* operation, const std::string& url, const char* user_agent,
                size_t max_bytes, const std::function<void(const char*, size_t)>& sink,
                std::string& error, YandexPost* post = nullptr) {
    const int64_t start_us = esp_timer_get_time();
    ESP_LOGI(kTag, "WEATHER_HTTP_START op=%s", operation);
    LogMemory("http_before_open");
    auto network = Board::GetInstance().GetNetwork();
    auto http = network ? network->CreateHttp(0) : nullptr;
    if (!http) {
        error = "network_unavailable";
        return false;
    }
    http->SetTimeout(10000);
    http->SetHeader("Accept", "application/json");
    if (user_agent) http->SetHeader("User-Agent", user_agent);
    if (post) {
        http->SetHeader("Content-Type", "application/json");
        http->SetHeader("X-Yandex-Weather-Key", post->key);
        http->SetContent(std::move(post->body));
    }
    if (!http->Open(post ? "POST" : "GET", url)) {
        error = "http_open_failed";
        http.reset();
        ESP_LOGW(kTag, "WEATHER_HTTP_END op=%s ok=0 error=%s elapsed_ms=%u", operation,
                 error.c_str(), static_cast<unsigned>((esp_timer_get_time() - start_us) / 1000));
        return false;
    }
    const int status = http->GetStatusCode();
    if (post) post->status = status;
    ESP_LOGI(kTag, "WEATHER_HTTP_HEADERS op=%s status=%d content_length=%u", operation, status,
             static_cast<unsigned>(http->GetBodyLength()));
    if (status != 200) {
        error = "http_status";
        http->Close();
        http.reset();
        return false;
    }
    char chunk[2048];
    size_t total = 0;
    int bytes_read = 0;
    while ((bytes_read = http->Read(chunk, sizeof(chunk))) > 0) {
        total += static_cast<size_t>(bytes_read);
        if (total > max_bytes) {
            error = "response_too_large";
            break;
        }
        sink(chunk, static_cast<size_t>(bytes_read));
    }
    http->Close();
    http.reset();
    LogMemory("http_after_release");
    if (error.empty() && bytes_read < 0) error = "http_read_failed";
    ESP_LOGI(kTag, "WEATHER_HTTP_END op=%s ok=%d bytes=%u elapsed_ms=%u", operation,
             error.empty() ? 1 : 0, static_cast<unsigned>(total),
             static_cast<unsigned>((esp_timer_get_time() - start_us) / 1000));
    return error.empty();
}

// Provider that answered last; tried first on the next refresh (also after a
// reboot) so a blocked provider does not cost a connection timeout every time.
// Persisted in NVS namespace "weather", key "provider" (0 Open-Meteo, 1 met.no,
// 2 Yandex).
enum class WeatherProvider : int { OpenMeteo = 0, MetNo = 1, Yandex = 2 };

WeatherProvider ToProvider(int value) {
    return value == static_cast<int>(WeatherProvider::MetNo)    ? WeatherProvider::MetNo
           : value == static_cast<int>(WeatherProvider::Yandex) ? WeatherProvider::Yandex
                                                                : WeatherProvider::OpenMeteo;
}

const char* ProviderName(WeatherProvider provider) {
    return provider == WeatherProvider::MetNo    ? "met_no"
           : provider == WeatherProvider::Yandex ? "yandex"
                                                 : "open_meteo";
}

// Yandex key and the time of the last request. Loaded from NVS on the main
// task; the weather worker (PSRAM stack) uses these copies only.
std::mutex g_yandex_mutex;
std::string g_yandex_key;
std::atomic<bool> g_yandex_has_key{false};
std::atomic<int32_t> g_yandex_last_request{0};  // epoch seconds, 0 = never
std::atomic<int> g_yandex_status{0};

bool YandexRequestAllowed(time_t now) {
    const int64_t last = g_yandex_last_request.load();
    // now < last: the clock was set back, do not wait for it to catch up.
    return last == 0 || now < last || now - last >= WeatherService::kYandexIntervalSeconds;
}

constexpr int kProviderNotLoaded = -1;
std::atomic<int> g_preferred_provider{kProviderNotLoaded};

// Reads the stored provider. Must run on a task with an internal-RAM stack:
// NVS reads go through the flash driver, which asserts on a PSRAM stack.
// Called from WeatherService::Initialize (main task); the weather worker only
// reads the cached value.
WeatherProvider LoadPreferredProviderFromNvs() {
    int value = g_preferred_provider.load();
    if (value == kProviderNotLoaded) {
        Settings settings("weather", false);
        value = static_cast<int>(ToProvider(settings.GetInt("provider", 0)));
        g_preferred_provider.store(value);
        {
            std::lock_guard<std::mutex> lock(g_yandex_mutex);
            g_yandex_key = settings.GetString("yandex_key");
            g_yandex_has_key = !g_yandex_key.empty();
        }
        g_yandex_last_request = settings.GetInt("yandex_ts", 0);
        ESP_LOGI(kTag, "WEATHER_PROVIDER_LOADED provider=%s yandex_key=%d", ProviderName(ToProvider(value)),
                 g_yandex_has_key.load() ? 1 : 0);
    }
    return static_cast<WeatherProvider>(value);
}

WeatherProvider PreferredProvider() {
    return ToProvider(g_preferred_provider.load());
}

void SavePreferredProvider(WeatherProvider provider) {
    const int value = static_cast<int>(provider);
    if (g_preferred_provider.exchange(value) == value) return;
    // The weather worker runs on a PSRAM stack, and a task with a PSRAM stack
    // must not start a flash operation (ESP-IDF asserts in cache_utils.c).
    // Persist from the main task, whose stack is in internal RAM.
    Application::GetInstance().Schedule([value]() {
        Settings settings("weather", true);
        settings.SetInt("provider", value);
        ESP_LOGI(kTag, "WEATHER_PROVIDER_SAVED provider=%s", ProviderName(ToProvider(value)));
    });
}

void AddLocationJson(cJSON* result, const WeatherLocation& location) {
    cJSON_AddStringToObject(result, "name", location.name.c_str());
    cJSON_AddStringToObject(result, "country", location.country.c_str());
    cJSON_AddStringToObject(result, "country_code", location.country_code.c_str());
    cJSON_AddStringToObject(result, "region", location.region.c_str());
    cJSON_AddStringToObject(result, "timezone", location.timezone.c_str());
    cJSON_AddStringToObject(result, "location_id", location.provider_id.c_str());
    cJSON_AddNumberToObject(result, "latitude", location.latitude);
    cJSON_AddNumberToObject(result, "longitude", location.longitude);
}

void AddWeatherJson(cJSON* result, const WeatherLocation& location, const WeatherData& data,
                    uint8_t forecast_days) {
    AddLocationJson(result, location);
    cJSON_AddNumberToObject(result, "updated_at", static_cast<double>(data.last_successful_update));
    cJSON_AddNumberToObject(result, "temperature_c", data.current.temperature);
    cJSON_AddNumberToObject(result, "weather_code", data.current.weather_code);
    cJSON_AddStringToObject(result, "condition",
                            WeatherService::DescriptionForCode(data.current.weather_code, data.current.is_day));
    cJSON_AddNumberToObject(result, "wind_speed_mps", data.current.wind_speed);
    cJSON_AddNumberToObject(result, "wind_direction_deg", data.current.wind_direction);
    cJSON_AddBoolToObject(result, "is_day", data.current.is_day);
    if (data.current.has_apparent_temperature)
        cJSON_AddNumberToObject(result, "feels_like_c", data.current.apparent_temperature);
    if (data.current.has_humidity)
        cJSON_AddNumberToObject(result, "humidity_percent", data.current.humidity);
    if (data.current.has_precipitation)
        cJSON_AddNumberToObject(result, "precipitation_mm", data.current.precipitation_mm);
    cJSON* forecast = cJSON_AddArrayToObject(result, "forecast");
    for (uint8_t i = 0; i < std::min<uint8_t>(forecast_days, data.day_count); ++i) {
        const auto& day = data.days[i];
        cJSON* item = cJSON_CreateObject();
        cJSON_AddNumberToObject(item, "day_offset", i);
        cJSON_AddNumberToObject(item, "temperature_min_c", day.temp_min);
        cJSON_AddNumberToObject(item, "temperature_max_c", day.temp_max);
        cJSON_AddNumberToObject(item, "weather_code", day.weather_code);
        cJSON_AddStringToObject(item, "condition", WeatherService::DescriptionForCode(day.weather_code));
        if (day.precipitation_probability != kUnknownPrecipitationProbability)
            cJSON_AddNumberToObject(item, "precipitation_probability_percent", day.precipitation_probability);
        if (day.has_precipitation) cJSON_AddNumberToObject(item, "precipitation_mm", day.precipitation_mm);
        cJSON_AddItemToArray(forecast, item);
    }
}
}  // namespace

struct WeatherService::Request {
    enum class Kind { Refresh, Search, OneOffWeather } kind = Kind::Refresh;
    uint32_t id = 0;
    std::string query;
    std::string country;
    std::string region;
    std::string candidate_id;
    uint8_t forecast_days = 3;
    std::function<void(const std::string&)> callback;
};

const WeatherLocation kFnkWeatherLocation = {51.5074, -0.1278, Lang::Strings::UI_WEATHER_DEFAULT_CITY, "United Kingdom", "GB",
                                              "England", "Europe/London", "default-london"};

WeatherService& WeatherService::GetInstance() {
    static WeatherService instance;
    return instance;
}

void WeatherService::RegisterMcpTools() {
    auto& mcp = McpServer::GetInstance();
    mcp.AddAsyncTool(
        "self.weather",
        "Weather operations. Set action to one of: search_city, get_city, set_city, get_weather, "
        "manual_city. "
        "For search_city, query is required and the result contains verified candidate_id values; "
        "never invent coordinates or IDs. For set_city, use a recent candidate_id returned by "
        "search_city; it is persisted in NVS and becomes the Weather screen location. For get_city, "
        "return the persistent city. For get_weather, omit candidate_id for the persistent city or "
        "provide a verified candidate_id for a one-off forecast; forecast_days is 1..3. "
        "The tool preserves ambiguous-city clarification. Forecasts come from Open-Meteo with MET Norway "
        "as an automatic fallback; fields a source does not provide (feels_like_c, "
        "precipitation_probability_percent) are omitted. is_day=false means night at the city. "
        "Error weather_sources_unavailable means every weather source failed: say the weather service is "
        "unavailable and do not guess values. manual_city is allowed only after search_city returned "
        "geocoding_unavailable: pass query (city name) and the city's latitude/longitude as decimal "
        "strings; it returns a candidate_id for get_weather or set_city.",
        PropertyList({Property("action", kPropertyTypeString),
                      Property("query", kPropertyTypeString, ""),
                      Property("country", kPropertyTypeString, ""),
                      Property("region", kPropertyTypeString, ""),
                      Property("candidate_id", kPropertyTypeString, ""),
                      Property("latitude", kPropertyTypeString, ""),
                      Property("longitude", kPropertyTypeString, ""),
                      Property("forecast_days", kPropertyTypeInteger, 3, 1, 3)}),
        [this](const PropertyList& properties, AsyncMcpCompletion completion) mutable {
            const std::string action = properties["action"].value<std::string>();
            static std::atomic<uint32_t> next_call_id{0};
            const uint32_t call_id = ++next_call_id;
            ESP_LOGI(kTag, "WEATHER_MCP_START call=%u action=%s", static_cast<unsigned>(call_id),
                     action.c_str());
            if (action == "search_city") {
                auto complete_async = [call_id, action, completion = std::move(completion)](
                                           const std::string& result) mutable {
                    ESP_LOGI(kTag, "WEATHER_MCP_RESULT_READY call=%u action=%s bytes=%u",
                             static_cast<unsigned>(call_id), action.c_str(),
                             static_cast<unsigned>(result.size()));
                    completion(result);
                    ESP_LOGI(kTag, "WEATHER_MCP_RESULT_RETURNED call=%u action=%s",
                             static_cast<unsigned>(call_id), action.c_str());
                };
                SearchCitiesAsync(
                    properties["query"].value<std::string>(),
                    properties["country"].value<std::string>(),
                    properties["region"].value<std::string>(),
                    std::move(complete_async));
                return;
            }
            if (action == "get_weather") {
                auto complete_async = [call_id, action, completion = std::move(completion)](
                                           const std::string& result) mutable {
                    ESP_LOGI(kTag, "WEATHER_MCP_RESULT_READY call=%u action=%s bytes=%u",
                             static_cast<unsigned>(call_id), action.c_str(),
                             static_cast<unsigned>(result.size()));
                    completion(result);
                    ESP_LOGI(kTag, "WEATHER_MCP_RESULT_RETURNED call=%u action=%s",
                             static_cast<unsigned>(call_id), action.c_str());
                };
                GetWeatherAsync(
                    properties["candidate_id"].value<std::string>(),
                    static_cast<uint8_t>(properties["forecast_days"].value<int>()),
                    std::move(complete_async));
                return;
            }
            if (action == "manual_city") {
                std::string error;
                WeatherCityCandidate candidate;
                const bool ok = AddManualCandidate(properties["query"].value<std::string>(),
                                                   properties["latitude"].value<std::string>(),
                                                   properties["longitude"].value<std::string>(),
                                                   candidate, error);
                cJSON* result = cJSON_CreateObject();
                cJSON_AddBoolToObject(result, "ok", ok);
                if (ok) {
                    cJSON_AddStringToObject(result, "candidate_id", candidate.candidate_id.c_str());
                    cJSON_AddStringToObject(result, "name", candidate.name.c_str());
                    cJSON_AddNumberToObject(result, "latitude", candidate.latitude);
                    cJSON_AddNumberToObject(result, "longitude", candidate.longitude);
                    cJSON_AddStringToObject(result, "source", "assistant_coordinates");
                } else {
                    cJSON_AddStringToObject(result, "error", error.c_str());
                }
                completion(result);
                ESP_LOGI(kTag, "WEATHER_MCP_RESULT_RETURNED call=%u action=%s ok=%d",
                         static_cast<unsigned>(call_id), action.c_str(), ok ? 1 : 0);
                return;
            }
            if (action == "get_city") {
                cJSON* result = cJSON_CreateObject();
                cJSON_AddBoolToObject(result, "ok", true);
                AddLocationJson(result, GetLocation());
                completion(result);
                ESP_LOGI(kTag, "WEATHER_MCP_RESULT_RETURNED call=%u action=%s",
                         static_cast<unsigned>(call_id), action.c_str());
                return;
            }
            if (action == "set_city") {
                std::string error;
                const bool ok = SetLocationByCandidate(properties["candidate_id"].value<std::string>(), error);
                cJSON* result = cJSON_CreateObject();
                cJSON_AddBoolToObject(result, "ok", ok);
                if (ok) {
                    cJSON_AddStringToObject(result, "message", "weather_city_changed");
                    AddLocationJson(result, GetLocation());
                } else {
                    cJSON_AddStringToObject(result, "error", error.c_str());
                }
                completion(result);
                ESP_LOGI(kTag, "WEATHER_MCP_RESULT_RETURNED call=%u action=%s",
                         static_cast<unsigned>(call_id), action.c_str());
                return;
            }
            ESP_LOGW(kTag, "WEATHER_MCP_RESULT_READY call=%u action=%s error=invalid_action",
                     static_cast<unsigned>(call_id), action.c_str());
            completion(JsonError("invalid_action"));
            ESP_LOGI(kTag, "WEATHER_MCP_RESULT_RETURNED call=%u action=%s",
                     static_cast<unsigned>(call_id), action.c_str());
        });
}

int WeatherService::GetSelectedProvider() const { return static_cast<int>(PreferredProvider()); }

void WeatherService::SelectProvider(int provider) {
    const WeatherProvider chosen = ToProvider(provider);
    if (PreferredProvider() == chosen) return;
    SavePreferredProvider(chosen);  // NVS written on the main task
    Refresh("provider");
}

bool WeatherService::SetYandexKey(const std::string& key) {
    if (key.size() > kMaxYandexKeyLength) return false;
    for (const char c : key) {
        if (c <= ' ' || c > '~') return false;  // it goes into an HTTP header
    }
    {
        std::lock_guard<std::mutex> lock(g_yandex_mutex);
        // A fresh key works only after some minutes: saving a rejected key once
        // more asks again without waiting for the hour to pass.
        if (g_yandex_key == key && (key.empty() || g_yandex_status.load() != 403)) return true;
        Settings settings(kSettingsNamespace, true);
        if (!settings.IsOpen()) return false;
        if (key.empty()) {
            settings.EraseKey("yandex_key");
        } else if (!settings.TrySetString("yandex_key", key)) {
            return false;
        }
        // A new key has its own quota: its first request goes out at once.
        settings.SetInt("yandex_ts", 0);
        if (!settings.Commit()) return false;
        g_yandex_key = key;
        g_yandex_has_key = !key.empty();
    }
    g_yandex_last_request = 0;
    g_yandex_status = 0;
    ESP_LOGI(kTag, "WEATHER_YANDEX_KEY configured=%d", key.empty() ? 0 : 1);
    return true;
}

bool WeatherService::HasYandexKey() const { return g_yandex_has_key.load(); }
int WeatherService::GetYandexStatus() const { return g_yandex_status.load(); }

bool WeatherService::HoldYandexData(time_t now) const {
    return PreferredProvider() == WeatherProvider::Yandex && data_.valid &&
           data_.provider == static_cast<int8_t>(WeatherProvider::Yandex) &&
           now >= data_.last_successful_update &&
           now - data_.last_successful_update < kYandexIntervalSeconds;
}

void WeatherService::Initialize() {
    portENTER_CRITICAL(&lock_);
    if (initialized_) {
        portEXIT_CRITICAL(&lock_);
        return;
    }
    initialized_ = true;
    portEXIT_CRITICAL(&lock_);
    LoadLocation();
    LoadCache();
    LoadPreferredProviderFromNvs();
    if (xTaskCreateWithCaps(WeatherWorkerTask, "weather_worker", kWeatherTaskStackBytes, this,
                            kWeatherTaskPriority, &worker_task_,
                            kWeatherTaskMemoryCaps) != pdPASS) {
        worker_start_failed_ = true;
        ESP_LOGE(kTag, "WEATHER_WORKER_CREATE_FAILED");
    } else {
        ESP_LOGI(kTag, "WEATHER_WORKER_READY stack_caps=%s stack_bytes=%u",
                 kWeatherTaskStackLocation, static_cast<unsigned>(kWeatherTaskStackBytes));
    }
    const auto location = GetLocation();
    ESP_LOGI(kTag, "WEATHER_INIT lat=%.4f lon=%.4f city=%s country=%s", location.latitude,
             location.longitude, location.name.c_str(), location.country.c_str());
}

void WeatherService::SetNetworkConnected(bool connected) {
    portENTER_CRITICAL(&lock_);
    network_connected_ = connected;
    if (connected) pending_refresh_ = true;
    portEXIT_CRITICAL(&lock_);
}

void WeatherService::SetApplicationIdle(bool idle) {
    portENTER_CRITICAL(&lock_);
    application_idle_ = idle;
    portEXIT_CRITICAL(&lock_);
}

void WeatherService::SetAudioReady(bool ready) {
    portENTER_CRITICAL(&lock_);
    audio_ready_ = ready;
    portEXIT_CRITICAL(&lock_);
}

void WeatherService::Tick() {
    bool due = false;
    bool pending = false;
    bool has_data = false;
    bool ready = false;
    bool log_wait = false;
    bool log_synced = false;
    const bool time_valid = IsTimeValid();
    const bool radio_active = InternetRadioPlayer::GetInstance().IsActive();
    const uint32_t now = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    const time_t wall_now = time(nullptr);
    // Yandex is chosen but other data are shown (new key, hourly limit over).
    const bool yandex_ready = PreferredProvider() == WeatherProvider::Yandex && g_yandex_has_key.load() &&
                              YandexRequestAllowed(wall_now);
    portENTER_CRITICAL(&lock_);
    pending = pending_refresh_;
    has_data = data_.valid;
    ready = !kRequiresReadyGate || (application_idle_ && audio_ready_);
    due = network_connected_ && time_valid && !data_.request_active && ready && !radio_active &&
          (pending || !data_.valid || now - last_attempt_ms_ >= kUpdateIntervalMs ||
           (yandex_ready && data_.provider != static_cast<int8_t>(WeatherProvider::Yandex)));
    if (time_valid && HoldYandexData(wall_now)) {
        due = false;
        if (data_.stale) {  // the cache of a recent reboot is still current
            data_.stale = false;
            ++data_.generation;
        }
    }
    if (network_connected_ && !time_valid && !time_wait_logged_) {
        time_wait_logged_ = true;
        log_wait = true;
    } else if (time_valid && time_wait_logged_) {
        time_wait_logged_ = false;
        log_synced = true;
    }
    portEXIT_CRITICAL(&lock_);
    if (log_wait) ESP_LOGI(kTag, "WEATHER_WAIT_TIME_SYNC");
    if (log_synced) ESP_LOGI(kTag, "WEATHER_TIME_SYNCED timestamp=%lld", static_cast<long long>(time(nullptr)));
    if (due) Refresh(pending ? "deferred" : (has_data ? "interval" : "startup"));
}

bool WeatherService::Enqueue(std::shared_ptr<Request> request) {
    if (!request) return false;
    if (worker_task_ == nullptr) {
        if (worker_start_failed_) return false;
        Initialize();
    }
    if (worker_task_ == nullptr) return false;
    {
        std::lock_guard<std::mutex> lock(request_mutex_);
        if (requests_.size() >= 4) return false;
        request->id = ++next_request_id_;
        requests_.push_back(std::move(request));
    }
    xTaskNotifyGive(worker_task_);
    return true;
}

bool WeatherService::PopRequest(std::shared_ptr<Request>& request) {
    std::lock_guard<std::mutex> lock(request_mutex_);
    if (requests_.empty()) return false;
    request = std::move(requests_.front());
    requests_.erase(requests_.begin());
    return true;
}

void WeatherService::WeatherWorkerTask(void* arg) {
    static_cast<WeatherService*>(arg)->WorkerLoop();
    vTaskDeleteWithCaps(nullptr);
}

void WeatherService::WorkerLoop() {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        std::shared_ptr<Request> request;
        while (PopRequest(request)) {
            const char* kind = request->kind == Request::Kind::Refresh
                                   ? "refresh"
                                   : (request->kind == Request::Kind::Search ? "search" : "one_off");
            const int64_t start_us = esp_timer_get_time();
            ESP_LOGI(kTag, "WEATHER_WORKER_START id=%u kind=%s", static_cast<unsigned>(request->id),
                     kind);
            if (request->kind == Request::Kind::Refresh) RunRefresh();
            else if (request->kind == Request::Kind::Search) RunSearch(request);
            else RunOneOffWeather(request);
            ESP_LOGI(kTag, "WEATHER_WORKER_END id=%u kind=%s elapsed_ms=%u",
                     static_cast<unsigned>(request->id), kind,
                     static_cast<unsigned>((esp_timer_get_time() - start_us) / 1000));
            request.reset();
        }
    }
}

bool WeatherService::Refresh(const char* reason) {
    const bool radio_active = InternetRadioPlayer::GetInstance().IsActive();
    const bool time_valid = IsTimeValid();
    bool request_already_active = false;
    const time_t wall_now = time(nullptr);
    portENTER_CRITICAL(&lock_);
    if (!network_connected_) {
        portEXIT_CRITICAL(&lock_);
        return false;
    }
    if (time_valid && HoldYandexData(wall_now)) {
        pending_refresh_ = false;
        portEXIT_CRITICAL(&lock_);
        ESP_LOGI(kTag, "WEATHER_REFRESH_SKIPPED reason=%s yandex_hourly_limit=1", reason);
        return true;
    }
    const bool safe = time_valid && (!kRequiresReadyGate || (application_idle_ && audio_ready_)) && !radio_active;
    if (data_.request_active || !safe) {
        if (!pending_refresh_) {
            pending_refresh_ = true;
            ++data_.generation;
        }
        data_.refresh_deferred = true;
        data_.last_request_failed = false;
        request_already_active = data_.request_active;
        portEXIT_CRITICAL(&lock_);
        ESP_LOGI(kTag, "WEATHER_REFRESH_DEFERRED reason=%s active=%d", reason,
                 request_already_active ? 1 : 0);
        return true;
    }
    pending_refresh_ = false;
    data_.request_active = true;
    data_.refresh_deferred = false;
    last_attempt_ms_ = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    ++data_.generation;
    portEXIT_CRITICAL(&lock_);

    auto request = std::make_shared<Request>();
    request->kind = Request::Kind::Refresh;
    if (!Enqueue(request)) {
        portENTER_CRITICAL(&lock_);
        data_.request_active = false;
        pending_refresh_ = true;
        data_.refresh_deferred = true;
        data_.last_request_failed = true;
        portEXIT_CRITICAL(&lock_);
        ESP_LOGE(kTag, "WEATHER_UPDATE_FAILED reason=worker_unavailable keeping_cached_data=%d", data_.valid);
        return false;
    }
    ESP_LOGI(kTag, "WEATHER_REFRESH_REQUEST reason=%s", reason);
    return true;
}

void WeatherService::RunRefresh() {
    const bool radio_active = InternetRadioPlayer::GetInstance().IsActive();
    const bool time_valid = IsTimeValid();
    bool allowed = false;
    portENTER_CRITICAL(&lock_);
    allowed = network_connected_ && (!kRequiresReadyGate || (application_idle_ && audio_ready_)) &&
              time_valid && !radio_active;
    if (!allowed) {
        data_.request_active = false;
        pending_refresh_ = true;
        data_.refresh_deferred = true;
    }
    portEXIT_CRITICAL(&lock_);
    if (!allowed) {
        ESP_LOGI(kTag, "WEATHER_REFRESH_DEFERRED reason=admission_changed");
        return;
    }
    WeatherData parsed{};
    WeatherDetails details{};
    std::string error;
    const auto location = GetLocation();
    LogMemory("worker_refresh_start");
    const bool ok = FetchWeather(location, WeatherDetails::kMaxDays, parsed, &details, error);
    const bool radio_active_after_http = InternetRadioPlayer::GetInstance().IsActive();
    bool still_allowed = false;
    portENTER_CRITICAL(&lock_);
    still_allowed = network_connected_ &&
                    (!kRequiresReadyGate || (application_idle_ && audio_ready_)) &&
                    !radio_active_after_http;
    if (!still_allowed) {
        data_.request_active = false;
        pending_refresh_ = true;
        data_.refresh_deferred = true;
        data_.last_request_failed = false;
    }
    portEXIT_CRITICAL(&lock_);
    if (!still_allowed) {
        ESP_LOGI(kTag, "WEATHER_REFRESH_CANCELLED reason=admission_changed_after_http");
        return;
    }
    if (ok) {
        parsed.last_successful_update = time(nullptr);
        parsed.valid = true;
    }
    CompletePersistentRefresh(parsed, details, ok ? nullptr : error.c_str(), location.provider_id);
}

void WeatherService::CompletePersistentRefresh(const WeatherData& parsed, const WeatherDetails& details,
                                               const char* failure,
                                               const std::string& source_location_id) {
    {
        std::lock_guard<std::mutex> lock(location_mutex_);
        if (location_.provider_id != source_location_id) {
            portENTER_CRITICAL(&lock_);
            data_.request_active = false;
            pending_refresh_ = true;
            data_.refresh_deferred = true;
            data_.last_request_failed = false;
            ++data_.generation;
            portEXIT_CRITICAL(&lock_);
            ESP_LOGI(kTag, "WEATHER_REFRESH_DISCARDED reason=location_changed");
            return;
        }
    }
    bool had_cache = false;
    bool rerun_pending = false;
    portENTER_CRITICAL(&lock_);
    had_cache = data_.valid;
    rerun_pending = pending_refresh_;
    if (parsed.valid) {
        WeatherData result = parsed;
        result.generation = data_.generation + 1;
        result.refresh_deferred = rerun_pending;
        data_ = result;
        details_ = details;
    } else {
        data_.request_active = false;
        data_.refresh_deferred = rerun_pending;
        data_.last_request_failed = true;
        data_.stale = data_.valid;
        ++data_.generation;
    }
    portEXIT_CRITICAL(&lock_);
    if (parsed.valid) {
        SaveCache(parsed, details, GetLocation());
        ESP_LOGI(kTag, "WEATHER_UPDATE_OK timestamp=%lld", static_cast<long long>(parsed.last_successful_update));
    } else {
        ESP_LOGE(kTag, "WEATHER_UPDATE_FAILED reason=%s keeping_cached_data=%d",
                 failure ? failure : "unknown", had_cache ? 1 : 0);
    }
    LogMemory("after_update");
}

bool WeatherService::FetchWeather(const WeatherLocation& location, uint8_t forecast_days,
                                  WeatherData& parsed, WeatherDetails* details, std::string& error) {
    const WeatherProvider preferred = PreferredProvider();
    WeatherProvider order[3];
    int count = 0;
    if (preferred == WeatherProvider::Yandex && details && g_yandex_has_key.load() &&
        YandexRequestAllowed(time(nullptr))) {
        order[count++] = WeatherProvider::Yandex;
    }
    const bool met_no_first = preferred == WeatherProvider::MetNo;
    order[count++] = met_no_first ? WeatherProvider::MetNo : WeatherProvider::OpenMeteo;
    order[count++] = met_no_first ? WeatherProvider::OpenMeteo : WeatherProvider::MetNo;
    std::string first_error;
    for (int i = 0; i < count; ++i) {
        std::string attempt_error;
        WeatherData attempt = parsed;
        attempt.day_count = 3;  // the previous data may have had fewer
        WeatherDetails attempt_details{};
        WeatherDetails* const wanted_details = details ? &attempt_details : nullptr;
        const bool ok = order[i] == WeatherProvider::Yandex ? FetchYandex(location, attempt, attempt_details, attempt_error)
                        : order[i] == WeatherProvider::OpenMeteo
                            ? FetchOpenMeteo(location, forecast_days, attempt, wanted_details, attempt_error)
                            : FetchMetNo(location, attempt, wanted_details, attempt_error);
        if (ok) {
            parsed = attempt;
            if (details) *details = attempt_details;
            parsed.provider = static_cast<int8_t>(order[i]);
            if (order[i] != preferred) {
                ESP_LOGW(kTag, "WEATHER_PROVIDER_SWITCH to=%s after=%s", ProviderName(order[i]),
                         first_error.empty() ? "yandex_not_available" : first_error.c_str());
            }
            // The choice is the user's (Settings): a fallback does not replace it.
            return true;
        }
        if (i == 0) first_error = attempt_error;
        ESP_LOGW(kTag, "WEATHER_PROVIDER_FAILED provider=%s error=%s",
                 ProviderName(order[i]), attempt_error.c_str());
    }
    ESP_LOGW(kTag, "WEATHER_ALL_PROVIDERS_FAILED first=%s", first_error.c_str());
    error = "weather_sources_unavailable";
    return false;
}

bool WeatherService::FetchYandex(const WeatherLocation& location, WeatherData& parsed,
                                 WeatherDetails& details, std::string& error) {
    YandexPost post;
    {
        std::lock_guard<std::mutex> lock(g_yandex_mutex);
        post.key = g_yandex_key;
    }
    if (post.key.empty()) {
        error = "yandex_no_key";
        return false;
    }
    char query[640];
    snprintf(query, sizeof(query), kYandexQuery, location.latitude, location.longitude);
    // The query has no characters that JSON must escape.
    post.body = std::string("{\"query\":\"") + query + "\"}";

    // Every attempt counts, also a failed one. NVS is written on the main task.
    const int32_t now = static_cast<int32_t>(time(nullptr));
    g_yandex_last_request = now;
    Application::GetInstance().Schedule([now]() {
        // A key saved meanwhile has reset the time: keep the reset.
        if (g_yandex_last_request.load() != now) return;
        Settings settings(kSettingsNamespace, true);
        settings.SetInt("yandex_ts", now);
    });

    std::string body;
    const bool received = StreamHttp("forecast_yandex", kYandexUrl, nullptr, kMaxResponseBytes,
                                     [&body](const char* data, size_t size) { body.append(data, size); }, error, &post);
    g_yandex_status = post.status;
    if (!received) return false;
    std::unique_ptr<cJSON, decltype(&cJSON_Delete)> json(cJSON_ParseWithLength(body.data(), body.size()), &cJSON_Delete);
    if (!json || !ParseYandexResponse(json.get(), parsed, details)) {
        g_yandex_status = -2;
        error = "invalid_weather_response";
        auto errors = cJSON_GetObjectItemCaseSensitive(json.get(), "errors");
        ESP_LOGW(kTag, "WEATHER_PARSE_FAILED provider=yandex bytes=%u message=%.160s",
                 static_cast<unsigned>(body.size()), JsonString(cJSON_GetArrayItem(errors, 0), "message"));
        return false;
    }
    ESP_LOGI(kTag, "WEATHER_PARSE_OK provider=yandex city=%s temp=%.1f code=%u days=%u sunrise=%d uv=%d bytes=%u",
             location.name.c_str(), parsed.current.temperature, parsed.current.weather_code, details.day_count,
             details.sunrise_minute, details.has_uv ? 1 : 0, static_cast<unsigned>(body.size()));
    return true;
}

bool WeatherService::FetchMetNo(const WeatherLocation& location, WeatherData& parsed,
                                WeatherDetails* details, std::string& error) {
    // met.no rejects coordinates with more than four decimals and requires an
    // identifying User-Agent.
    char url[160];
    snprintf(url, sizeof(url),
             "https://api.met.no/weatherapi/locationforecast/2.0/compact?lat=%.4f&lon=%.4f",
             location.latitude, location.longitude);
    char user_agent[128];
    snprintf(user_agent, sizeof(user_agent),
             "ES3C-xiaozhi/%s github.com/ZerGint/flasher",
             esp_app_get_description()->version);
    // Device time is the server's local time; recover UTC for met.no and
    // split days on the same local midnight as the on-screen clock.
    const int64_t server_offset_s = static_cast<int64_t>(Ota::ServerTimezoneOffsetMinutes()) * 60;
    const int64_t now_utc = static_cast<int64_t>(time(nullptr)) - server_offset_s;
    const int64_t local_offset_s =
        server_offset_s + static_cast<int64_t>(TimeOffset::GetHours()) * 3600;
    // Keep the parser state out of internal RAM; TLS already needs it.
    void* parser_memory = heap_caps_malloc(sizeof(MetNoForecastParser), kWeatherTaskMemoryCaps);
    if (parser_memory == nullptr) parser_memory = malloc(sizeof(MetNoForecastParser));
    if (parser_memory == nullptr) {
        error = "out_of_memory";
        return false;
    }
    struct ParserDeleter {
        void operator()(MetNoForecastParser* p) const {
            p->~MetNoForecastParser();
            free(p);
        }
    };
    std::unique_ptr<MetNoForecastParser, ParserDeleter> parser(
        new (parser_memory) MetNoForecastParser(now_utc, local_offset_s));
    ESP_LOGI(kTag, "WEATHER_HTTP_START provider=met_no city=%s lat=%.4f lon=%.4f",
             location.name.c_str(), location.latitude, location.longitude);
    const int64_t start_us = esp_timer_get_time();
    if (!StreamHttp("forecast_met_no", url, user_agent, kMaxMetNoBytes,
                    [&parser](const char* data, size_t size) { parser->Feed(data, size); }, error)) {
        return false;
    }
    if (parser->syntax_overflow() || !parser->Finish(parsed, details)) {
        error = "invalid_weather_response";
        ESP_LOGW(kTag, "WEATHER_PARSE_FAILED provider=met_no entries=%d overflow=%d",
                 parser->entries(), parser->syntax_overflow() ? 1 : 0);
        return false;
    }
    // Its symbols name day and night only when the sky is not overcast.
    parsed.current.is_day = sun::IsUp(now_utc, location.latitude, location.longitude);
    if (details && !sun::RiseAndSet(now_utc, local_offset_s, location.latitude, location.longitude,
                                    &details->sunrise_minute, &details->sunset_minute)) {
        details->sunrise_minute = details->sunset_minute = -1;
    }
    ESP_LOGI(kTag, "WEATHER_PARSE_OK provider=met_no city=%s temp=%.1f code=%u day=%d entries=%d elapsed_ms=%u",
             location.name.c_str(), parsed.current.temperature, parsed.current.weather_code,
             parsed.current.is_day ? 1 : 0, parser->entries(), static_cast<unsigned>((esp_timer_get_time() - start_us) / 1000));
    return true;
}

bool WeatherService::FetchOpenMeteo(const WeatherLocation& location, uint8_t forecast_days,
                                    WeatherData& parsed, WeatherDetails* details, std::string& error) {
    forecast_days = std::max<uint8_t>(
        1, std::min<uint8_t>(forecast_days, details ? WeatherDetails::kMaxDays : 3));
    // The detailed page's fields ride on the same request; one-off forecasts skip them.
    const char* extra_current = details ? ",pressure_msl,wind_gusts_10m,cloud_cover" : "";
    const char* extra_daily = details ? ",sunrise,sunset,uv_index_max" : "";
    char url[768];
    snprintf(url, sizeof(url),
             "https://api.open-meteo.com/v1/forecast?latitude=%.6f&longitude=%.6f&"
             "current=temperature_2m,apparent_temperature,relative_humidity_2m,precipitation,weather_code,"
             "wind_speed_10m,wind_direction_10m,is_day%s&daily=temperature_2m_min,temperature_2m_max,weather_code,"
             "precipitation_probability_max,precipitation_sum%s&forecast_days=%u&timezone=auto&wind_speed_unit=ms",
             location.latitude, location.longitude, extra_current, extra_daily,
             static_cast<unsigned>(forecast_days));
    ESP_LOGI(kTag, "WEATHER_HTTP_START city=%s lat=%.5f lon=%.5f days=%u", location.name.c_str(),
             location.latitude, location.longitude, static_cast<unsigned>(forecast_days));
    std::string body;
    if (!ReadHttpJson("forecast", url, body, error)) return false;
    const int64_t parse_start_us = esp_timer_get_time();
    ESP_LOGI(kTag, "WEATHER_JSON_PARSE_START op=forecast bytes=%u",
             static_cast<unsigned>(body.size()));
    std::unique_ptr<cJSON, decltype(&cJSON_Delete)> json(
        cJSON_ParseWithLength(body.data(), body.size()), &cJSON_Delete);
    const bool parse_ok = json && ParseOpenMeteoResponse(json.get(), forecast_days, parsed, details);
    ESP_LOGI(kTag, "WEATHER_JSON_PARSE_DONE op=forecast ok=%d elapsed_ms=%u", parse_ok ? 1 : 0,
             static_cast<unsigned>((esp_timer_get_time() - parse_start_us) / 1000));
    if (!parse_ok) {
        error = "invalid_weather_response";
        return false;
    }
    ESP_LOGI(kTag, "WEATHER_PARSE_OK provider=open_meteo city=%s temp=%.1f code=%u",
             location.name.c_str(), parsed.current.temperature, parsed.current.weather_code);
    return true;
}

// Geocoder that answered last; tried first on the next search. Kept in RAM
// only: the search runs on the PSRAM-stack weather worker, which must not
// touch NVS.
static std::atomic<int> g_preferred_geocoder{0};  // 0 Open-Meteo, 1 Nominatim

bool WeatherService::FetchGeocoding(const std::string& query, const std::string& country,
                                    const std::string& region,
                                    std::vector<WeatherCityCandidate>& results, std::string& error) {
    if (query.size() < 2 || query.size() > 80) {
        error = "invalid_query";
        return false;
    }
    const int first = g_preferred_geocoder.load();
    std::string first_error;
    for (int i = 0; i < 2; ++i) {
        const int geocoder = i == 0 ? first : 1 - first;
        std::string attempt_error;
        std::vector<WeatherCityCandidate> attempt;
        const bool ok = geocoder == 0
                            ? FetchGeocodingOpenMeteo(query, country, region, attempt, attempt_error)
                            : FetchGeocodingNominatim(query, country, region, attempt, attempt_error);
        if (ok) {
            if (geocoder != first) {
                ESP_LOGW(kTag, "WEATHER_GEOCODER_SWITCH to=%s after=%s",
                         geocoder == 1 ? "nominatim" : "open_meteo", first_error.c_str());
            }
            g_preferred_geocoder.store(geocoder);
            results = std::move(attempt);
            return true;
        }
        if (i == 0) first_error = attempt_error;
        ESP_LOGW(kTag, "WEATHER_GEOCODER_FAILED geocoder=%s error=%s",
                 geocoder == 1 ? "nominatim" : "open_meteo", attempt_error.c_str());
    }
    error = "geocoding_unavailable";
    portENTER_CRITICAL(&lock_);
    geocoding_unavailable_ms_ = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    geocoding_unavailable_ = true;
    portEXIT_CRITICAL(&lock_);
    return false;
}

bool WeatherService::FetchGeocodingNominatim(const std::string& query, const std::string& country,
                                             const std::string& region,
                                             std::vector<WeatherCityCandidate>& results,
                                             std::string& error) {
    std::string q = query;
    if (!region.empty()) q += ", " + region;
    else if (!country.empty() && country.size() != 2) q += ", " + country;
    std::string url = "https://nominatim.openstreetmap.org/search?format=jsonv2&addressdetails=1&limit=5"
                      "&featureType=settlement&q=" + UrlEncode(q) +
                      "&accept-language=" + UrlEncode(LanguageForQuery(query));
    if (country.size() == 2) url += "&countrycodes=" + UrlEncode(country);
    char user_agent[128];
    snprintf(user_agent, sizeof(user_agent),
             "ES3C-xiaozhi/%s github.com/ZerGint/flasher",
             esp_app_get_description()->version);
    std::string body;
    if (!ReadHttpJson("geocoding_nominatim", url, body, error, user_agent)) return false;
    std::unique_ptr<cJSON, decltype(&cJSON_Delete)> json(
        cJSON_ParseWithLength(body.data(), body.size()), &cJSON_Delete);
    if (!json || !cJSON_IsArray(json.get())) {
        error = "invalid_geocoding_response";
        return false;
    }
    auto text = [](cJSON* object, const char* key) {
        auto value = object ? cJSON_GetObjectItemCaseSensitive(object, key) : nullptr;
        return cJSON_IsString(value) ? std::string(value->valuestring) : std::string();
    };
    const int count = std::min(cJSON_GetArraySize(json.get()), static_cast<int>(kMaxSearchResults));
    for (int i = 0; i < count; ++i) {
        cJSON* item = cJSON_GetArrayItem(json.get(), i);
        double osm_id = 0;
        const std::string lat_text = text(item, "lat");
        const std::string lon_text = text(item, "lon");
        if (!JsonNumber(item, "osm_id", osm_id) || lat_text.empty() || lon_text.empty()) continue;
        char* end = nullptr;
        const double latitude = strtod(lat_text.c_str(), &end);
        if (end == lat_text.c_str()) continue;
        const double longitude = strtod(lon_text.c_str(), &end);
        if (end == lon_text.c_str() || latitude < -90 || latitude > 90 || longitude < -180 ||
            longitude > 180) {
            continue;
        }
        cJSON* address = cJSON_GetObjectItemCaseSensitive(item, "address");
        WeatherCityCandidate candidate;
        const std::string osm_type = text(item, "osm_type");
        char id_buffer[40];
        snprintf(id_buffer, sizeof(id_buffer), "osm:%c%lld",
                 osm_type.empty() ? 'X' : static_cast<char>(toupper(osm_type[0])),
                 static_cast<long long>(osm_id));
        candidate.candidate_id = id_buffer;
        candidate.name = text(item, "name");
        if (candidate.name.empty()) candidate.name = text(address, "city");
        if (candidate.name.empty()) candidate.name = text(address, "town");
        if (candidate.name.empty()) candidate.name = text(address, "village");
        if (candidate.name.empty()) continue;
        candidate.country = text(address, "country");
        candidate.country_code = text(address, "country_code");
        for (auto& c : candidate.country_code) c = static_cast<char>(toupper(c));
        candidate.region = text(address, "state");
        candidate.latitude = latitude;
        candidate.longitude = longitude;
        results.push_back(std::move(candidate));
    }
    ESP_LOGI(kTag, "WEATHER_GEOCODING_OK geocoder=nominatim results=%u",
             static_cast<unsigned>(results.size()));
    return true;
}

bool WeatherService::FetchGeocodingOpenMeteo(const std::string& query, const std::string& country,
                                             const std::string& region,
                                             std::vector<WeatherCityCandidate>& results,
                                             std::string& error) {
    std::string name = query;
    if (!region.empty()) name += ", " + region;
    else if (!country.empty() && country.size() != 2) name += ", " + country;
    std::string url = "https://geocoding-api.open-meteo.com/v1/search?name=" + UrlEncode(name) +
                      "&count=5&language=" + UrlEncode(LanguageForQuery(query)) + "&format=json";
    if (country.size() == 2) url += "&countryCode=" + UrlEncode(country);
    std::string body;
    if (!ReadHttpJson("geocoding", url, body, error)) return false;
    const int64_t parse_start_us = esp_timer_get_time();
    ESP_LOGI(kTag, "WEATHER_JSON_PARSE_START op=geocoding bytes=%u",
             static_cast<unsigned>(body.size()));
    std::unique_ptr<cJSON, decltype(&cJSON_Delete)> json(
        cJSON_ParseWithLength(body.data(), body.size()), &cJSON_Delete);
    auto array = json ? cJSON_GetObjectItemCaseSensitive(json.get(), "results") : nullptr;
    if (!json || (array != nullptr && !cJSON_IsArray(array))) {
        error = "invalid_geocoding_response";
        ESP_LOGI(kTag, "WEATHER_JSON_PARSE_DONE op=geocoding ok=0 elapsed_ms=%u",
                 static_cast<unsigned>((esp_timer_get_time() - parse_start_us) / 1000));
        return false;
    }
    ESP_LOGI(kTag, "WEATHER_JSON_PARSE_DONE op=geocoding ok=1 elapsed_ms=%u",
             static_cast<unsigned>((esp_timer_get_time() - parse_start_us) / 1000));
    if (array == nullptr) return true;
    const int count = std::min(cJSON_GetArraySize(array), static_cast<int>(kMaxSearchResults));
    for (int i = 0; i < count; ++i) {
        auto item = cJSON_GetArrayItem(array, i);
        double id = 0, latitude = 0, longitude = 0;
        auto name_item = cJSON_GetObjectItemCaseSensitive(item, "name");
        if (!cJSON_IsString(name_item) || !JsonNumber(item, "id", id) ||
            !JsonNumber(item, "latitude", latitude) || !JsonNumber(item, "longitude", longitude) ||
            latitude < -90 || latitude > 90 || longitude < -180 || longitude > 180) {
            continue;
        }
        WeatherCityCandidate candidate;
        char id_buffer[32];
        snprintf(id_buffer, sizeof(id_buffer), "om:%lld", static_cast<long long>(id));
        candidate.candidate_id = id_buffer;
        candidate.name = name_item->valuestring;
        auto copy_string = [&item](const char* key) {
            auto value = cJSON_GetObjectItemCaseSensitive(item, key);
            return cJSON_IsString(value) ? std::string(value->valuestring) : std::string();
        };
        candidate.country = copy_string("country");
        candidate.country_code = copy_string("country_code");
        candidate.region = copy_string("admin1");
        candidate.timezone = copy_string("timezone");
        candidate.latitude = latitude;
        candidate.longitude = longitude;
        results.push_back(std::move(candidate));
    }
    return true;
}

void WeatherService::SearchCitiesAsync(const std::string& query, const std::string& country,
                                       const std::string& region,
                                       std::function<void(const std::string&)> callback) {
    auto request = std::make_shared<Request>();
    request->kind = Request::Kind::Search;
    request->query = query;
    request->country = country;
    request->region = region;
    request->callback = std::move(callback);
    if (!Enqueue(request)) {
        if (request->callback) request->callback(JsonError("weather_worker_unavailable"));
    }
}

void WeatherService::RunSearch(const std::shared_ptr<Request>& request) {
    std::vector<WeatherCityCandidate> candidates;
    std::string error;
    bool ok = false;
    portENTER_CRITICAL(&lock_);
    const bool network_connected = network_connected_;
    portEXIT_CRITICAL(&lock_);
    if (network_connected && IsTimeValid()) ok = FetchGeocoding(request->query, request->country, request->region, candidates, error);
    else error = network_connected ? "time_not_synced" : "network_unavailable";

    if (ok) {
        std::lock_guard<std::mutex> lock(location_mutex_);
        recent_candidates_ = candidates;
        candidate_updated_ms_ = static_cast<uint32_t>(esp_timer_get_time() / 1000);
        candidate_generation_ = (candidate_generation_ + 1) % kCandidateGenerationLimit;
    } else {
        std::lock_guard<std::mutex> lock(location_mutex_);
        recent_candidates_.clear();
        candidate_updated_ms_ = static_cast<uint32_t>(esp_timer_get_time() / 1000);
        candidate_generation_ = (candidate_generation_ + 1) % kCandidateGenerationLimit;
    }
    cJSON* result = cJSON_CreateObject();
    cJSON_AddBoolToObject(result, "ok", ok);
    cJSON_AddStringToObject(result, "query", request->query.c_str());
    cJSON_AddNumberToObject(result, "count", static_cast<double>(candidates.size()));
    {
        std::lock_guard<std::mutex> lock(location_mutex_);
        cJSON_AddNumberToObject(result, "search_generation", static_cast<double>(candidate_generation_));
    }
    if (!ok) cJSON_AddStringToObject(result, "error", error.c_str());
    if (!ok && error == "geocoding_unavailable") {
        cJSON_AddStringToObject(
            result, "hint",
            "City search services are unreachable. If you reliably know this city's coordinates, "
            "call action manual_city with query (city name), latitude and longitude as decimal "
            "strings, then use the returned candidate_id with get_weather or set_city.");
    }
    cJSON* array = cJSON_AddArrayToObject(result, "candidates");
    for (const auto& candidate : candidates) {
        cJSON* item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "candidate_id", candidate.candidate_id.c_str());
        cJSON_AddStringToObject(item, "name", candidate.name.c_str());
        cJSON_AddStringToObject(item, "country", candidate.country.c_str());
        cJSON_AddStringToObject(item, "country_code", candidate.country_code.c_str());
        cJSON_AddStringToObject(item, "region", candidate.region.c_str());
        cJSON_AddStringToObject(item, "timezone", candidate.timezone.c_str());
        cJSON_AddNumberToObject(item, "latitude", candidate.latitude);
        cJSON_AddNumberToObject(item, "longitude", candidate.longitude);
        cJSON_AddItemToArray(array, item);
    }
    if (request->callback) request->callback(JsonText(result));
}

bool WeatherService::AddManualCandidate(const std::string& name, const std::string& latitude_text,
                                        const std::string& longitude_text,
                                        WeatherCityCandidate& candidate, std::string& error) {
    const uint32_t now = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    bool allowed = false;
    portENTER_CRITICAL(&lock_);
    allowed = geocoding_unavailable_ && now - geocoding_unavailable_ms_ <= kCandidateLifetimeMs;
    portEXIT_CRITICAL(&lock_);
    if (!allowed) {
        error = "search_city_first";
        return false;
    }
    if (name.empty() || name.size() > 80) {
        error = "invalid_query";
        return false;
    }
    char* end = nullptr;
    const double latitude = strtod(latitude_text.c_str(), &end);
    const bool lat_ok = end != latitude_text.c_str() && *end == '\0';
    const double longitude = strtod(longitude_text.c_str(), &end);
    const bool lon_ok = end != longitude_text.c_str() && *end == '\0';
    if (!lat_ok || !lon_ok || !std::isfinite(latitude) || !std::isfinite(longitude) ||
        latitude < -90 || latitude > 90 || longitude < -180 || longitude > 180 ||
        (latitude == 0 && longitude == 0)) {
        error = "invalid_coordinates";
        return false;
    }
    char id_buffer[48];
    snprintf(id_buffer, sizeof(id_buffer), "ai:%.4f,%.4f", latitude, longitude);
    candidate = WeatherCityCandidate{};
    candidate.candidate_id = id_buffer;
    candidate.name = name;
    candidate.latitude = latitude;
    candidate.longitude = longitude;
    {
        std::lock_guard<std::mutex> lock(location_mutex_);
        recent_candidates_.clear();
        recent_candidates_.push_back(candidate);
        candidate_updated_ms_ = now;
        candidate_generation_ = (candidate_generation_ + 1) % kCandidateGenerationLimit;
    }
    ESP_LOGW(kTag, "WEATHER_MANUAL_CITY name=%s lat=%.4f lon=%.4f", name.c_str(), latitude, longitude);
    return true;
}

bool WeatherService::ResolveCandidate(const std::string& candidate_id, WeatherLocation& location,
                                      std::string& error) const {
    if (candidate_id.empty()) {
        location = GetLocation();
        return true;
    }
    const uint32_t now = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    std::lock_guard<std::mutex> lock(location_mutex_);
    if (now - candidate_updated_ms_ > kCandidateLifetimeMs) {
        error = "candidate_expired";
        return false;
    }
    for (const auto& candidate : recent_candidates_) {
        if (candidate.candidate_id != candidate_id) continue;
        location.latitude = candidate.latitude;
        location.longitude = candidate.longitude;
        location.name = candidate.name;
        location.country = candidate.country;
        location.country_code = candidate.country_code;
        location.region = candidate.region;
        location.timezone = candidate.timezone;
        location.provider_id = candidate.candidate_id;
        return true;
    }
    error = "candidate_not_found";
    return false;
}

void WeatherService::GetWeatherAsync(const std::string& candidate_id, uint8_t forecast_days,
                                     std::function<void(const std::string&)> callback) {
    auto request = std::make_shared<Request>();
    request->kind = Request::Kind::OneOffWeather;
    request->candidate_id = candidate_id;
    request->forecast_days = std::max<uint8_t>(1, std::min<uint8_t>(forecast_days, 3));
    request->callback = std::move(callback);
    if (!Enqueue(request)) {
        if (request->callback) request->callback(JsonError("weather_worker_unavailable"));
    }
}

void WeatherService::RunOneOffWeather(const std::shared_ptr<Request>& request) {
    WeatherLocation location;
    std::string error;
    if (!ResolveCandidate(request->candidate_id, location, error)) {
        if (request->callback) request->callback(JsonError(error.c_str()));
        return;
    }
    const WeatherData cached = GetSnapshot();
    const auto persistent_location = GetLocation();
    const time_t now = time(nullptr);
    // Yandex data are renewed hourly: answer with what the screen shows.
    const time_t cache_ttl = cached.provider == static_cast<int8_t>(WeatherProvider::Yandex)
                                 ? static_cast<time_t>(kYandexIntervalSeconds)
                                 : kMcpCacheTtlSeconds;
    const bool cache_location_matches =
        std::abs(location.latitude - persistent_location.latitude) < 0.000001 &&
        std::abs(location.longitude - persistent_location.longitude) < 0.000001;
    if (request->candidate_id.empty() && cached.valid && !cached.stale &&
        cached.last_successful_update > 0 && now >= cached.last_successful_update &&
        now - cached.last_successful_update <= cache_ttl && cache_location_matches) {
        cJSON* result = cJSON_CreateObject();
        cJSON_AddBoolToObject(result, "ok", true);
        cJSON_AddBoolToObject(result, "stale", false);
        AddWeatherJson(result, location, cached, request->forecast_days);
        ESP_LOGI(kTag, "WEATHER_MCP_CACHE_HIT lat=%.5f lon=%.5f days=%u age_sec=%u",
                 location.latitude, location.longitude,
                 static_cast<unsigned>(request->forecast_days),
                 static_cast<unsigned>(now - cached.last_successful_update));
        if (request->callback) request->callback(JsonText(result));
        return;
    }
    portENTER_CRITICAL(&lock_);
    const bool network_connected = network_connected_;
    portEXIT_CRITICAL(&lock_);
    if (!network_connected) {
        if (request->callback) request->callback(JsonError("network_unavailable"));
        return;
    }
    if (!IsTimeValid()) {
        if (request->callback) request->callback(JsonError("time_not_synced"));
        return;
    }
    WeatherData data{};
    if (!FetchWeather(location, request->forecast_days, data, nullptr, error)) {
        if (request->callback) request->callback(JsonError(error.c_str()));
        return;
    }
    data.valid = true;
    data.last_successful_update = time(nullptr);
    cJSON* result = cJSON_CreateObject();
    cJSON_AddBoolToObject(result, "ok", true);
    cJSON_AddBoolToObject(result, "stale", false);
    AddWeatherJson(result, location, data, request->forecast_days);
    if (request->callback) request->callback(JsonText(result));
}

WeatherLocation WeatherService::GetLocation() const {
    std::lock_guard<std::mutex> lock(location_mutex_);
    return location_.name.empty() ? kFnkWeatherLocation : location_;
}

void WeatherService::SetLocationChangedCallback(std::function<void()> callback) {
    std::lock_guard<std::mutex> lock(location_mutex_);
    location_changed_callback_ = std::move(callback);
}

bool WeatherService::SetLocationByCandidate(const std::string& candidate_id, std::string& error) {
    WeatherLocation location;
    if (!ResolveCandidate(candidate_id, location, error)) return false;
    std::function<void()> callback;
    {
        std::lock_guard<std::mutex> lock(location_mutex_);
        const bool same = location_.provider_id == location.provider_id &&
                          std::abs(location_.latitude - location.latitude) < 0.000001 &&
                          std::abs(location_.longitude - location.longitude) < 0.000001;
        if (same) return true;
    }
    if (!SaveLocation(location, error)) return false;
    {
        std::lock_guard<std::mutex> lock(location_mutex_);
        location_ = location;
        ++location_revision_;
        callback = location_changed_callback_;
    }
    portENTER_CRITICAL(&lock_);
    pending_refresh_ = true;
    data_.valid = false;
    data_.stale = false;
    data_.last_request_failed = false;
    ++data_.generation;
    details_.valid = false;
    portEXIT_CRITICAL(&lock_);
    ESP_LOGI(kTag, "WEATHER_LOCATION_CHANGED city=%s country=%s lat=%.5f lon=%.5f",
             location.name.c_str(), location.country.c_str(), location.latitude, location.longitude);
    if (callback) callback();
    return true;
}

bool WeatherService::LoadLocation() {
    WeatherLocation loaded = kFnkWeatherLocation;
    Settings settings(kSettingsNamespace);
    if (settings.IsOpen()) {
        const std::string latitude = settings.GetString("latitude", "");
        const std::string longitude = settings.GetString("longitude", "");
        char* end = nullptr;
        const double parsed_lat = latitude.empty() ? loaded.latitude : strtod(latitude.c_str(), &end);
        const bool lat_ok = !latitude.empty() && end != latitude.c_str() && *end == '\0' && parsed_lat >= -90 && parsed_lat <= 90;
        end = nullptr;
        const double parsed_lon = longitude.empty() ? loaded.longitude : strtod(longitude.c_str(), &end);
        const bool lon_ok = !longitude.empty() && end != longitude.c_str() && *end == '\0' && parsed_lon >= -180 && parsed_lon <= 180;
        if (lat_ok && lon_ok) {
            loaded.latitude = parsed_lat;
            loaded.longitude = parsed_lon;
            loaded.name = settings.GetString("name", loaded.name);
            loaded.country = settings.GetString("country", loaded.country);
            loaded.country_code = settings.GetString("country_code", loaded.country_code);
            loaded.region = settings.GetString("region", loaded.region);
            loaded.timezone = settings.GetString("timezone", loaded.timezone);
            loaded.provider_id = settings.GetString("provider_id", loaded.provider_id);
        } else if (!latitude.empty() || !longitude.empty()) {
            ESP_LOGW(kTag, "WEATHER_LOCATION_INVALID_NVS using_default=1");
        }
    }
    std::lock_guard<std::mutex> lock(location_mutex_);
    location_ = std::move(loaded);
    return true;
}

bool WeatherService::SaveLocation(const WeatherLocation& location, std::string& error) {
    char latitude[32], longitude[32];
    snprintf(latitude, sizeof(latitude), "%.8f", location.latitude);
    snprintf(longitude, sizeof(longitude), "%.8f", location.longitude);
    Settings settings(kSettingsNamespace, true);
    if (!settings.IsOpen()) {
        error = "nvs_open_failed";
        return false;
    }
    const bool written = settings.TrySetString("latitude", latitude) && settings.TrySetString("longitude", longitude) &&
                         settings.TrySetString("name", location.name) && settings.TrySetString("country", location.country) &&
                         settings.TrySetString("country_code", location.country_code) && settings.TrySetString("region", location.region) &&
                         settings.TrySetString("timezone", location.timezone) && settings.TrySetString("provider_id", location.provider_id);
    if (!written || !settings.Commit()) {
        settings.DiscardChanges();
        error = "nvs_save_failed";
        ESP_LOGE(kTag, "WEATHER_LOCATION_SAVE_FAILED reason=%s", error.c_str());
        return false;
    }
    return true;
}

bool WeatherService::LoadCache() {
    std::unique_ptr<FILE, decltype(&fclose)> file(fopen(kCachePath, "rb"), &fclose);
    if (!file) return false;
    WeatherCacheRecord record{};
    const bool complete = fread(&record, 1, sizeof(record), file.get()) == sizeof(record) && fgetc(file.get()) == EOF;
    const uint32_t expected_checksum = CacheChecksum(&record, offsetof(WeatherCacheRecord, checksum));
    if (!complete || record.magic != kCacheMagic || record.version != kCacheVersion || record.size != sizeof(record) ||
        record.checksum != expected_checksum || record.updated_at < kMinimumValidTime || !std::isfinite(record.temperature) ||
        !std::isfinite(record.wind_speed)) {
        ESP_LOGW(kTag, "WEATHER_CACHE_INVALID");
        return false;
    }
    const auto location = GetLocation();
    if (std::abs(record.latitude - location.latitude) > 0.0001 ||
        std::abs(record.longitude - location.longitude) > 0.0001) {
        ESP_LOGI(kTag, "WEATHER_CACHE_IGNORED reason=other_city");
        return false;
    }
    WeatherDetails cached_details{};
    memcpy(&cached_details, record.details, sizeof(cached_details));
    cached_details.day_count = std::min<uint8_t>(cached_details.day_count, WeatherDetails::kMaxDays);
    WeatherData cached{};
    if (cached_details.valid) cached.day_count = std::min<uint8_t>(cached_details.day_count, 3);
    cached.provider = record.provider;
    cached.current.temperature = record.temperature;
    cached.current.apparent_temperature = record.apparent_temperature;
    cached.current.wind_speed = record.wind_speed;
    cached.current.wind_direction = record.wind_direction;
    cached.current.weather_code = record.weather_code;
    cached.current.humidity = record.humidity;
    cached.current.is_day = record.is_day != 0;
    cached.current.has_apparent_temperature = record.has_apparent_temperature != 0;
    cached.current.has_humidity = record.has_humidity != 0;
    cached.current.has_precipitation = record.has_precipitation != 0;
    cached.current.precipitation_mm = record.precipitation_mm;
    for (size_t i = 0; i < 3; ++i) {
        cached.days[i].temp_min = record.days[i].temp_min;
        cached.days[i].temp_max = record.days[i].temp_max;
        cached.days[i].weather_code = record.days[i].weather_code;
        cached.days[i].precipitation_probability = record.days[i].precipitation_probability;
        cached.days[i].has_precipitation = record.days[i].has_precipitation != 0;
        cached.days[i].precipitation_mm = record.days[i].precipitation_mm;
    }
    cached.last_successful_update = static_cast<time_t>(record.updated_at);
    cached.generation = 1;
    cached.valid = true;
    cached.stale = true;
    portENTER_CRITICAL(&lock_);
    data_ = cached;
    details_ = cached_details;
    portEXIT_CRITICAL(&lock_);
    ESP_LOGI(kTag, "WEATHER_CACHE_LOADED timestamp=%lld bytes=%u", static_cast<long long>(cached.last_successful_update),
             static_cast<unsigned>(sizeof(record)));
    return true;
}

bool WeatherService::SaveCache(const WeatherData& data, const WeatherDetails& details,
                               const WeatherLocation& location) const {
    WeatherCacheRecord record{};
    record.magic = kCacheMagic;
    record.version = kCacheVersion;
    record.size = sizeof(record);
    record.updated_at = static_cast<int64_t>(data.last_successful_update);
    record.temperature = data.current.temperature;
    record.apparent_temperature = data.current.apparent_temperature;
    record.wind_speed = data.current.wind_speed;
    record.wind_direction = data.current.wind_direction;
    record.weather_code = data.current.weather_code;
    record.humidity = data.current.humidity;
    record.is_day = data.current.is_day ? 1 : 0;
    record.has_apparent_temperature = data.current.has_apparent_temperature ? 1 : 0;
    record.has_humidity = data.current.has_humidity ? 1 : 0;
    record.has_precipitation = data.current.has_precipitation ? 1 : 0;
    record.precipitation_mm = data.current.precipitation_mm;
    for (size_t i = 0; i < 3; ++i) {
        record.days[i] = {data.days[i].temp_min, data.days[i].temp_max, data.days[i].weather_code,
                          data.days[i].precipitation_probability,
                          static_cast<uint8_t>(data.days[i].has_precipitation ? 1 : 0),
                          data.days[i].precipitation_mm};
    }
    record.latitude = location.latitude;
    record.longitude = location.longitude;
    record.provider = data.provider;
    memcpy(record.details, &details, sizeof(details));
    record.checksum = CacheChecksum(&record, offsetof(WeatherCacheRecord, checksum));
    unlink(kCacheTmpPath);
    std::unique_ptr<FILE, decltype(&fclose)> file(fopen(kCacheTmpPath, "wb"), &fclose);
    if (!file || fwrite(&record, 1, sizeof(record), file.get()) != sizeof(record) || fflush(file.get()) != 0) {
        ESP_LOGW(kTag, "WEATHER_CACHE_SAVE_FAILED");
        unlink(kCacheTmpPath);
        return false;
    }
    file.reset();
    if ((unlink(kCachePath) != 0 && errno != ENOENT) || rename(kCacheTmpPath, kCachePath) != 0) {
        ESP_LOGW(kTag, "WEATHER_CACHE_SAVE_FAILED");
        unlink(kCacheTmpPath);
        return false;
    }
    ESP_LOGI(kTag, "WEATHER_CACHE_SAVED bytes=%u", static_cast<unsigned>(sizeof(record)));
    return true;
}

bool WeatherService::IsRequestActive() const {
    portENTER_CRITICAL(&lock_);
    const bool active = data_.request_active;
    portEXIT_CRITICAL(&lock_);
    return active;
}

WeatherData WeatherService::GetSnapshot() const {
    const time_t wall_now = time(nullptr);
    portENTER_CRITICAL(&lock_);
    WeatherData copy = data_;
    if (copy.valid && !HoldYandexData(wall_now) && static_cast<uint32_t>(esp_timer_get_time() / 1000) - last_attempt_ms_ >= kUpdateIntervalMs) copy.stale = true;
    portEXIT_CRITICAL(&lock_);
    return copy;
}

WeatherDetails WeatherService::GetDetails() const {
    portENTER_CRITICAL(&lock_);
    WeatherDetails copy = details_;
    portEXIT_CRITICAL(&lock_);
    return copy;
}

WeatherIcon WeatherService::IconForCode(int code) {
    if (code == 1000) return WeatherIcon::Clear;
    if (code == 1003) return WeatherIcon::PartlyCloudy;
    if (code == 1006 || code == 1009) return WeatherIcon::Cloudy;
    if (code == 1030 || code == 1135 || code == 1147) return WeatherIcon::Fog;
    if (code == 1087 || code >= 1273) return WeatherIcon::Storm;
    if (code == 1066 || code == 1069 || code == 1072 || code == 1114 || code == 1117 ||
        (code >= 1204 && code <= 1237) || (code >= 1255 && code <= 1264)) return WeatherIcon::Snow;
    return WeatherIcon::Rain;
}

const char* WeatherService::DescriptionForCode(int code, bool is_day) {
    switch (IconForCode(code)) {
        case WeatherIcon::Clear: return is_day ? Lang::Strings::UI_SUNNY : Lang::Strings::UI_CLEAR;
        case WeatherIcon::PartlyCloudy: return Lang::Strings::UI_PARTLY_CLOUDY;
        case WeatherIcon::Cloudy: return Lang::Strings::UI_CLOUDY;
        case WeatherIcon::Fog: return Lang::Strings::UI_FOG;
        case WeatherIcon::Rain: return Lang::Strings::UI_RAIN;
        case WeatherIcon::Storm: return Lang::Strings::UI_THUNDERSTORM;
        case WeatherIcon::Snow: return Lang::Strings::UI_SNOW;
    }
    return Lang::Strings::UI_WEATHER;
}

void WeatherService::FormatWindDirection(uint16_t degrees, char* output, size_t output_size) {
    static constexpr const char* kDirections[] = {Lang::Strings::UI_WIND_N, Lang::Strings::UI_WIND_NE, Lang::Strings::UI_WIND_E, Lang::Strings::UI_WIND_SE, Lang::Strings::UI_WIND_S, Lang::Strings::UI_WIND_SW, Lang::Strings::UI_WIND_W, Lang::Strings::UI_WIND_NW};
    snprintf(output, output_size, "%s", kDirections[((degrees + 22) / 45) % 8]);
}

void WeatherService::FormatDate(time_t value, char* output, size_t output_size) {
    struct tm local{};
    TimeOffset::ToLocalTime(value, &local);
    strftime(output, output_size, "%d.%m.%Y", &local);
}
