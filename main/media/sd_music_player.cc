// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "sd_music_player.h"
#include "application.h"
#include "audio_codec.h"
#include "audio_manager.h"
#include "board.h"
#include "media/flac_file.h"
#include "media/media_audio_output.h"
#include "storage_manager.h"
#include "music/generated_music_storage.h"
#include "assets/lang_config.h"
#include "settings.h"

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_memory_utils.h>
#include <freertos/semphr.h>
#include <decoder/impl/esp_mp3_dec.h>
#include <simple_dec/esp_audio_simple_dec.h>
#include <simple_dec/esp_audio_simple_dec_default.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <unistd.h>
#include <dirent.h>
#include <strings.h>

#define TAG "SdMusicPlayer"

namespace {
constexpr char kGeneratedMusicIndex[] = "/sdcard/generated_music/library.dat";
constexpr char kGeneratedMusicIndexTmp[] = "/sdcard/generated_music/library.tmp";
constexpr size_t kMaxDecodedFrameBytes = 256 * 1024;
// FLAC frames are several times longer than MP3 ones: they go to the output
// in pieces of the MP3 frame size.
constexpr size_t kFlacPushFrames = 1152;

bool HasExtension(const char* name, size_t length, const char* ext) {
    const size_t ext_length = std::strlen(ext);
    return length > ext_length && strcasecmp(name + length - ext_length, ext) == 0;
}

constexpr char kMusicDir[] = "/sdcard/music";
constexpr char kListsDir[] = "/sdcard/music/playlists";
constexpr int kMaxLists = 32;
constexpr int kMaxDepth = 6;
constexpr char kListSettingsKey[] = "sd_list";

// The saved playlist name. NVS reads the flash with the cache off, which a
// task whose stack is in PSRAM must not do (an assert and a reboot): the MCP
// worker ("play music" by voice) asks the main task and waits. False if the
// main task did not answer in time.
bool ReadSavedListName(std::string& name) {
    int probe = 0;
    if (!esp_ptr_external_ram(&probe)) {
        name = Settings("music").GetString(kListSettingsKey);
        return true;
    }
    struct State {
        SemaphoreHandle_t done = xSemaphoreCreateBinary();
        std::string value;
        ~State() {
            if (done != nullptr) vSemaphoreDelete(done);
        }
    };
    auto state = std::make_shared<State>();
    if (state->done == nullptr) return false;
    Application::GetInstance().Schedule([state]() {
        state->value = Settings("music").GetString(kListSettingsKey);
        xSemaphoreGive(state->done);
    });
    if (xSemaphoreTake(state->done, pdMS_TO_TICKS(3000)) != pdTRUE) return false;
    name = state->value;
    return true;
}

bool IsTrackName(const char* name, size_t length) {
    return HasExtension(name, length, ".mp3") || HasExtension(name, length, ".wav") ||
           HasExtension(name, length, ".flac");
}

std::string AsciiLower(std::string_view text) {
    std::string lower(text);
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return lower;
}

// Every track of `root` and of the folders in it (not "playlists" at the top).
void CollectTracks(const std::string& root, SdMusicPlayer::TrackList& tracks) {
    std::vector<std::pair<std::string, int>> folders{{root, 0}};
    while (!folders.empty()) {
        auto [folder, depth] = std::move(folders.back());
        folders.pop_back();
        DIR* dir = opendir(folder.c_str());
        if (dir == nullptr) continue;
        while (const dirent* entry = readdir(dir)) {
            const char* name = entry->d_name;
            if (name[0] == '.' || std::strcmp(name, "System Volume Information") == 0) continue;
            const size_t length = std::strlen(name);
            if (entry->d_type == DT_DIR) {
                if (depth == 0 && strcasecmp(name, "playlists") == 0) continue;
                if (depth < kMaxDepth) folders.emplace_back(folder + "/" + name, depth + 1);
                continue;
            }
            if (!IsTrackName(name, length)) continue;
            SdMusicPlayer::TrackPath path;
            path.reserve(folder.size() + 1 + length);
            path.append(folder.data(), folder.size()).append("/").append(name, length);
            tracks.push_back(std::move(path));
        }
        closedir(dir);
    }
}

// The .m3u files of the playlists folder. An entry is matched to a track by
// its path from the music folder ("../rock/a.mp3", written by the web
// portal), then by the file name alone (lists made on a computer).
std::vector<std::pair<std::string, SdMusicPlayer::TrackList>> ReadPlaylists(const SdMusicPlayer::TrackList& catalog) {
    std::vector<std::pair<std::string, SdMusicPlayer::TrackList>> lists;
    std::vector<std::string> names;
    if (DIR* dir = opendir(kListsDir)) {
        while (const dirent* entry = readdir(dir)) {
            const size_t length = std::strlen(entry->d_name);
            if (entry->d_type != DT_DIR && entry->d_name[0] != '.' && HasExtension(entry->d_name, length, ".m3u"))
                names.emplace_back(entry->d_name, length - 4);
        }
        closedir(dir);
    }
    if (names.empty()) return lists;
    std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) {
        return strcasecmp(a.c_str(), b.c_str()) < 0;
    });
    if (names.size() > kMaxLists) names.resize(kMaxLists);

    const size_t prefix = sizeof(kMusicDir);  // "/sdcard/music/"
    std::vector<std::string> relative, file_names;
    relative.reserve(catalog.size());
    file_names.reserve(catalog.size());
    for (const auto& track : catalog) {
        std::string lower = AsciiLower(std::string_view(track.data(), track.size()));
        relative.push_back(lower.size() > prefix ? lower.substr(prefix) : lower);
        const size_t slash = lower.find_last_of('/');
        file_names.push_back(slash == std::string::npos ? lower : lower.substr(slash + 1));
    }

    std::string line(600, '\0');
    for (const auto& name : names) {
        FILE* file = std::fopen((std::string(kListsDir) + "/" + name + ".m3u").c_str(), "r");
        if (file == nullptr) continue;
        SdMusicPlayer::TrackList tracks;
        std::vector<int> used;
        while (std::fgets(line.data(), static_cast<int>(line.size()), file) != nullptr) {
            std::string entry(line.c_str());
            if (entry.compare(0, 3, "\xEF\xBB\xBF") == 0) entry.erase(0, 3);
            while (!entry.empty() && std::isspace(static_cast<unsigned char>(entry.back()))) entry.pop_back();
            size_t start = 0;
            while (start < entry.size() && std::isspace(static_cast<unsigned char>(entry[start]))) ++start;
            entry.erase(0, start);
            if (entry.empty() || entry[0] == '#') continue;
            std::replace(entry.begin(), entry.end(), '\\', '/');
            while (entry.compare(0, 3, "../") == 0) entry.erase(0, 3);
            std::string lower = AsciiLower(entry);
            if (lower.compare(0, prefix, std::string(kMusicDir) + "/") == 0) lower.erase(0, prefix);
            int found = -1;
            for (size_t i = 0; i < relative.size() && found < 0; ++i)
                if (relative[i] == lower) found = static_cast<int>(i);
            if (found < 0) {
                const size_t slash = lower.find_last_of('/');
                const std::string file_name = slash == std::string::npos ? lower : lower.substr(slash + 1);
                for (size_t i = 0; i < file_names.size() && found < 0; ++i)
                    if (file_names[i] == file_name) found = static_cast<int>(i);
            }
            if (found < 0 || std::find(used.begin(), used.end(), found) != used.end()) continue;
            used.push_back(found);
            tracks.push_back(catalog[found]);
        }
        std::fclose(file);
        if (!tracks.empty()) lists.emplace_back(name, std::move(tracks));
    }
    return lists;
}

