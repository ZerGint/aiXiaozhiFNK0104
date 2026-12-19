// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#pragma once

#include <atomic>
#include <cstdint>
#include <ctime>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

enum class WeatherIcon : uint8_t { Clear, PartlyCloudy, Cloudy, Fog, Rain, Storm, Snow };

struct WeatherLocation {
    double latitude = 0.0;
    double longitude = 0.0;
    std::string name;
    std::string country;
    std::string country_code;
    std::string region;
    std::string timezone;
    std::string provider_id;
};

struct WeatherCityCandidate {
    std::string candidate_id;
    std::string name;
    std::string country;
    std::string country_code;
    std::string region;
    std::string timezone;
    double latitude = 0.0;
    double longitude = 0.0;
};

struct WeatherCurrent {
    float temperature = 0.0f;
    float apparent_temperature = 0.0f;
    float wind_speed = 0.0f;
    uint16_t wind_direction = 0;
    uint16_t weather_code = 0;
    uint8_t humidity = 0;
    float precipitation_mm = 0.0f;
    bool has_apparent_temperature = false;
    bool has_humidity = false;
    bool has_precipitation = false;
    bool is_day = false;
};

struct WeatherDay {
    float temp_min = 0.0f;
    float temp_max = 0.0f;
    uint16_t weather_code = 0;
    uint8_t precipitation_probability = 0;
    float precipitation_mm = 0.0f;
    bool has_precipitation = false;
};

struct WeatherData {
    WeatherCurrent current{};
    WeatherDay days[3]{};
    uint8_t day_count = 3;  // filled days; the free Yandex tariff gives two
    time_t last_successful_update = 0;
    uint32_t generation = 0;
    bool valid = false;
    bool stale = false;
    bool request_active = false;
    bool refresh_deferred = false;
    bool last_request_failed = false;
    int8_t provider = -1;  // source of these data: 0 Open-Meteo, 1 MET Norway, 2 Yandex, -1 unknown
};

// Extra data for the detailed weather page. Kept out of WeatherData so the
// snapshot the widget copies every 250 ms stays small; filled by the same
// periodic request and read only while the page is open. Cached on the SD card
// with WeatherData: raise kCacheVersion when this layout changes.
struct WeatherDetails {
    static constexpr int kMaxDays = 7;
    WeatherDay days[kMaxDays]{};
    uint8_t day_count = 0;
    float pressure_hpa = 0.0f;
    float wind_gusts = 0.0f;
    float uv_index_max = 0.0f;
    uint8_t cloud_cover = 0;
    int16_t sunrise_minute = -1;  // minutes after local midnight at the location
    int16_t sunset_minute = -1;
    bool has_pressure = false;
    bool has_gusts = false;
    bool has_cloud_cover = false;
    bool has_uv = false;
    bool valid = false;
};

class WeatherService {
public:
    static constexpr uint32_t kUpdateIntervalMs = 30U * 60U * 1000U;
    // The Yandex request quota is small: at most one request an hour, counted
    // over reboots, Wi-Fi reconnects and manual refreshes.
    static constexpr int64_t kYandexIntervalSeconds = 60 * 60;
    static constexpr size_t kMaxYandexKeyLength = 128;
    static constexpr uint32_t kCandidateLifetimeMs = 10U * 60U * 1000U;

    static WeatherService& GetInstance();
    void Initialize();
    void SetNetworkConnected(bool connected);
    void SetApplicationIdle(bool idle);
    void SetAudioReady(bool ready);
    void Tick();
    bool Refresh(const char* reason);
    WeatherData GetSnapshot() const;
    // Detailed page data from the last successful refresh (valid=false until
    // the first refresh after boot or a city change).
    WeatherDetails GetDetails() const;
    // True while a widget refresh HTTP request is in flight.
    bool IsRequestActive() const;
    WeatherLocation GetLocation() const;
    // The weather source chosen in Settings: 0 Open-Meteo, 1 MET Norway,
    // 2 Yandex. It stays chosen; when it fails, one refresh may come from
    // another one (never from Yandex: it needs the user's key).
    int GetSelectedProvider() const;
    void SelectProvider(int provider);  // any task; stores it and refreshes
    // Yandex Weather access key, entered in the web portal. Call from a task
    // with an internal-RAM stack (NVS). An empty key removes it.
    bool SetYandexKey(const std::string& key);
    bool HasYandexKey() const;
    // Result of the last Yandex request since boot: 0 none yet, an HTTP status,
    // -1 no connection, -2 unexpected answer.
    int GetYandexStatus() const;
    void SetLocationChangedCallback(std::function<void()> callback);

