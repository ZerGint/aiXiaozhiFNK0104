// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "media_resume.h"

#include <esp_log.h>
#include <wifi_manager.h>

#include "application.h"
#include "device_state.h"
#include "media/internet_radio_player.h"
#include "media/media_player.h"
#include "media/sd_music_player.h"
#include "settings.h"
#include "weather/weather_service.h"

#define TAG "MediaResume"

namespace {
constexpr char kNamespace[] = "media_resume";
constexpr int64_t kIdleSettleUs = 3 * 1000000LL;     // idle this long before restoring
constexpr int64_t kWeatherWaitUs = 60 * 1000000LL;   // restore anyway after this much idle
constexpr int kStableTicks = 2;                       // a state must hold 2 s before it is saved
}  // namespace

bool MediaResume::State::operator==(const State& other) const {
    return kind == other.kind && uuid == other.uuid && name == other.name && url == other.url &&
           path == other.path && generated == other.generated && shuffle == other.shuffle &&
           repeat == other.repeat;
}

MediaResume& MediaResume::GetInstance() {
    static MediaResume instance;
    return instance;
}

void MediaResume::Start() {
    if (timer_ != nullptr) return;
    Load();
    weather_generation_at_start_ = WeatherService::GetInstance().GetSnapshot().generation;
    esp_timer_create_args_t args = {};
    args.callback = [](void*) {
        // The state is read and NVS written on the main task.
        Application::GetInstance().Schedule([]() { MediaResume::GetInstance().Tick(); });
    };
    args.name = "media_resume";
    if (esp_timer_create(&args, &timer_) == ESP_OK) esp_timer_start_periodic(timer_, 1000000);
    ESP_LOGI(TAG, "MEDIA_RESUME start enabled=%d saved_kind=%d", enabled_.load() ? 1 : 0,
             static_cast<int>(saved_.kind));
}

void MediaResume::SetEnabled(bool enabled) {
    enabled_.store(enabled);
    Application::GetInstance().Schedule([enabled]() {
        Settings settings(kNamespace, true);
        settings.SetBool("enabled", enabled);
    });
}

void MediaResume::Load() {
    Settings settings(kNamespace, false);
    enabled_.store(settings.GetBool("enabled", false));
    saved_.kind = static_cast<Kind>(settings.GetInt("kind", 0));
    if (saved_.kind != Kind::kRadio && saved_.kind != Kind::kMusic) saved_.kind = Kind::kNone;
    saved_.uuid = settings.GetString("uuid");
    saved_.name = settings.GetString("name");
    saved_.url = settings.GetString("url");
    saved_.path = settings.GetString("path");
    saved_.generated = settings.GetBool("gen", false);
    saved_.shuffle = settings.GetBool("shuf", false);
    saved_.repeat = settings.GetBool("rep", false);
}

void MediaResume::Save(const State& state) {
    Settings settings(kNamespace, true);
    settings.SetInt("kind", static_cast<int32_t>(state.kind));
    settings.SetString("uuid", state.uuid);
    settings.SetString("name", state.name);
    settings.SetString("url", state.url);
    settings.SetString("path", state.path);
    settings.SetBool("gen", state.generated);
    settings.SetBool("shuf", state.shuffle);
    settings.SetBool("rep", state.repeat);
    ESP_LOGI(TAG, "MEDIA_RESUME saved kind=%d %s", static_cast<int>(state.kind),
             state.kind == Kind::kRadio ? state.name.c_str() : state.path.c_str());
}

bool MediaResume::Observe(State& state) const {
    state = State();
    auto& media = MediaPlayer::GetInstance();
    auto& radio = InternetRadioPlayer::GetInstance();
    auto& sd = SdMusicPlayer::GetInstance();
    if (media.IsPausedForVoice()) return false;  // a conversation: keep what played
    if (radio.IsPlaying()) {
        const auto station = radio.GetCurrentStation();
        if (station.online_track) return true;  // a song online is not remembered
        state.kind = Kind::kRadio;
        state.uuid = station.stationuuid;
        state.name = station.name;
        state.url = station.url_resolved;
        return true;
    }
    if (radio.IsActive() && !radio.IsPaused()) return false;  // connecting or buffering
    if (sd.IsPlaying()) {
        state.kind = Kind::kMusic;
        state.path = sd.GetActiveTrackPath();
        state.generated = sd.IsGeneratedPlayback();
        state.shuffle = sd.IsShuffleEnabled();
        state.repeat = sd.IsRepeatEnabled();
        return !state.path.empty();
    }
    return true;  // paused or stopped by the user, or nothing started
}