// What the output path can play: up to 48 kHz, one or two channels.
bool FlacPlayable(const flac::Layout& f) {
    return f.sample_rate >= 8000 && f.sample_rate <= 48000 && f.channels <= 2 &&
           (f.bits == 16 || f.bits == 24) &&
           static_cast<size_t>(f.max_block) * f.channels * (f.bits / 8) <= kMaxDecodedFrameBytes;
}

// Packed little-endian 24-bit samples to 16 bits, in place.
size_t Pcm24To16(uint8_t* pcm, size_t bytes) {
    const size_t samples = bytes / 3;
    for (size_t i = 0; i < samples; ++i) {
        pcm[i * 2] = pcm[i * 3 + 1];
        pcm[i * 2 + 1] = pcm[i * 3 + 2];
    }
    return samples;
}

// Length and seek table of an MP3 file, from the first frame: the Xing/Info
// or VBRI header of a VBR file, else the CBR bitrate. No full-file scan.
struct Mp3Layout {
    uint32_t audio_start = 0;  // first frame (after the ID3v2 tag)
    uint32_t audio_bytes = 0;
    uint32_t duration_ms = 0;
    bool has_toc = false;
    uint8_t toc[100] = {};
};

uint32_t ReadBe32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

bool ProbeMp3(FILE* f, Mp3Layout& out) {
    static constexpr uint16_t kBitrate1[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
    static constexpr uint16_t kBitrate2[16] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};
    static constexpr uint32_t kRate[3][3] = {{44100, 48000, 32000}, {22050, 24000, 16000}, {11025, 12000, 8000}};
    if (std::fseek(f, 0, SEEK_END) != 0) return false;
    const long file_size = std::ftell(f);
    if (file_size <= 0) return false;
    // The player task stack is small: the probe buffer lives in PSRAM.
    constexpr size_t kProbeBytes = 2048;
    std::unique_ptr<uint8_t, decltype(&heap_caps_free)> holder(
        static_cast<uint8_t*>(heap_caps_malloc(kProbeBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)), &heap_caps_free);
    if (!holder) return false;
    uint8_t* const buf = holder.get();
    uint32_t start = 0;
    if (std::fseek(f, 0, SEEK_SET) == 0 && std::fread(buf, 1, 10, f) == 10 && std::memcmp(buf, "ID3", 3) == 0) {
        start = 10 + ((buf[6] & 0x7f) << 21 | (buf[7] & 0x7f) << 14 | (buf[8] & 0x7f) << 7 | (buf[9] & 0x7f));
        if (buf[5] & 0x10) start += 10;  // footer
    }
    if (std::fseek(f, static_cast<long>(start), SEEK_SET) != 0) return false;
    const size_t got = std::fread(buf, 1, kProbeBytes, f);
    uint32_t end = static_cast<uint32_t>(file_size);
    uint8_t tag[3];
    if (file_size > 128 && std::fseek(f, -128, SEEK_END) == 0 && std::fread(tag, 1, 3, f) == 3 &&
        std::memcmp(tag, "TAG", 3) == 0)
        end -= 128;
    std::fseek(f, 0, SEEK_SET);
    for (size_t i = 0; i + 4 <= got; ++i) {
        const uint8_t* h = buf + i;
        if (h[0] != 0xFF || (h[1] & 0xE0) != 0xE0) continue;
        const int version = (h[1] >> 3) & 3;  // 3 MPEG1, 2 MPEG2, 0 MPEG2.5
        const int layer = (h[1] >> 1) & 3;    // 1 = Layer III
        const int bitrate_index = h[2] >> 4;
        const int rate_index = (h[2] >> 2) & 3;
        if (version == 1 || layer != 1 || bitrate_index == 0 || bitrate_index == 15 || rate_index == 3) continue;
        const bool mpeg1 = version == 3;
        const uint32_t rate = kRate[mpeg1 ? 0 : version == 2 ? 1 : 2][rate_index];
        const uint32_t kbps = (mpeg1 ? kBitrate1 : kBitrate2)[bitrate_index];
        const uint32_t samples_per_frame = mpeg1 ? 1152 : 576;
        const bool mono = (h[3] >> 6) == 3;
        out.audio_start = start + static_cast<uint32_t>(i);
        out.audio_bytes = end > out.audio_start ? end - out.audio_start : 0;
        uint32_t frames = 0;
        const size_t xing = i + 4 + (mpeg1 ? (mono ? 17 : 32) : (mono ? 9 : 17));
        if (xing + 8 <= got && (std::memcmp(buf + xing, "Xing", 4) == 0 || std::memcmp(buf + xing, "Info", 4) == 0)) {
            const uint32_t flags = ReadBe32(buf + xing + 4);
            size_t pos = xing + 8;
            if ((flags & 1) && pos + 4 <= got) { frames = ReadBe32(buf + pos); pos += 4; }
            if ((flags & 2) && pos + 4 <= got) {
                const uint32_t bytes = ReadBe32(buf + pos);
                if (bytes > 0 && bytes <= out.audio_bytes) out.audio_bytes = bytes;
                pos += 4;
            }
            if ((flags & 4) && pos + 100 <= got) {
                std::memcpy(out.toc, buf + pos, 100);
                out.has_toc = true;
            }
        } else if (i + 4 + 32 + 18 <= got && std::memcmp(buf + i + 36, "VBRI", 4) == 0) {
            const uint32_t bytes = ReadBe32(buf + i + 36 + 10);
            if (bytes > 0 && bytes <= out.audio_bytes) out.audio_bytes = bytes;
            frames = ReadBe32(buf + i + 36 + 14);
        }
        if (frames > 0) {
            out.duration_ms = static_cast<uint32_t>(static_cast<uint64_t>(frames) * samples_per_frame * 1000 / rate);
        } else {
            out.duration_ms = static_cast<uint32_t>(static_cast<uint64_t>(out.audio_bytes) * 8 / kbps);
        }
        return out.duration_ms > 0;
    }
    return false;
}

