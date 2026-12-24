// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef SD_MUSIC_PLAYER_H
#define SD_MUSIC_PLAYER_H

#include <algorithm>
#include <functional>
#include <string>
#include <string_view>
#include <vector>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <memory>
#include <new>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// Playlist containers can grow while the UI rescans the SD card. Keep their
// backing arrays out of scarce internal RAM. The allocator falls back to the
// regular heap on targets without PSRAM so the player remains portable.
template <typename T> class MusicPsramAllocator {
public:
    using value_type = T;

    MusicPsramAllocator() noexcept = default;
    template <typename U> MusicPsramAllocator(const MusicPsramAllocator<U>&) noexcept {}

    T* allocate(std::size_t count) {
        if (count > (static_cast<std::size_t>(-1) / sizeof(T)))
            throw std::bad_alloc();
        void* ptr = heap_caps_malloc(count * sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (ptr == nullptr)
            ptr = heap_caps_malloc(count * sizeof(T), MALLOC_CAP_8BIT);
        if (ptr == nullptr)
            throw std::bad_alloc();
        return static_cast<T*>(ptr);
    }

    void deallocate(T* ptr, std::size_t) noexcept { heap_caps_free(ptr); }

    template <typename U> struct rebind { using other = MusicPsramAllocator<U>; };
};

template <typename T, typename U>
bool operator==(const MusicPsramAllocator<T>&, const MusicPsramAllocator<U>&) noexcept {
    return true;
}

template <typename T, typename U>
bool operator!=(const MusicPsramAllocator<T>&, const MusicPsramAllocator<U>&) noexcept {
    return false;
}

class SdMusicPlayer {
public:
    // Track paths live entirely in PSRAM (the characters too): thousands of
    // ~100-byte names would otherwise fill the internal heap, where small
    // allocations go first.
    using TrackPath = std::basic_string<char, std::char_traits<char>, MusicPsramAllocator<char>>;
    using TrackList = std::vector<TrackPath, MusicPsramAllocator<TrackPath>>;
    static std::string ToStd(const TrackPath& path) { return std::string(path.data(), path.size()); }
    using ShuffleOrder = std::vector<int, MusicPsramAllocator<int>>;
    enum class PlaylistSource { Normal, Generated };
    static SdMusicPlayer& GetInstance() {
        static SdMusicPlayer instance;
        return instance;
    }

    // Every track of /sdcard/music and the folders in it, and the playlists
    // (.m3u) of /sdcard/music/playlists.
    void ScanPlaylist();
    void ScanGeneratedPlaylist();
    // Lists of the SD tab: "" is every track, otherwise the name of a playlist.
    bool HasPlaylists() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return !lists_.empty();
    }
    std::string GetListName() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return list_name_;
    }
    // All tracks -> each playlist -> all tracks again (-1: backwards).
    void StepList(int direction);
    void EnsurePlaylist(PlaylistSource source);
    void MarkPlaylistDirty(PlaylistSource source);
    // The browsed playlist without copying it: its size, one track (empty
    // when out of range), a page of tracks, or a walk under the lock (the
    // callback must not call back into the player; return false to stop).
    size_t GetPlaylistSize() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return playlist_.size();
    }
    std::string GetPlaylistTrack(int index) const {
        std::lock_guard<std::mutex> lock(mutex_);
        return index >= 0 && index < static_cast<int>(playlist_.size()) ? ToStd(playlist_[index]) : std::string();
    }
    std::vector<std::string> GetPlaylistPage(int first, int count) const {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<std::string> page;
        for (int i = std::max(0, first); i < first + count && i < static_cast<int>(playlist_.size()); ++i)
            page.push_back(ToStd(playlist_[i]));
        return page;
    }
    void ForEachTrack(const std::function<bool(int index, std::string_view path)>& visit) const {
        std::lock_guard<std::mutex> lock(mutex_);
        for (size_t i = 0; i < playlist_.size(); ++i)
            if (!visit(static_cast<int>(i), std::string_view(playlist_[i].data(), playlist_[i].size()))) break;
    }
    PlaylistSource GetPlaylistSource() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return playlist_source_;
    }
    bool IsGeneratedPlaylist() const { return GetPlaylistSource() == PlaylistSource::Generated; }
    int FindTrack(const std::string& query, bool& ambiguous) const;
    int GetCurrentTrackIndex() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return current_index_;
    }
    void SetSelectedTrackIndex(int index);
    int GetSelectedTrackIndex() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return selected_index_;
    }
    void SetShuffleEnabled(bool enabled);
    bool IsShuffleEnabled() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return shuffle_enabled_;
    }
    void SetRepeatEnabled(bool enabled) {
        std::lock_guard<std::mutex> lock(mutex_);
        repeat_enabled_ = enabled;
    }
    void ToggleRepeat() {
        std::lock_guard<std::mutex> lock(mutex_);
        repeat_enabled_ = !repeat_enabled_;
    }
    bool IsRepeatEnabled() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return repeat_enabled_;
    }
    int NavigateNext();
    int NavigatePrev();
    std::string GetCurrentTrackName() const;
    // Full path of the track that is playing or paused, empty when stopped.
    // Independent of the browsed playlist (Music / GEN tabs).
    std::string GetActiveTrackPath() const;
    // Length and decoded position of the active track, 0 when unknown.
    uint32_t GetDurationMs() const { return duration_ms_.load(std::memory_order_relaxed); }
    uint32_t GetPositionMs() const { return position_ms_.load(std::memory_order_relaxed); }
    // MP3 tracks with a known length can seek (Xing/VBRI table or CBR).
    bool CanSeek() const { return is_playing_ && seekable_.load(std::memory_order_relaxed); }
    // Asks the player task to continue at `position_ms`. Returns at once.
    bool SeekToMs(uint32_t position_ms);

    bool IsPlaying() const { return is_playing_ && !is_paused_; }
    bool IsPaused() const { return is_playing_ && is_paused_; }
    bool IsGeneratedPlayback() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return is_playing_ && playback_source_ == PlaylistSource::Generated;
    }

    void Play(int index);
    void TogglePlayPause();
    // Suspend PCM production for a voice interaction without closing the
    // current file or resetting the decoder position. The call waits until
    // the player task reaches a safe point between decode/output operations.
    bool PauseForVoice(std::chrono::milliseconds timeout = std::chrono::milliseconds(750));
    // Manual pause uses the same safe PCM gate, but marks the player paused so
    // the normal Play action is required to resume it.
    bool PauseForUser(std::chrono::milliseconds timeout = std::chrono::milliseconds(750));
    void ResumeFromVoice();
    void ResumeFromUser();
    void Next();
    void Prev();
    void Stop();
    bool DeleteTrack(int index, std::string& error);

