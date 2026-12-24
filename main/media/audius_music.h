// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef AUDIUS_MUSIC_H
#define AUDIUS_MUSIC_H

#include <sdkconfig.h>

#if CONFIG_FNK_AUDIUS_MUSIC

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "audius_parse.h"
#include "internet_radio_player.h"

// Music from Audius (https://audius.co): free tracks of independent artists, streamed, never saved.
//
// One list of up to 10 tracks, chosen by mood, genre or words, is the screen and the queue at once: the next track plays
// when one ends, the next 10 follow the last one. The same question gets the same answer from Audius, so the place that
// was reached is kept in NVS together with the chosen mood and genre. The API terms of Audius allow caching for the
// session only: nothing of the catalog is written to the card or to the flash.
//
// A second object of the same kind is the Bandcamp list (Bandcamp()): the tracks of the last artist or song asked for by
// voice, or of a mood and a genre (the tags of the Discover page of the site), up to 50 answers in pages of 10; the
// question and the place are kept in NVS ("bandcamp").
// Each source can be switched off in the sound settings: its list is not shown and the assistant does not search it.
class AudiusMusic {
public:
    static constexpr int kPageSize = 10;

    enum class Source : uint8_t { Audius, Bandcamp };

    struct Snapshot {
        std::vector<AudiusTrack> tracks;
        std::string mood, genre;  // the English names of Audius, empty: any
        bool loading = false;
        bool failed = false;      // the last load did not work
        uint32_t revision = 0;
        bool unavailable = false;  // kMaxFailures tracks in a row did not play (shown until the next try)
        bool no_question = false;  // Bandcamp: nothing was asked for yet
    };

    // The names Audius knows, in the order they are offered.
    static const std::vector<const char*>& Moods();
    static const std::vector<const char*>& Genres();

    static AudiusMusic& GetInstance();  // Audius
    static AudiusMusic& Bandcamp();
    // The list a track of the radio player belongs to; nullptr: it is not a track of a list.
    static AudiusMusic* ForTrack(const RadioStationInfo& station);

    // The choice in the sound settings (NVS "audius" / "bandcamp", key "on"; both on by default).
    static bool SourceEnabled(Source source);
    static void SetSourceEnabled(Source source, bool enabled);

    Source source() const { return source_; }
    bool Enabled() const { return SourceEnabled(source_); }

    static std::string StreamUrl(const std::string& id);
    // The address the radio player gets for a track of this list.
    std::string TrackUrl(const std::string& id) const;
    static bool IsAudiusTrack(const RadioStationInfo& station);

    // Reads the saved choice. Once, from the main task, before anything else uses the object.
    void Start();

    Snapshot GetSnapshot();
    uint32_t Revision();

    // The list is opened: loads the list of the saved mood and genre unless there is one.
    void EnsureLoaded();
    void SetFilter(const std::string& mood, const std::string& genre);  // from the best of the results
    void Refresh();              // another selection of the same question, from further in the results
    void ChangePage(int delta);  // the 10 before or after

    // Playback by the user.
    void PlayId(const std::string& id);
    void PlayCurrent();     // the track reached in the shown list, or its first
    void Skip(int delta);   // the neighbour in the queue

    // The track `delta` places away in the queue, marked as the current one. False: there is none now. When the queue
    // ran out the following 10 are loaded, and their first track starts unless another source was chosen since `since`
    // (MediaPlayer::SourceSequence()).
    bool Neighbour(int delta, uint64_t since, RadioStationInfo* station);
    // The radio player finished (or could not play) an Audius track by itself.
    void OnTrackEnded(bool played, uint64_t since);

    bool ShuffleEnabled();
    bool RepeatEnabled();
    void ToggleShuffle();
    void ToggleRepeat();

    // For the voice tool, blocking (HTTPS): loads what was asked (words, or a mood and a genre) as the shown list.
    // False when nothing was found; the shown list stays then.
    bool Search(const std::string& words, const std::string& mood, const std::string& genre,
                std::vector<AudiusTrack>* tracks);

private:
    explicit AudiusMusic(Source source) : source_(source) {}
    const char* Space() const { return source_ == Source::Audius ? "audius" : "bandcamp"; }

    struct Question {
        std::string words, mood, genre;
        int offset = 0;
        bool skip_played = false;  // leave out what was heard in this session
        bool random_page = false;
        bool fresh = false;        // Bandcamp: ask the site again instead of the answer kept from before
    };
    struct Job {
        Question question;
        uint32_t serial = 0;      // an answer to an older question than the latest one is not shown
        bool play_first = false;  // the queue ran out: start the first track of the new list
        uint64_t since = 0;
    };
    struct Page {
        std::vector<AudiusTrack> tracks;
        int offset = 0;
        int raw = 0;  // results the answer held
    };

    void SaveLocked();
    void SubmitLocked(Job job);
    static void TaskEntry(void* arg);
    void Worker();
    bool Fetch(const Question& question, int offset, std::vector<AudiusTrack>* tracks, int* raw_count);
    bool FetchBandcamp(const Question& question, int offset, std::vector<AudiusTrack>* tracks, int* raw_count);
    bool LoadPage(const Question& question, Page* page);
    void ApplyLocked(const Question& question, Page page);
    void RunJob(Job job);
    void RebuildOrderLocked(int first);
    RadioStationInfo TakeLocked(size_t index);  // the station of a track, which becomes the current one
    void Play(const RadioStationInfo& station);

    std::mutex mutex_;
    std::string mood_, genre_, words_;
    int offset_ = 0;       // where the shown list starts in the results
    int next_offset_ = 0;  // where the following 10 start
    int saved_offset_ = 0; // the place kept in NVS
    bool shuffle_ = false, repeat_ = false;
    std::vector<AudiusTrack> tracks_;
    std::vector<int> order_;  // the order of playing (indexes of tracks_)
    int order_pos_ = -1;      // -1: nothing of this list has played yet
    bool loaded_ = false, loading_ = false, failed_ = false;
    uint32_t revision_ = 1;
    uint32_t serial_ = 0;
    std::vector<std::string> played_;  // ids heard in this session
    int failures_ = 0;                 // tracks in a row that did not play
    bool unavailable_ = false;         // failures_ reached kMaxFailures; cleared by a new try or a played track
    void BeginTryLocked();             // a track started by the user: a new try
    std::unique_ptr<Job> pending_;     // the latest question wins
    TaskHandle_t task_ = nullptr;
    const Source source_;
    // Bandcamp answers all its tracks at once: they are kept for the words they answer, pages are cut from them.
    std::string answer_words_;
    std::vector<AudiusTrack> answer_;
};

// The voice tool music.play: a song of the card, a song or an artist online, or a queue by mood and genre.
void RegisterAudiusMcpTools();

#endif  // CONFIG_FNK_AUDIUS_MUSIC

#endif