// Byte offset of `ms` in the file: the Xing table when there is one, else
// proportional (exact for CBR).
uint32_t Mp3SeekOffset(const Mp3Layout& layout, uint32_t ms) {
    const float percent = std::clamp(100.0f * ms / layout.duration_ms, 0.0f, 99.9f);
    float fraction = percent / 100.0f;
    if (layout.has_toc) {
        const int index = static_cast<int>(percent);
        const float a = layout.toc[index];
        const float b = index < 99 ? layout.toc[index + 1] : 256.0f;
        fraction = (a + (b - a) * (percent - index)) / 256.0f;
    }
    return layout.audio_start + static_cast<uint32_t>(fraction * layout.audio_bytes);
}
void CheckMusicHeap(const char* checkpoint) {
    const bool ok = heap_caps_check_integrity_all(true);
    ESP_LOGW(TAG, "HEAP_CHECK %s: %s", checkpoint, ok ? "PASS" : "FAIL");
}

void LogMusicRuntime(const char* checkpoint) {
    CheckMusicHeap(checkpoint);
    ESP_LOGW(TAG, "MUSIC_CHECKPOINT %s task=%s internal_free=%u internal_largest=%u stack_hwm=%u",
             checkpoint, pcTaskGetName(nullptr),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
             static_cast<unsigned>(
                 heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
             static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
}
}  // namespace

bool SdMusicPlayer::DeleteTrack(int index, std::string& error) {
    error.clear();
    std::string path;
    PlaylistSource source;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (index < 0 || index >= static_cast<int>(playlist_.size())) { error = "track_not_found"; return false; }
        path = ToStd(playlist_[index]); source = playlist_source_;
        if (is_playing_ && active_track_path_ == path) { error = "track_is_playing"; return false; }
    }
    if (unlink(path.c_str()) != 0) { error = "track_delete_failed"; return false; }
    MarkPlaylistDirty(source);
    if (source == PlaylistSource::Generated) {
        std::vector<GeneratedMusicRecord> records;
        if (!GeneratedMusicStorage::Load(kGeneratedMusicIndex, records, error)) return false;
        const std::string filename = path.substr(path.find_last_of('/') + 1);
        records.erase(std::remove_if(records.begin(), records.end(), [&](const auto& r) { return r.filename == filename; }), records.end());
        if (!GeneratedMusicStorage::SaveAtomic(kGeneratedMusicIndex, kGeneratedMusicIndexTmp, records, error)) return false;
        ScanGeneratedPlaylist();
    } else ScanPlaylist();
    ESP_LOGI(TAG, "Track deleted: %s", path.c_str());
    return true;
}

struct ChunkHeader {
    char id[4];
    uint32_t size;
};

struct FmtChunk {
    uint16_t format_type;
    uint16_t channels;
    uint32_t sample_rate;
    uint32_t byte_rate;
    uint16_t block_align;
    uint16_t bits_per_sample;
};

SdMusicPlayer::SdMusicPlayer() {}

SdMusicPlayer::~SdMusicPlayer() { Stop(); }

void SdMusicPlayer::ScanDirectory(const char* directory, PlaylistSource source, bool include_lossless) {
    // Read the directory straight into PSRAM strings: no intermediate list of
    // every name on the internal heap, and no log line per track.
    TrackList tracks;
    size_t entries = 0;
    if (StorageManager::GetInstance().IsSdCardMounted()) {
        if (DIR* dir = opendir(directory)) {
            const size_t prefix = std::strlen(directory) + 1;
            while (struct dirent* entry = readdir(dir)) {
                const char* name = entry->d_name;
                if (std::strcmp(name, ".") == 0 || std::strcmp(name, "..") == 0) continue;
                ++entries;
                const size_t length = std::strlen(name);
                if (!HasExtension(name, length, ".mp3") &&
                    !(include_lossless &&
                      (HasExtension(name, length, ".wav") || HasExtension(name, length, ".flac"))))
                    continue;
                TrackPath full_path;
                full_path.reserve(prefix + length);
                full_path.append(directory).append("/").append(name, length);
                tracks.push_back(std::move(full_path));
            }
            closedir(dir);
        }
    }
    std::sort(tracks.begin(), tracks.end());
    ESP_LOGI(TAG, "Scanned SD music directory %s: %u entries, %u tracks", directory,
             static_cast<unsigned>(entries), static_cast<unsigned>(tracks.size()));

    std::lock_guard<std::mutex> lock(mutex_);
    if (source == PlaylistSource::Generated) {
        generated_playlist_cache_ = tracks;
        generated_playlist_loaded_ = true;
        generated_playlist_dirty_ = false;
    } else {
        normal_playlist_cache_ = tracks;
        normal_playlist_loaded_ = true;
        normal_playlist_dirty_ = false;
    }
    ActivatePlaylistLocked(tracks, source);
}

void SdMusicPlayer::ActivatePlaylistLocked(const TrackList& tracks, PlaylistSource source) {
    const bool playback_active = is_playing_.load();
    const std::string active_path = active_track_path_;
    playlist_ = tracks;
    playlist_source_ = source;
    current_index_ = 0;
    selected_index_ = -1;
    // A tab refresh must not invalidate the shuffle sequence used by the
    // active playback snapshot. Rebuild it only when no playback is active.
    if (!playback_active) {
        shuffle_order_.clear();
        shuffle_position_ = -1;
    }
    if (playback_active && !active_path.empty()) {
        const auto active_it = std::find_if(playlist_.begin(), playlist_.end(),
                                            [&](const TrackPath& p) { return std::string_view(p.data(), p.size()) == active_path; });
        if (active_it != playlist_.end()) {
            current_index_ = static_cast<int>(active_it - playlist_.begin());
            selected_index_ = current_index_;
        }
        // Keep playback_playlist_ and playback_source_ unchanged. The tab
        // switch only changes the list shown by the browser.
    }
}

void SdMusicPlayer::EnsurePlaylist(PlaylistSource source) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const bool loaded = source == PlaylistSource::Generated ? generated_playlist_loaded_
                                                                 : normal_playlist_loaded_;
        const bool dirty = source == PlaylistSource::Generated ? generated_playlist_dirty_
                                                                : normal_playlist_dirty_;
        if (loaded && !dirty) {
            if (playlist_source_ != source) {
                const auto& cache = source == PlaylistSource::Generated
                                        ? generated_playlist_cache_
                                        : SelectedTracksLocked();
                ActivatePlaylistLocked(cache, source);
            }
            return;
        }
    }
    if (source == PlaylistSource::Generated)
        ScanGeneratedPlaylist();
    else
        ScanPlaylist();
}

void SdMusicPlayer::MarkPlaylistDirty(PlaylistSource source) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (source == PlaylistSource::Generated)
        generated_playlist_dirty_ = true;
    else
        normal_playlist_dirty_ = true;
}