private:
    SdMusicPlayer();
    ~SdMusicPlayer();

    void PlayerLoop();
    static void TaskFunction(void* param);
    void ScanDirectory(const char* directory, PlaylistSource source, bool include_lossless);
    void ActivatePlaylistLocked(const TrackList& tracks, PlaylistSource source);
    struct NamedList {
        std::string name;
        TrackList tracks;
    };
    // The tracks of the chosen list (every track when none is chosen).
    const TrackList& SelectedTracksLocked() const;

    TrackList playlist_;
    TrackList normal_playlist_cache_;
    TrackList generated_playlist_cache_;
    std::vector<NamedList> lists_;
    std::string list_name_;
    bool list_name_loaded_ = false;
    PlaylistSource playlist_source_ = PlaylistSource::Normal;
    bool normal_playlist_loaded_ = false;
    bool generated_playlist_loaded_ = false;
    bool normal_playlist_dirty_ = true;
    bool generated_playlist_dirty_ = true;
    int current_index_ = 0;
    int selected_index_ = -1;
    bool shuffle_enabled_ = false;
    bool repeat_enabled_ = false;
    ShuffleOrder shuffle_order_;
    int shuffle_position_ = -1;
    // The visible playlist can change when the user switches tabs. Keep the
    // playlist that owns the active playback separate so the current source
    // continues until the user explicitly starts another track.
    TrackList playback_playlist_;
    int playback_index_ = 0;
    std::string active_track_path_;
    PlaylistSource playback_source_ = PlaylistSource::Normal;
    bool stop_after_current_track_ = false;
    std::atomic<bool> is_playing_{false};
    std::atomic<bool> is_paused_{false};
    std::atomic<bool> voice_pause_requested_{false};
    bool voice_pause_acknowledged_ = false;
    std::atomic<bool> stop_requested_{false};
    std::atomic<bool> skip_requested_{false};
    std::atomic<uint32_t> duration_ms_{0};
    std::atomic<uint32_t> position_ms_{0};
    std::atomic<bool> seekable_{false};
    std::atomic<uint32_t> pending_seek_ms_{UINT32_MAX};

    TaskHandle_t task_handle_ = nullptr;
    // The task waits until Play has published task_handle_ before entering
    // PlayerLoop. This closes the xTaskCreate output-parameter race.
    std::atomic<bool> task_start_pending_{false};
    mutable std::mutex lifecycle_mutex_;
    std::condition_variable lifecycle_cv_;
    mutable std::mutex voice_pause_mutex_;
    std::condition_variable voice_pause_cv_;
    mutable std::mutex mutex_;
};

#endif // SD_MUSIC_PLAYER_H