void MediaResume::Tick() {
    const int64_t now = esp_timer_get_time();
    if (!restore_done_) {
        if (Application::GetInstance().GetDeviceState() != kDeviceStateIdle) {
            idle_since_us_ = 0;
            return;
        }
        if (idle_since_us_ == 0) idle_since_us_ = now;
        State current;
        Observe(current);
        if (current.kind != Kind::kNone) {
            restore_done_ = true;  // the user already started something
        } else if (!enabled_.load() || saved_.kind == Kind::kNone) {
            restore_done_ = true;
        } else {
            const auto weather = WeatherService::GetInstance().GetSnapshot();
            const bool weather_done = weather.generation != weather_generation_at_start_ ||
                                      (weather.last_request_failed && !weather.request_active);
            if (now - idle_since_us_ < kIdleSettleUs) return;
            if (!weather_done && now - idle_since_us_ < kWeatherWaitUs) return;
            restore_done_ = true;
            Restore(saved_);
        }
        return;
    }

    State state;
    if (!Observe(state)) return;
    if (state.kind != Kind::kNone) seen_playback_ = true;
    // "Nothing" only after something played this boot: a station that fails
    // to connect after a restart must not erase what to restore next time.
    if (state.kind == Kind::kNone && !seen_playback_) return;
    if (state == candidate_) {
        ++candidate_ticks_;
    } else {
        candidate_ = state;
        candidate_ticks_ = 1;
    }
    if (candidate_ticks_ >= kStableTicks && !(state == saved_)) {
        Save(state);
        saved_ = state;
    }
}

void MediaResume::Restore(const State& state) {
    if (state.kind == Kind::kRadio) {
        if (!WifiManager::GetInstance().IsConnected()) {
            ESP_LOGW(TAG, "MEDIA_RESUME radio skipped: no network");
            return;
        }
        ESP_LOGI(TAG, "MEDIA_RESUME radio %s", state.name.c_str());
        if (!state.uuid.empty() && MediaPlayer::GetInstance().PlayRadioByUuid(state.uuid, state.name)) return;
        if (!state.url.empty()) {
            RadioStationInfo station;
            station.stationuuid = state.uuid;
            station.name = state.name;
            station.url_resolved = state.url;
            MediaPlayer::GetInstance().PlayRadio(station);
        }
        return;
    }
    if (state.kind != Kind::kMusic) return;
    ESP_LOGI(TAG, "MEDIA_RESUME music %s shuffle=%d repeat=%d", state.path.c_str(), state.shuffle ? 1 : 0,
             state.repeat ? 1 : 0);
    // The list scan reads the SD card: on the media task, not the main loop.
    MediaPlayer::GetInstance().RunOnMediaTask([state]() {
        auto& media = MediaPlayer::GetInstance();
        auto& sd = SdMusicPlayer::GetInstance();
        std::string error;
        if (!(state.generated ? media.PrepareGeneratedPlaylist(error) : media.PrepareSdPlaylist(error))) {
            ESP_LOGW(TAG, "MEDIA_RESUME list not ready: %s", error.c_str());
            return;
        }
        int index = -1;
        sd.ForEachTrack([&](int i, std::string_view path) {
            if (path != state.path) return true;
            index = i;
            return false;
        });
        if (index < 0) {
            ESP_LOGW(TAG, "MEDIA_RESUME file gone: %s", state.path.c_str());
            // Nothing to restore any more.
            Application::GetInstance().Schedule([]() {
                auto& resume = MediaResume::GetInstance();
                resume.saved_ = State();
                resume.Save(resume.saved_);
            });
            return;
        }
        // The shuffle order starts from the selected track.
        sd.SetSelectedTrackIndex(index);
        sd.SetShuffleEnabled(state.shuffle);
        sd.SetRepeatEnabled(state.repeat);
        media.PlaySd(index);
    });
}