void SdMusicPlayer::ScanPlaylist() {
    TrackList tracks;
    std::vector<std::pair<std::string, TrackList>> lists;
    if (StorageManager::GetInstance().IsSdCardMounted() &&
        StorageManager::GetInstance().EnsureDirectory(kMusicDir)) {
        CollectTracks(kMusicDir, tracks);
        std::sort(tracks.begin(), tracks.end());
        lists = ReadPlaylists(tracks);
    }
    std::string saved_name;
    bool load_name = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        load_name = !list_name_loaded_;
    }
    if (load_name && !ReadSavedListName(saved_name)) {
        load_name = false;  // the main task was busy: read it at the next scan
        ESP_LOGW(TAG, "SD_LIST saved name not read in time");
    }
    ESP_LOGI(TAG, "ScanPlaylist complete: %u tracks in %s, %u playlists", static_cast<unsigned>(tracks.size()),
             kMusicDir, static_cast<unsigned>(lists.size()));

    std::lock_guard<std::mutex> lock(mutex_);
    if (load_name) {
        list_name_ = saved_name;
        list_name_loaded_ = true;
    }
    normal_playlist_cache_ = std::move(tracks);
    lists_.clear();
    for (auto& [name, list_tracks] : lists) lists_.push_back({name, std::move(list_tracks)});
    normal_playlist_loaded_ = true;
    normal_playlist_dirty_ = false;
    ActivatePlaylistLocked(SelectedTracksLocked(), PlaylistSource::Normal);
}

const SdMusicPlayer::TrackList& SdMusicPlayer::SelectedTracksLocked() const {
    for (const auto& list : lists_)
        if (list.name == list_name_) return list.tracks;
    return normal_playlist_cache_;
}

void SdMusicPlayer::StepList(int direction) {
    std::string name;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        // Position 0 is every track, then the playlists in order.
        int at = 0;
        for (size_t i = 0; i < lists_.size(); ++i)
            if (lists_[i].name == list_name_) at = static_cast<int>(i) + 1;
        const int count = static_cast<int>(lists_.size()) + 1;
        at = ((at + (direction < 0 ? -1 : 1)) % count + count) % count;
        list_name_ = at == 0 ? std::string() : lists_[at - 1].name;
        list_name_loaded_ = true;
        name = list_name_;
        if (playlist_source_ == PlaylistSource::Normal)
            ActivatePlaylistLocked(SelectedTracksLocked(), PlaylistSource::Normal);
    }
    Settings settings("music", true);
    settings.SetString(kListSettingsKey, name);
    ESP_LOGI(TAG, "SD_LIST selected=%s", name.empty() ? "(all)" : name.c_str());
}

void SdMusicPlayer::ScanGeneratedPlaylist() {
    if (!StorageManager::GetInstance().EnsureDirectory("/sdcard/generated_music")) {
        ESP_LOGW(TAG, "ScanGeneratedPlaylist skipped: generated directory unavailable");
        return;
    }
    ScanDirectory("/sdcard/generated_music", PlaylistSource::Generated, false);
    ESP_LOGI(TAG, "ScanGeneratedPlaylist complete. Total tracks found: %d",
             static_cast<int>(playlist_.size()));
}

int SdMusicPlayer::FindTrack(const std::string& query, bool& ambiguous) const {
    std::lock_guard<std::mutex> lock(mutex_);
    ambiguous = false;
    if (query.empty() || playlist_source_ != PlaylistSource::Generated)
        return -1;

    std::string needle = query;
    const size_t query_slash = needle.find_last_of("/\\");
    if (query_slash != std::string::npos)
        needle.erase(0, query_slash + 1);
    std::transform(needle.begin(), needle.end(), needle.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    int contains_match = -1;
    int contains_count = 0;
    for (size_t i = 0; i < playlist_.size(); ++i) {
        std::string title = ToStd(playlist_[i]);
        const size_t slash = title.find_last_of('/');
        if (slash != std::string::npos)
            title.erase(0, slash + 1);
        std::string lower_title = title;
        std::transform(lower_title.begin(), lower_title.end(), lower_title.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (lower_title == needle)
            return static_cast<int>(i);
        if (lower_title.find(needle) != std::string::npos) {
            contains_match = static_cast<int>(i);
            ++contains_count;
        }
    }
    if (contains_count == 1)
        return contains_match;
    ambiguous = contains_count > 1;
    return -1;
}
bool SdMusicPlayer::SeekToMs(uint32_t position_ms) {
    if (!CanSeek()) return false;
    pending_seek_ms_.store(std::min(position_ms, duration_ms_.load()), std::memory_order_release);
    return true;
}

std::string SdMusicPlayer::GetActiveTrackPath() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return is_playing_ ? active_track_path_ : std::string();
}

std::string SdMusicPlayer::GetCurrentTrackName() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (is_playing_ && !active_track_path_.empty()) {
        const size_t last_slash = active_track_path_.find_last_of('/');
        return last_slash == std::string::npos ? active_track_path_
                                               : active_track_path_.substr(last_slash + 1);
    }
    if (current_index_ >= 0 && current_index_ < (int)playlist_.size()) {
        std::string full = ToStd(playlist_[current_index_]);
        size_t last_slash = full.find_last_of('/');
        if (last_slash != std::string::npos) {
            return full.substr(last_slash + 1);
        }
        return full;
    }
    return Lang::Strings::UI_NO_TRACK;
}

void SdMusicPlayer::TaskFunction(void* param) {
    auto player = static_cast<SdMusicPlayer*>(param);
    while (player->task_start_pending_.load(std::memory_order_acquire)) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
    player->PlayerLoop();
    player->is_playing_ = false;
    {
        std::lock_guard<std::mutex> lock(player->lifecycle_mutex_);
        if (player->task_handle_ == xTaskGetCurrentTaskHandle()) {
            player->task_handle_ = nullptr;
        }
    }
    player->lifecycle_cv_.notify_all();
    vTaskDelete(NULL);
}

void SdMusicPlayer::SetSelectedTrackIndex(int index) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (playlist_.empty()) {
        selected_index_ = -1;
        return;
    }
    if (index < 0)
        index = 0;
    if (index >= (int)playlist_.size())
        index = (int)playlist_.size() - 1;
    selected_index_ = index;
    if (shuffle_enabled_) {
        auto it = std::find(shuffle_order_.begin(), shuffle_order_.end(), index);
        if (it != shuffle_order_.end())
            shuffle_position_ = static_cast<int>(it - shuffle_order_.begin());
    }
}