    // These methods enqueue work on the single long-lived weather worker.
    void SearchCitiesAsync(const std::string& query, const std::string& country,
                           const std::string& region,
                           std::function<void(const std::string&)> callback);
    void GetWeatherAsync(const std::string& candidate_id, uint8_t forecast_days,
                         std::function<void(const std::string&)> callback);
    bool SetLocationByCandidate(const std::string& candidate_id, std::string& error);

    void RegisterMcpTools();

    static WeatherIcon IconForCode(int code);
    // is_day=false turns "clear" into night wording ("Ясно" instead of "Солнечно").
    static const char* DescriptionForCode(int code, bool is_day = true);
    static void FormatWindDirection(uint16_t degrees, char* output, size_t output_size);
    static void FormatDate(time_t value, char* output, size_t output_size);

private:
    WeatherService() = default;
    struct Request;

    static void WeatherWorkerTask(void* arg);
    void WorkerLoop();
    bool Enqueue(std::shared_ptr<Request> request);
    bool PopRequest(std::shared_ptr<Request>& request);
    void RunRefresh();
    void RunSearch(const std::shared_ptr<Request>& request);
    void RunOneOffWeather(const std::shared_ptr<Request>& request);
    // Tries the chosen provider first, then the others. Data of different
    // providers are never mixed.
    // details may be null (one-off forecasts do not need them and never spend
    // the Yandex quota).
    bool FetchOpenMeteo(const WeatherLocation& location, uint8_t forecast_days,
                        WeatherData& parsed, WeatherDetails* details, std::string& error);
    bool FetchMetNo(const WeatherLocation& location, WeatherData& parsed, WeatherDetails* details,
                    std::string& error);
    bool FetchYandex(const WeatherLocation& location, WeatherData& parsed, WeatherDetails& details,
                     std::string& error);
    // Yandex is chosen and its data are less than an hour old: nothing to do.
    // Call under lock_.
    bool HoldYandexData(time_t now) const;
    bool FetchWeather(const WeatherLocation& location, uint8_t forecast_days,
                      WeatherData& parsed, WeatherDetails* details, std::string& error);
    bool FetchGeocodingOpenMeteo(const std::string& query, const std::string& country,
                                 const std::string& region, std::vector<WeatherCityCandidate>& results,
                                 std::string& error);
    bool FetchGeocodingNominatim(const std::string& query, const std::string& country,
                                 const std::string& region, std::vector<WeatherCityCandidate>& results,
                                 std::string& error);
    // Assistant-supplied coordinates; accepted only shortly after every
    // geocoder failed (search_city returned geocoding_unavailable).
    bool AddManualCandidate(const std::string& name, const std::string& latitude_text,
                            const std::string& longitude_text, WeatherCityCandidate& candidate,
                            std::string& error);
    bool FetchGeocoding(const std::string& query, const std::string& country,
                        const std::string& region, std::vector<WeatherCityCandidate>& results,
                        std::string& error);
    bool LoadCache();
    bool SaveCache(const WeatherData& data, const WeatherDetails& details, const WeatherLocation& location) const;
    bool LoadLocation();
    bool SaveLocation(const WeatherLocation& location, std::string& error);
    bool ResolveCandidate(const std::string& candidate_id, WeatherLocation& location,
                          std::string& error) const;
    void CompletePersistentRefresh(const WeatherData& parsed, const WeatherDetails& details,
                                   const char* failure, const std::string& source_location_id);

    mutable portMUX_TYPE lock_ = portMUX_INITIALIZER_UNLOCKED;
    WeatherData data_{};
    WeatherDetails details_{};
    bool initialized_ = false;
    bool network_connected_ = false;
    bool application_idle_ = false;
    bool audio_ready_ = false;
    bool pending_refresh_ = false;
    bool time_wait_logged_ = false;
    uint32_t last_attempt_ms_ = 0;

    mutable std::mutex request_mutex_;
    std::vector<std::shared_ptr<Request>> requests_;
    std::atomic<uint32_t> next_request_id_{0};
    TaskHandle_t worker_task_ = nullptr;
    bool worker_start_failed_ = false;

    mutable std::mutex location_mutex_;
    WeatherLocation location_;
    std::vector<WeatherCityCandidate> recent_candidates_;
    uint32_t candidate_generation_ = 0;
    uint32_t candidate_updated_ms_ = 0;
    uint32_t geocoding_unavailable_ms_ = 0;
    bool geocoding_unavailable_ = false;
    uint32_t location_revision_ = 0;
    std::function<void()> location_changed_callback_;
};

extern const WeatherLocation kFnkWeatherLocation;
