// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef MEDIA_RESUME_H
#define MEDIA_RESUME_H

#include <atomic>
#include <cstdint>
#include <string>

#include <esp_timer.h>

// "Play at start" (Settings > Sound). Remembers what the media player plays
// - a radio station, or a local file (SD or generated) with shuffle/repeat -
// and "nothing" after a user pause or stop. A song online is not remembered.
// After a power cycle, once the device is idle and the first weather refresh
// is done (60 s at most), the same station or file is started again from the
// beginning, without leaving the main screen.
//
// Watches the players once a second (no hooks in the controls); the state is
// written to NVS (namespace "media_resume") on the main task, only when it
// changes. A voice pause keeps the state.
class MediaResume {
public:
    static MediaResume& GetInstance();

    // Call once, after the media and weather services exist.
    void Start();
    bool IsEnabled() const { return enabled_.load(); }
    void SetEnabled(bool enabled);

private:
    enum class Kind : int32_t { kNone = 0, kRadio = 1, kMusic = 2 };
    struct State {
        Kind kind = Kind::kNone;
        std::string uuid;  // radio
        std::string name;
        std::string url;
        std::string path;  // music
        bool generated = false;
        bool shuffle = false;
        bool repeat = false;
        bool operator==(const State& other) const;
    };

    MediaResume() = default;
    void Tick();  // main task
    // The player state now; false when it is in between (voice pause, a
    // station connecting) and the remembered state must stay.
    bool Observe(State& state) const;
    void Restore(const State& state);
    void Load();
    void Save(const State& state);

    std::atomic<bool> enabled_{false};
    esp_timer_handle_t timer_ = nullptr;
    State saved_;
    State candidate_;
    int candidate_ticks_ = 0;
    bool restore_done_ = false;
    bool seen_playback_ = false;  // "nothing" is written only after playback this boot
    int64_t idle_since_us_ = 0;
    uint32_t weather_generation_at_start_ = 0;
};

#endif  // MEDIA_RESUME_H