void SdMusicPlayer::SetShuffleEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    shuffle_enabled_ = enabled;
    shuffle_order_.clear();
    shuffle_position_ = -1;
    if (!enabled || playlist_.empty())
        return;
    for (int i = 0; i < static_cast<int>(playlist_.size()); ++i)
        shuffle_order_.push_back(i);
    int current = selected_index_;
    if (current < 0 || current >= static_cast<int>(playlist_.size()))
        current = 0;
    std::mt19937 rng(std::random_device{}());
    std::shuffle(shuffle_order_.begin(), shuffle_order_.end(), rng);
    auto it = std::find(shuffle_order_.begin(), shuffle_order_.end(), current);
    std::iter_swap(shuffle_order_.begin(), it);
    selected_index_ = current;
    shuffle_position_ = 0;
}

int SdMusicPlayer::NavigateNext() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (playlist_.empty())
        return -1;
    if (shuffle_enabled_ && shuffle_order_.size() == playlist_.size()) {
        shuffle_position_ = (shuffle_position_ + 1) % shuffle_order_.size();
        selected_index_ = shuffle_order_[shuffle_position_];
    } else {
        shuffle_enabled_ = false;
        selected_index_ = (selected_index_ < 0 ? 0 : (selected_index_ + 1) % playlist_.size());
    }
    return selected_index_;
}
int SdMusicPlayer::NavigatePrev() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (playlist_.empty())
        return -1;
    if (shuffle_enabled_ && shuffle_order_.size() == playlist_.size()) {
        shuffle_position_ = (shuffle_position_ - 1 + shuffle_order_.size()) % shuffle_order_.size();
        selected_index_ = shuffle_order_[shuffle_position_];
    } else {
        shuffle_enabled_ = false;
        selected_index_ = (selected_index_ <= 0 ? playlist_.size() - 1 : selected_index_ - 1);
    }
    return selected_index_;
}

void SdMusicPlayer::Play(int index) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (playlist_.empty()) {
            ESP_LOGW(TAG, "Cannot play: playlist is empty");
            return;
        }
        if (index < 0)
            index = 0;
        if (index >= (int)playlist_.size())
            index = 0;
        current_index_ = index;
        selected_index_ = index;
        playback_playlist_ = playlist_;
        playback_index_ = index;
        active_track_path_ = ToStd(playlist_[index]);
        playback_source_ = playlist_source_;
        stop_after_current_track_ = false;
    }

    // An explicit track selection cancels either kind of pause. Voice resume
    // uses ResumeFromVoice directly and therefore keeps its ownership rules.
    voice_pause_requested_.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(voice_pause_mutex_);
        voice_pause_acknowledged_ = false;
    }
    voice_pause_cv_.notify_all();

    if (is_playing_) {
        skip_requested_ = true;
        is_paused_ = false;
        return;
    }

    stop_requested_ = false;
    skip_requested_ = false;
    is_paused_ = false;

    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    if (task_handle_ == nullptr) {
        is_playing_ = true;
        task_start_pending_.store(true, std::memory_order_release);
        TaskHandle_t new_task_handle = nullptr;
        // 8 KB: the FLAC decoder runs on this stack and needs more than MP3.
        BaseType_t ret = xTaskCreatePinnedToCore(TaskFunction, "SdMusicPlayer", 8192, this, 5,
                                                 &new_task_handle, 1);
        if (ret != pdPASS) {
            ESP_LOGE(TAG, "xTaskCreatePinnedToCore failed with error: %d", (int)ret);
            task_start_pending_.store(false, std::memory_order_release);
            is_playing_ = false;
            task_handle_ = nullptr;
        } else {
            task_handle_ = new_task_handle;
            task_start_pending_.store(false, std::memory_order_release);
            xTaskNotifyGive(new_task_handle);
        }
    } else {
        ESP_LOGW(TAG, "Playback task is still stopping; new track was not started");
    }
}

void SdMusicPlayer::TogglePlayPause() {
    if (!is_playing_) {
        Play(current_index_);
    } else if (is_paused_) {
        ResumeFromUser();
    } else {
        PauseForUser();
    }
}

bool SdMusicPlayer::PauseForVoice(std::chrono::milliseconds timeout) {
    if (!is_playing_.load(std::memory_order_acquire)) {
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(voice_pause_mutex_);
        if (!voice_pause_requested_.load(std::memory_order_acquire)) {
            voice_pause_acknowledged_ = false;
            voice_pause_requested_.store(true, std::memory_order_release);
        } else if (voice_pause_acknowledged_) {
            return true;
        }
    }
    voice_pause_cv_.notify_all();

    std::unique_lock<std::mutex> lock(voice_pause_mutex_);
    const bool acknowledged = voice_pause_cv_.wait_for(lock, timeout, [this]() {
        return voice_pause_acknowledged_ || !is_playing_.load(std::memory_order_acquire);
    });
    if (!acknowledged) {
        // Keep the gate asserted on timeout. The player task will acknowledge
        // it as soon as its current decode/output call returns, and ResumeFromVoice
        // will release it after the voice interaction has fully ended.
        ESP_LOGW(TAG, "VOICE_PAUSE_ACK_TIMEOUT; keeping SD PCM gate closed");
    } else if (voice_pause_acknowledged_) {
        ESP_LOGI(TAG, "VOICE_PAUSE_ACK");
    }
    return true;
}

bool SdMusicPlayer::PauseForUser(std::chrono::milliseconds timeout) {
    if (!PauseForVoice(timeout)) {
        return false;
    }

    is_paused_.store(true, std::memory_order_release);
    // Discard PCM already queued for the media source. The file and decoder
    // remain open, so the next Play action continues from the saved position.
    // Speech and system sounds stay queued.
    Application::GetInstance().GetAudioService().DiscardMediaPlayback("sd_user_pause");
    ESP_LOGI(TAG, "Playback PAUSED");
    return true;
}

void SdMusicPlayer::ResumeFromVoice() {
    if (!voice_pause_requested_.exchange(false, std::memory_order_acq_rel)) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(voice_pause_mutex_);
        voice_pause_acknowledged_ = false;
    }
    voice_pause_cv_.notify_all();
    ESP_LOGI(TAG, "VOICE_RESUME_GATE_OPEN");
}

void SdMusicPlayer::ResumeFromUser() {
    is_paused_.store(false, std::memory_order_release);
    ResumeFromVoice();
    ESP_LOGI(TAG, "Playback RESUMED");
}

void SdMusicPlayer::Next() {
    int next_idx = NavigateNext();
    if (next_idx < 0)
        return;
    Play(next_idx);
}

void SdMusicPlayer::Prev() {
    int prev_idx = NavigatePrev();
    if (prev_idx < 0)
        return;
    Play(prev_idx);
}

