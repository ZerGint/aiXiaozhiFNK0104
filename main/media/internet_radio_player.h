// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef INTERNET_RADIO_PLAYER_H
#define INTERNET_RADIO_PLAYER_H

#include <atomic>
#include <functional>
#include <mutex>
#include <string>

#include <freertos/FreeRTOS.h>
#include <freertos/event_groups.h>
#include <freertos/task.h>

struct RadioStationInfo {
    std::string stationuuid;
    std::string name;
    std::string url_resolved;
    std::string codec;
    uint32_t bitrate{0};
    std::string country;
    std::string countrycode;
    std::string state;
    std::string language;
    std::string tags;
    // Single-file online track (music.play_online): no catalog entry, ends at
    // end of file and resumes with an HTTP Range request after a pause.
    bool online_track{false};
    std::string artist;
    uint32_t duration_ms{0};
    uint64_t resume_bytes{0};
    uint32_t resume_ms{0};
    std::string cover_url;  // online track: cover picture (WebP), may be empty
};

// Streams an MP3/AAC station directly into AudioService. The player deliberately
// owns no playlist; RadioBrowser supplies station URLs to MediaPlayer.
class InternetRadioPlayer {
public:
    static InternetRadioPlayer& GetInstance();

    bool Play(const RadioStationInfo& station, std::string& err_msg,
              std::function<void()> on_startup_ready = {},
              std::function<void()> on_startup_failed = {}, bool emit_failure_bip = true);
    bool Play(const RadioStationInfo& station);
    bool Play(const std::string& url, const std::string& title, std::string& err_msg);
    bool Play(const std::string& url, const std::string& title = {});
    void TogglePlayPause();
    void Stop();
    bool IsPlaying() const { return playing_ && !paused_; }
    bool IsPaused() const { return playing_ && paused_; }
    bool IsActive() const { return playing_ || task_handle_.load() != nullptr; }
    std::string GetTitle() const;
    std::string GetUrl() const;
    RadioStationInfo GetCurrentStation() const;
    // Heard position of an online track (decoded minus still buffered audio).
    uint32_t GetPositionMs() const;
    void RecordUnderrun() { underrun_count_++; }
    uint32_t GetReconnectCount() const { return reconnect_count_.load(); }
    uint32_t GetDecoderErrorCount() const { return decoder_error_count_.load(); }
    uint32_t GetUnderrunCount() const { return underrun_count_.load(); }

private:
    struct AttemptContext {
        InternetRadioPlayer* player;
        uint64_t generation;
        std::function<void()> on_startup_ready;
        std::function<void()> on_startup_failed;
        bool emit_failure_bip;
        bool startup_ready_notified = false;
        bool track_ended = false;  // an online track was played to the end of its file
    };
    InternetRadioPlayer();
    ~InternetRadioPlayer();
    InternetRadioPlayer(const InternetRadioPlayer&) = delete;
    InternetRadioPlayer& operator=(const InternetRadioPlayer&) = delete;

    static void TaskFunction(void* arg);
    void StreamLoop(AttemptContext* attempt);

    RadioStationInfo current_station_;
    std::string url_;
    std::string title_;
    mutable std::mutex mutex_;
    std::mutex play_mutex_;
    std::atomic<bool> playing_{false};
    std::atomic<bool> paused_{false};
    std::atomic<bool> stop_requested_{false};
    std::atomic<bool> reconnect_requested_{false};
    std::atomic<uint32_t> reconnect_count_{0};
    std::atomic<uint32_t> decoder_error_count_{0};
    std::atomic<uint32_t> underrun_count_{0};
    std::atomic<TaskHandle_t> task_handle_{nullptr};
    mutable std::mutex lifecycle_mutex_;
    EventGroupHandle_t startup_event_group_ = nullptr;
    std::atomic<bool> initial_ready_{false};
    std::atomic<bool> cleanup_complete_{true};
    // Set when a stream that was already playing exhausts its reconnect budget.
    // TaskFunction consumes this flag to emit one terminal radio error signal.
    std::atomic<bool> reconnect_exhausted_{false};
    std::atomic<uint64_t> active_generation_{0};
    std::atomic<uint64_t> completed_generation_{0};
    std::string startup_err_msg_;
    std::function<void()> on_startup_ready_;
    std::function<void()> on_startup_failed_;
    bool emit_failure_bip_ = true;
    bool startup_ready_notified_ = false;
    std::atomic<uint64_t> generation_{0};
    // Online track accounting: decoded audio handed to the output and file
    // bytes read so far (both include the resume offset).
    std::atomic<uint64_t> pcm_pushed_us_{0};
    std::atomic<uint64_t> bytes_received_{0};
    // Resume point taken in Stop(), before the buffered audio is discarded.
    bool resume_snapshot_valid_ = false;
    uint64_t resume_snapshot_bytes_ = 0;
    uint32_t resume_snapshot_ms_ = 0;
    void ComputeResumeLocked(uint64_t& bytes, uint32_t& ms) const;
};

#endif