void SdMusicPlayer::Stop() {
    Application::GetInstance().GetAudioService().CheckHeapIntegrity("stop_sd_begin");
    voice_pause_requested_.store(false, std::memory_order_release);
    voice_pause_cv_.notify_all();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        active_track_path_.clear();
        playback_playlist_.clear();
        playback_index_ = 0;
        stop_after_current_track_ = false;
    }
    TaskHandle_t task = nullptr;
    {
        std::lock_guard<std::mutex> lock(lifecycle_mutex_);
        task = task_handle_;
    }
    if (is_playing_ || task != nullptr) {
        stop_requested_ = true;
        is_paused_ = false;
        ESP_LOGI(TAG, "AUDIO_SOURCE_STOP_REQUEST source=sd");
        Application::GetInstance().GetAudioService().DiscardMediaPlayback("sd_stop");

        std::unique_lock<std::mutex> lock(lifecycle_mutex_);
        const bool stopped = lifecycle_cv_.wait_for(lock, std::chrono::seconds(3), [this]() {
            return task_handle_ == nullptr && !is_playing_.load();
        });
        if (!stopped) {
            ESP_LOGE(TAG, "Stop timeout: playback task remains active; task was not deleted");
        }

        lock.unlock();
        if (!Application::GetInstance().GetAudioService().WaitForMediaDrained(
                std::chrono::seconds(3))) {
            ESP_LOGE(TAG, "Stop timeout: media playback task remains in flight");
        }
        ESP_LOGI(TAG, "AUDIO_SOURCE_STOP_COMPLETE source=sd drained=%d",
                 Application::GetInstance().GetAudioService().IsPlaybackIdle() ? 1 : 0);
    }
    Application::GetInstance().GetAudioService().CheckHeapIntegrity("stop_sd_end");
}

void SdMusicPlayer::PlayerLoop() {
    LogMusicRuntime("PLAYER_LOOP_ENTER");
    AudioManager::GetInstance().RequestAudioFocus(kAudioSourceMp3Player);
    LogMusicRuntime("AFTER_AUDIO_FOCUS");
    EnsureMp3DecoderRegistered();
    LogMusicRuntime("AFTER_DECODER_REGISTER");

    auto codec = Board::GetInstance().GetAudioCodec();
    uint32_t target_rate = codec ? codec->output_sample_rate() : 24000;
    if (target_rate == 0)
        target_rate = 24000;

    // Unreadable or undecodable files are skipped, but a playlist of only
    // bad files must not loop forever.
    static constexpr int kMaxConsecutiveFailures = 5;
    int consecutive_failures = 0;
    auto skip_failed_track = [this, &consecutive_failures](const std::string& path) {
        ++consecutive_failures;
        std::lock_guard<std::mutex> lock(mutex_);
        const int limit = std::min<int>(kMaxConsecutiveFailures,
                                        std::max<int>(1, playback_playlist_.size()));
        if (consecutive_failures >= limit || playback_playlist_.size() <= 1) {
            ESP_LOGE(TAG, "Stopping after %d consecutive unplayable tracks (last: %s)",
                     consecutive_failures, path.c_str());
            return false;
        }
        playback_index_ = (playback_index_ + 1) % playback_playlist_.size();
        active_track_path_ = ToStd(playback_playlist_[playback_index_]);
        return true;
    };

    while (!stop_requested_) {
        if (voice_pause_requested_.load(std::memory_order_acquire)) {
            {
                std::lock_guard<std::mutex> lock(voice_pause_mutex_);
                voice_pause_acknowledged_ = true;
            }
            voice_pause_cv_.notify_all();
            while (voice_pause_requested_.load(std::memory_order_acquire) &&
                   !stop_requested_.load(std::memory_order_acquire)) {
                vTaskDelay(pdMS_TO_TICKS(10));
            }
            continue;
        }

        std::string filepath;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            // Consume a pending skip together with the path it refers to.
            // Clearing it later (after the decoder opened) lost a track
            // change requested in between.
            skip_requested_ = false;
            if (!active_track_path_.empty()) {
                filepath = active_track_path_;
            } else if (playback_index_ >= 0 &&
                       playback_index_ < static_cast<int>(playback_playlist_.size())) {
                filepath = ToStd(playback_playlist_[playback_index_]);
            } else if (current_index_ >= 0 && current_index_ < (int)playlist_.size()) {
                filepath = ToStd(playlist_[current_index_]);
            } else {
                break;
            }
        }

        ESP_LOGI(TAG, "▶ Playing file: %s", filepath.c_str());

        LogMusicRuntime("BEFORE_FILE_OPEN");
        FILE* f = fopen(filepath.c_str(), "rb");
        if (!f) {
            ESP_LOGE(TAG, "Failed to open file: %s", filepath.c_str());
            vTaskDelay(pdMS_TO_TICKS(500));
            if (!skip_failed_track(filepath)) break;
            continue;
        }
        LogMusicRuntime("AFTER_FILE_OPEN");

        const bool is_flac = HasExtension(filepath.c_str(), filepath.size(), ".flac");
        const bool is_mp3 = HasExtension(filepath.c_str(), filepath.size(), ".mp3");
        flac::Layout flac_layout;
        if (is_flac) {
            const bool known = flac::Probe(f, flac_layout);
            ESP_LOGI(TAG, "FLAC rate=%lu channels=%u bits=%u block=%lu duration_ms=%lu audio_start=%lu",
                     static_cast<unsigned long>(flac_layout.sample_rate), flac_layout.channels, flac_layout.bits,
                     static_cast<unsigned long>(flac_layout.max_block),
                     static_cast<unsigned long>(flac_layout.duration_ms),
                     static_cast<unsigned long>(flac_layout.audio_start));
            if (!known || !FlacPlayable(flac_layout)) {
                ESP_LOGW(TAG, "Unsupported FLAC file: %s", filepath.c_str());
                fclose(f);
                vTaskDelay(pdMS_TO_TICKS(500));
                if (!skip_failed_track(filepath)) break;
                continue;
            }
        }
        // Length and seek table; WAV gets its length from the decoder info.
        Mp3Layout mp3_layout;
        const bool mp3_known = is_mp3 && ProbeMp3(f, mp3_layout);
        long wav_file_size = 0;
        if (!is_mp3 && !is_flac && std::fseek(f, 0, SEEK_END) == 0) wav_file_size = std::ftell(f);
        std::fseek(f, static_cast<long>(flac_layout.audio_start), SEEK_SET);
        bool flac_header_pending = is_flac;
        duration_ms_.store(mp3_known ? mp3_layout.duration_ms : flac_layout.duration_ms);
        position_ms_.store(0);
        pending_seek_ms_.store(UINT32_MAX);
        seekable_.store(mp3_known || flac_layout.duration_ms > 0);
        uint32_t position_base_ms = 0;
        uint64_t decoded_frames = 0;  // PCM frames since position_base_ms

        esp_audio_simple_dec_cfg_t dec_cfg = {};
        dec_cfg.dec_type = is_mp3    ? ESP_AUDIO_SIMPLE_DEC_TYPE_MP3
                           : is_flac ? ESP_AUDIO_SIMPLE_DEC_TYPE_FLAC
                                     : ESP_AUDIO_SIMPLE_DEC_TYPE_WAV;
        esp_audio_simple_dec_handle_t dec_handle = nullptr;

        esp_err_t err = esp_audio_simple_dec_open(&dec_cfg, &dec_handle);

        if (err == ESP_AUDIO_ERR_OK && dec_handle != nullptr) {
            if (stop_requested_ || skip_requested_) {
                esp_audio_simple_dec_close(dec_handle);
                fclose(f);
                if (stop_requested_) break;
                continue;  // a newer track was selected meanwhile
            }
            uint32_t stream_generation = BeginMediaPcmStream();
            if (stop_requested_ || skip_requested_) {
                esp_audio_simple_dec_close(dec_handle);
                fclose(f);
                if (stop_requested_) break;
                continue;
            }
            ESP_LOGI(TAG, "esp_audio_simple_dec opened successfully for %s", filepath.c_str());
            LogMusicRuntime("AFTER_DECODER_OPEN");
            // A FLAC frame is up to ~15 KB: small reads with a tick of pause each
            // cannot keep up with a CD-quality stream.
            size_t in_buf_size = is_flac ? 16384 : 2048;
            // FLAC: the decoder asks for more output room step by step (seen up to
            // 128 KB for 4096 stereo frames) and each refusal is an audible glitch,
            // so it gets the largest buffer from the start (PSRAM).
            size_t out_buf_size = is_flac ? kMaxDecodedFrameBytes : 16384;
            uint8_t* in_buf_ptr =
                (uint8_t*)heap_caps_malloc(in_buf_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (!in_buf_ptr)
                in_buf_ptr = (uint8_t*)malloc(in_buf_size);
            uint8_t* out_pcm_buf_ptr =
                (uint8_t*)heap_caps_malloc(out_buf_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (!out_pcm_buf_ptr)
                out_pcm_buf_ptr = (uint8_t*)malloc(out_buf_size);

            if (!in_buf_ptr || !out_pcm_buf_ptr) {
                ESP_LOGE(TAG, "Audio buffer allocation failed: input=%p output=%p",
                         in_buf_ptr, out_pcm_buf_ptr);
                if (in_buf_ptr)
                    free(in_buf_ptr);
                if (out_pcm_buf_ptr)
                    free(out_pcm_buf_ptr);
                esp_audio_simple_dec_close(dec_handle);
                fclose(f);
                stop_requested_ = true;
                break;
            }

            bool info_logged = false;
            bool pcm_checkpoint_logged = false;
            while (!stop_requested_ && !skip_requested_) {
                if (voice_pause_requested_.load(std::memory_order_acquire)) {
                    {
                        std::lock_guard<std::mutex> lock(voice_pause_mutex_);
                        voice_pause_acknowledged_ = true;
                    }
                    voice_pause_cv_.notify_all();
                    while (voice_pause_requested_.load(std::memory_order_acquire) &&
                           !stop_requested_.load(std::memory_order_acquire)) {
                        vTaskDelay(pdMS_TO_TICKS(10));
                    }
                    continue;
                }

                const uint32_t seek_ms = pending_seek_ms_.exchange(UINT32_MAX, std::memory_order_acq_rel);
                if (seek_ms != UINT32_MAX && (mp3_known || is_flac)) {
                    // Drop the queued audio, restart the decoder at the new
                    // frame boundary (the MP3 decoder resyncs on its own, the
                    // FLAC one starts exactly at a frame, after the header).
                    uint32_t offset = 0;
                    uint32_t start_ms = seek_ms;
                    const long resume_at = std::ftell(f);
                    if (is_flac && !flac::FindFrame(f, flac_layout, seek_ms, offset, start_ms)) {
                        std::fseek(f, resume_at, SEEK_SET);
                        continue;
                    }
                    if (mp3_known) offset = Mp3SeekOffset(mp3_layout, seek_ms);
                    if (std::fseek(f, static_cast<long>(offset), SEEK_SET) == 0) {
                        flac_header_pending = is_flac;
                        esp_audio_simple_dec_reset(dec_handle);
                        Application::GetInstance().GetAudioService().DiscardMediaPlayback("music seek");
                        stream_generation = BeginMediaPcmStream();
                        position_base_ms = start_ms;
                        decoded_frames = 0;
                        position_ms_.store(start_ms);
                        ESP_LOGI(TAG, "MUSIC_SEEK ms=%lu start=%lu offset=%lu", static_cast<unsigned long>(seek_ms),
                                 static_cast<unsigned long>(start_ms),
                                 static_cast<unsigned long>(offset));
                    }
                }

                auto state = Application::GetInstance().GetDeviceState();
                if (is_paused_ || IsVoiceAudioState(state)) {
                    ESP_LOGD(TAG, "Player waiting: is_paused=%d, state=%d", (int)is_paused_,
                             (int)state);
                    vTaskDelay(pdMS_TO_TICKS(100));
                    continue;
                }

                vTaskDelay(pdMS_TO_TICKS(1));

                size_t header_bytes = 0;
                if (flac_header_pending) {
                    flac_header_pending = false;
                    header_bytes = flac::kHeaderBytes;
                    std::memcpy(in_buf_ptr, flac_layout.header, header_bytes);
                }
                const size_t bytes_read =
                    header_bytes + fread(in_buf_ptr + header_bytes, 1, in_buf_size - header_bytes, f);
                bool is_eos = (bytes_read < in_buf_size);

                esp_audio_simple_dec_raw_t raw = {};
                raw.buffer = in_buf_ptr;
                raw.len = bytes_read;
                raw.eos = is_eos;
                raw.consumed = 0;

                while (raw.len > 0 && !stop_requested_ && !skip_requested_) {
                    esp_audio_simple_dec_out_t out_frame = {};
                    out_frame.buffer = out_pcm_buf_ptr;
                    out_frame.len = out_buf_size;

                    esp_err_t dec_res = esp_audio_simple_dec_process(dec_handle, &raw, &out_frame);

                    if (dec_res == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH) {
                        ESP_LOGW(TAG, "Decoder buffer too small, expanding from %d to %d bytes",
                                 (int)out_buf_size, (int)out_frame.needed_size);
                        size_t new_size =
                            out_frame.needed_size > 0 ? out_frame.needed_size : out_buf_size * 2;
                        if (new_size <= out_buf_size || new_size > kMaxDecodedFrameBytes) {
                            ESP_LOGE(TAG, "Decoder requested invalid output size=%u current=%u",
                                     static_cast<unsigned>(new_size),
                                     static_cast<unsigned>(out_buf_size));
                            stop_requested_ = true;
                            break;
                        }
                        uint8_t* new_ptr = (uint8_t*)heap_caps_realloc(
                            out_pcm_buf_ptr, new_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                        if (new_ptr) {
                            out_pcm_buf_ptr = new_ptr;
                            out_buf_size = new_size;
                        } else {
                            ESP_LOGE(TAG, "Decoder output buffer expansion failed: size=%u",
                                     static_cast<unsigned>(new_size));
                            stop_requested_ = true;
                            break;
                        }
                        continue;
                    }

                    if (raw.consumed > raw.len) {
                        ESP_LOGE(TAG, "Decoder returned invalid consumed=%u input=%u",
                                 static_cast<unsigned>(raw.consumed),
                                 static_cast<unsigned>(raw.len));
                        stop_requested_ = true;
                        break;
                    }

                    if (dec_res != ESP_AUDIO_ERR_OK) {
                        ESP_LOGW(TAG,
                                 "esp_audio_simple_dec_process ret=%d, consumed=%d/%d, "
                                 "decoded_size=%d, needed_size=%d",
                                 (int)dec_res, (int)raw.consumed, (int)raw.len,
                                 (int)out_frame.decoded_size, (int)out_frame.needed_size);
                    }

                    if (out_frame.decoded_size > 0 &&
                        (is_flac || (out_frame.decoded_size & 1U) == 0) &&
                        out_frame.decoded_size <= out_buf_size) {
                        // A voice pause or decoder reset discards queued media
                        // and advances the media generation. The SD decoder
                        // remains open across that reset, so bind this live
                        // stream to the new generation instead of dropping
                        // every frame after the voice interaction.
                        auto& audio_service = Application::GetInstance().GetAudioService();
                        if (audio_service.GetMediaGeneration() != stream_generation) {
                            stream_generation = BeginMediaPcmStream();
                            if (stop_requested_ || skip_requested_)
                                break;
                        }
                        esp_audio_simple_dec_info_t info = {};
                        if (esp_audio_simple_dec_get_info(dec_handle, &info) == ESP_AUDIO_ERR_OK &&
                            info.sample_rate > 0 &&
                            (info.bits_per_sample == 16 || (is_flac && info.bits_per_sample == 24)) &&
                            (info.channel == 1 || info.channel == 2)) {
                            if (!info_logged) {
                                ESP_LOGI(TAG, "Audio info: sample_rate=%u, channels=%u, bits=%u",
                                         (unsigned)info.sample_rate, (unsigned)info.channel,
                                         (unsigned)info.bits_per_sample);
                                info_logged = true;
                            }
                            if (!pcm_checkpoint_logged) {
                                LogMusicRuntime("BEFORE_FIRST_PCM");
                                pcm_checkpoint_logged = true;
                            }
                            const size_t num_samples = info.bits_per_sample == 24
                                                           ? Pcm24To16(out_pcm_buf_ptr, out_frame.decoded_size)
                                                           : out_frame.decoded_size / 2;
                            decoded_frames += num_samples / info.channel;
                            position_ms_.store(position_base_ms +
                                               static_cast<uint32_t>(decoded_frames * 1000 / info.sample_rate));
                            if (duration_ms_.load() == 0 && wav_file_size > 44)
                                duration_ms_.store(static_cast<uint32_t>(
                                    static_cast<uint64_t>(wav_file_size - 44) * 1000 /
                                    (static_cast<uint64_t>(info.sample_rate) * info.channel * 2)));
                            const auto* pcm = reinterpret_cast<const int16_t*>(out_pcm_buf_ptr);
                            const size_t piece = is_flac ? kFlacPushFrames * info.channel : num_samples;
                            for (size_t at = 0; at < num_samples && !stop_requested_ && !skip_requested_;
                                 at += piece)
                                PushMediaPcm(codec, pcm + at, std::min(piece, num_samples - at),
                                             info.channel, info.sample_rate, target_rate, false,
                                             stream_generation);
                            consecutive_failures = 0;
                        }
                    } else if (out_frame.decoded_size > 0) {
                        ESP_LOGW(TAG, "Dropping invalid decoded PCM size=%d buffer=%u",
                                 static_cast<int>(out_frame.decoded_size),
                                 static_cast<unsigned>(out_buf_size));
                    }

                    // The FLAC decoder hands out frames it has cached without taking new
                    // input (consumed 0): call it again until it gives nothing, or the
                    // unread input would be dropped with the audio in it.
                    if (dec_res != ESP_AUDIO_ERR_OK ||
                        (raw.consumed == 0 && (!is_flac || out_frame.decoded_size == 0))) {
                        break;
                    }
                    raw.buffer += raw.consumed;
                    raw.len -= raw.consumed;
                    raw.consumed = 0;
                }

                if (is_eos)
                    break;
            }

            if (in_buf_ptr)
                free(in_buf_ptr);
            if (out_pcm_buf_ptr)
                free(out_pcm_buf_ptr);
            esp_audio_simple_dec_close(dec_handle);
        } else {
            ESP_LOGE(TAG, "esp_audio_simple_dec_open failed with ret=%d for %s", (int)err,
                     filepath.c_str());
            fclose(f);
            vTaskDelay(pdMS_TO_TICKS(500));
            if (!skip_failed_track(filepath)) break;
            continue;
        }

        fclose(f);

        if (stop_requested_)
            break;

        if (!skip_requested_) {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!playback_playlist_.empty()) {
                if (shuffle_enabled_ && shuffle_order_.size() == playback_playlist_.size()) {
                    if (shuffle_position_ + 1 >= static_cast<int>(shuffle_order_.size())) {
                        if (!repeat_enabled_) {
                            stop_requested_ = true;
                            continue;
                        }
                        shuffle_position_ = 0;
                    } else {
                        ++shuffle_position_;
                    }
                    playback_index_ = shuffle_order_[shuffle_position_];
                } else if (!shuffle_enabled_ && repeat_enabled_ &&
                           playback_index_ + 1 >= static_cast<int>(playback_playlist_.size())) {
                    playback_index_ = 0;
                } else if (!shuffle_enabled_ &&
                           playback_index_ + 1 >= static_cast<int>(playback_playlist_.size())) {
                    stop_requested_ = true;
                    continue;
                } else {
                    ++playback_index_;
                }
                active_track_path_ = ToStd(playback_playlist_[playback_index_]);
                const auto visible_it =
                    std::find_if(playlist_.begin(), playlist_.end(), [&](const TrackPath& p) {
                        return std::string_view(p.data(), p.size()) == active_track_path_;
                    });
                if (visible_it != playlist_.end()) {
                    current_index_ = static_cast<int>(visible_it - playlist_.begin());
                    selected_index_ = current_index_;
                }
            } else {
                break;
            }
        }
    }

    is_playing_ = false;
    is_paused_ = false;
    voice_pause_requested_.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(voice_pause_mutex_);
        voice_pause_acknowledged_ = false;
    }
    voice_pause_cv_.notify_all();
    AudioManager::GetInstance().ReleaseAudioFocus(kAudioSourceMp3Player);
    ESP_LOGI(TAG, "Player task stopped.");
}
