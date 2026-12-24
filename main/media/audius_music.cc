// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "audius_music.h"

#if CONFIG_FNK_AUDIUS_MUSIC

#include "application.h"
#include "audio_service.h"
#include "bandcamp_music.h"
#include "media_player.h"
#include "settings.h"

#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <esp_random.h>
#include <freertos/idf_additions.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <random>

namespace {

constexpr char TAG[] = "Audius";

#define AUDIUS_API "https://api.audius.co/v1"
#define AUDIUS_APP "p4-music-player"

// 10 tracks are about 80 KB of JSON; the body stays in PSRAM.
constexpr size_t kMaxResponseBytes = 384 * 1024;
constexpr size_t kMaxPlayed = 200;
constexpr int kMaxFailures = 3;  // tracks in a row that do not play: the queue stops
constexpr int kMaxAttempts = 5;  // requests for one list (an empty or an invalid page is asked again elsewhere)
constexpr uint32_t kStackBytes = 10 * 1024;

using Body = std::vector<char, PsramAllocator<char>>;

struct HttpContext {
    Body* body;
    bool overflow;
};

esp_err_t HttpEventHandler(esp_http_client_event_t* event) {
    if (event->event_id != HTTP_EVENT_ON_DATA || event->data_len <= 0) return ESP_OK;
    auto* context = static_cast<HttpContext*>(event->user_data);
    if (context->body->size() + static_cast<size_t>(event->data_len) > kMaxResponseBytes) {
        context->overflow = true;
        return ESP_FAIL;
    }
    const char* data = static_cast<const char*>(event->data);
    context->body->insert(context->body->end(), data, data + event->data_len);
    return ESP_OK;
}

std::string UrlEncode(const std::string& value) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string encoded;
    for (unsigned char c : value) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            encoded.push_back(static_cast<char>(c));
        } else {
            encoded.push_back('%');
            encoded.push_back(hex[c >> 4]);
            encoded.push_back(hex[c & 0x0F]);
        }
    }
    return encoded;
}

}  // namespace

const std::vector<const char*>& AudiusMusic::Moods() {
    static const std::vector<const char*> moods = {
        "Peaceful", "Easygoing", "Tender", "Romantic", "Sensual", "Sentimental", "Yearning", "Melancholy", "Brooding",
        "Serious", "Sophisticated", "Cool", "Upbeat", "Excited", "Energizing", "Empowering", "Stirring", "Fiery", "Defiant",
        "Gritty", "Rowdy", "Aggressive"};
    return moods;
}

const std::vector<const char*>& AudiusMusic::Genres() {
    static const std::vector<const char*> genres = {
        "Pop", "Rock", "Alternative", "Metal", "Punk", "Hip-Hop/Rap", "R&B/Soul", "Funk", "Jazz", "Blues", "Classical",
        "Acoustic", "Folk", "Country", "Reggae", "Latin", "World", "Soundtrack", "Ambient", "Lo-Fi", "Devotional",
        "Experimental", "Hyperpop", "Dancehall", "Kids", "Comedy", "Spoken Word", "Audiobooks", "Podcasts", "Electronic",
        "House", "Deep House", "Tech House", "Techno", "Trance", "Drum & Bass", "Dubstep", "Downtempo", "Disco", "Electro",
        "Trap", "Vaporwave"};
    return genres;
}

AudiusMusic& AudiusMusic::GetInstance() {
    static AudiusMusic instance(Source::Audius);
    return instance;
}

AudiusMusic& AudiusMusic::Bandcamp() {
    static AudiusMusic instance(Source::Bandcamp);
    return instance;
}

AudiusMusic* AudiusMusic::ForTrack(const RadioStationInfo& station) {
    if (IsAudiusTrack(station)) return &GetInstance();
    if (BandcampMusic::IsBandcampTrack(station)) return &Bandcamp();
    return nullptr;
}

namespace {
// 0 off, 1 on, 2 not read yet. Read once from NVS by the first caller (the screen, built by the main task); written
// to NVS by the main loop only.
std::atomic<uint8_t> g_source_enabled[2] = {2, 2};
}  // namespace

bool AudiusMusic::SourceEnabled(Source source) {
    auto& cached = g_source_enabled[static_cast<int>(source)];
    uint8_t value = cached.load();
    if (value == 2) {
        value = Settings(source == Source::Audius ? "audius" : "bandcamp").GetBool("on", true) ? 1 : 0;
        cached.store(value);
    }
    return value == 1;
}

void AudiusMusic::SetSourceEnabled(Source source, bool enabled) {
    g_source_enabled[static_cast<int>(source)].store(enabled ? 1 : 0);
    Application::GetInstance().Schedule([source, enabled]() {
        Settings(source == Source::Audius ? "audius" : "bandcamp", true).SetBool("on", enabled);
    });
}

std::string AudiusMusic::StreamUrl(const std::string& id) {
    return std::string(AUDIUS_API "/tracks/") + UrlEncode(id) + "/stream?app_name=" AUDIUS_APP;
}

std::string AudiusMusic::TrackUrl(const std::string& id) const {
    return source_ == Source::Audius ? StreamUrl(id) : id;  // Bandcamp: the track page, read when it starts
}

bool AudiusMusic::IsAudiusTrack(const RadioStationInfo& station) {
    return station.online_track && station.url_resolved.rfind(AUDIUS_API "/", 0) == 0;
}

void AudiusMusic::Start() {
    SourceEnabled(source_);  // read here, by the main task
    std::lock_guard<std::mutex> lock(mutex_);
    Settings settings(Space());
    mood_ = settings.GetString("mood");
    genre_ = settings.GetString("genre");
    if (source_ == Source::Bandcamp) words_ = settings.GetString("words");  // the last search is the list
    saved_offset_ = std::max<int32_t>(0, settings.GetInt("pos", 0));
    shuffle_ = settings.GetBool("shuffle", false);
    repeat_ = settings.GetBool("repeat", false);
    offset_ = saved_offset_;
}

// NVS is written only by the main loop: the stacks of the other tasks may be in PSRAM, which flash access forbids.
void AudiusMusic::SaveLocked() {
    Application::GetInstance().Schedule([space = Space(), bandcamp = source_ == Source::Bandcamp, words = words_,
                                         mood = mood_, genre = genre_, offset = saved_offset_, shuffle = shuffle_,
                                         repeat = repeat_]() {
        Settings settings(space, true);
        if (bandcamp && settings.GetString("words") != words) settings.SetString("words", words);
        if (settings.GetString("mood") != mood) settings.SetString("mood", mood);
        if (settings.GetString("genre") != genre) settings.SetString("genre", genre);
        if (settings.GetInt("pos", 0) != offset) settings.SetInt("pos", offset);
        if (settings.GetBool("shuffle", false) != shuffle) settings.SetBool("shuffle", shuffle);
        if (settings.GetBool("repeat", false) != repeat) settings.SetBool("repeat", repeat);
    });
}

AudiusMusic::Snapshot AudiusMusic::GetSnapshot() {
    std::lock_guard<std::mutex> lock(mutex_);
    return {tracks_, mood_, genre_, loading_, failed_, revision_, unavailable_,
            source_ == Source::Bandcamp && words_.empty() && mood_.empty() && genre_.empty() && tracks_.empty() &&
                !loading_};
}

uint32_t AudiusMusic::Revision() {
    std::lock_guard<std::mutex> lock(mutex_);
    return revision_;
}

void AudiusMusic::EnsureLoaded() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (loaded_ || loading_) return;
    if (source_ == Source::Bandcamp && words_.empty() && mood_.empty() && genre_.empty())
        return;  // nothing was asked for yet
    Job job;
    job.question = {words_, mood_, genre_, saved_offset_};
    SubmitLocked(std::move(job));
}

void AudiusMusic::SetFilter(const std::string& mood, const std::string& genre) {
    std::lock_guard<std::mutex> lock(mutex_);
    mood_ = mood;
    genre_ = genre;
    words_.clear();
    tracks_.clear();
    order_.clear();
    order_pos_ = -1;
    offset_ = 0;
    if (source_ == Source::Bandcamp && mood.empty() && genre.empty()) {  // no "any music" there: back to the hint
        pending_.reset();
        ++serial_;  // an answer on its way is not shown
        loaded_ = false;
        loading_ = false;
        failed_ = false;
        saved_offset_ = 0;
        ++revision_;
        SaveLocked();
        return;
    }
    Job job;
    job.question = {"", mood, genre};
    SubmitLocked(std::move(job));
}

void AudiusMusic::Refresh() {
    std::lock_guard<std::mutex> lock(mutex_);
    Job job;
    job.question = {words_, mood_, genre_, offset_};  // a failed or a missing list: ask the same again
    if (source_ == Source::Bandcamp) {
        if (words_.empty() && mood_.empty() && genre_.empty()) return;
        // One answer of up to 50 tracks: the button turns to the following 10. After the last: the first again for
        // words, another random choice for a mood or a genre.
        if (loaded_ && !failed_) job.question.offset = next_offset_;
        else job.question.fresh = true;
        if (loaded_ && !failed_ && words_.empty() && next_offset_ >= static_cast<int>(answer_.size())) {
            job.question.offset = 0;
            job.question.fresh = true;
        }
    } else if (loaded_ && !failed_) {
        job.question.random_page = true;
        job.question.skip_played = true;
        job.question.offset = static_cast<int>(esp_random() % 20 + 1) * kPageSize;
        if (job.question.offset == offset_) job.question.offset += kPageSize;
    }
    SubmitLocked(std::move(job));
}

void AudiusMusic::ChangePage(int delta) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!loaded_ || loading_ || tracks_.empty() || (delta < 0 && offset_ == 0)) return;
    Job job;
    job.question = {words_, mood_, genre_, delta > 0 ? next_offset_ : std::max(0, offset_ - kPageSize)};
    SubmitLocked(std::move(job));
}

void AudiusMusic::SubmitLocked(Job job) {
    job.serial = ++serial_;
    pending_ = std::make_unique<Job>(std::move(job));
    loading_ = true;
    failed_ = false;
    ++revision_;
    if (task_ != nullptr) return;
    if (xTaskCreatePinnedToCoreWithCaps(TaskEntry, "audius_net", kStackBytes, this, 2, &task_, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGE(TAG, "cannot start the network task");
        task_ = nullptr;
        pending_.reset();
        loading_ = false;
        failed_ = true;
    }
}

void AudiusMusic::TaskEntry(void* arg) {
    static_cast<AudiusMusic*>(arg)->Worker();
    vTaskDeleteWithCaps(nullptr);
}

void AudiusMusic::Worker() {
    for (;;) {
        std::unique_ptr<Job> job;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (pending_ == nullptr) {
                task_ = nullptr;
                return;
            }
            job = std::move(pending_);
        }
        RunJob(std::move(*job));
    }
}

// One request. False: no usable answer. `raw_count` is the number of results the answer held (0 also for a place past
// the end of the list, which Audius may answer with an error 400).
bool AudiusMusic::Fetch(const Question& question, int offset, std::vector<AudiusTrack>* tracks, int* raw_count) {
    if (source_ == Source::Bandcamp) return FetchBandcamp(question, offset, tracks, raw_count);
    tracks->clear();
    *raw_count = 0;
    std::string url;
    if (question.words.empty() && question.mood.empty() && question.genre.empty()) {
        url = AUDIUS_API "/tracks/trending?";
    } else {
        url = AUDIUS_API "/tracks/search?query=" + UrlEncode(question.words);
        if (question.words.empty()) url += "&sort_method=popular";
        if (!question.mood.empty()) url += "&mood=" + UrlEncode(question.mood);
        if (!question.genre.empty()) url += "&genre=" + UrlEncode(question.genre);
        url += "&";
    }
    url += "limit=" + std::to_string(kPageSize) + "&offset=" + std::to_string(offset) + "&app_name=" AUDIUS_APP;

    Body body;
    body.reserve(96 * 1024);
    HttpContext context{&body, false};
    esp_http_client_config_t config = {};
    config.url = url.c_str();
    config.method = HTTP_METHOD_GET;
    config.timeout_ms = 10000;
    config.buffer_size = 4096;
    config.buffer_size_tx = 1024;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.event_handler = HttpEventHandler;
    config.user_data = &context;
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == nullptr) return false;
    esp_http_client_set_header(client, "Accept", "application/json");
    const esp_err_t err = esp_http_client_perform(client);
    const int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    ESP_LOGI(TAG, "AUDIUS_LIST offset=%d status=%d err=%s bytes=%u overflow=%d internal_free=%u internal_min=%u", offset,
             status, esp_err_to_name(err), static_cast<unsigned>(body.size()), context.overflow ? 1 : 0,
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)));
    if (err == ESP_OK && status == 400 && offset > 0) return true;  // past the end
    if (context.overflow || err != ESP_OK || status != 200 || body.empty()) return false;
    return ParseAudiusTracks(body.data(), body.size(), offset, tracks, raw_count);
}

// Bandcamp: the whole answer is asked for once per words or per mood and genre (or when `fresh`); a page is cut from
// it. A place past the end gives an empty page, as an Audius answer does. A mood or a genre asked for again (`fresh`)
// gets a random choice of the site, the first time its best selling releases.
bool AudiusMusic::FetchBandcamp(const Question& question, int offset, std::vector<AudiusTrack>* tracks,
                                int* raw_count) {
    tracks->clear();
    *raw_count = 0;
    const bool by_tags = question.words.empty();
    if (by_tags && question.mood.empty() && question.genre.empty()) return false;
    // What the kept answer answers: the words, or the mood and the genre (no words begin with this character).
    const std::string key = by_tags ? "\x01" + question.mood + "\x01" + question.genre : question.words;
    bool kept = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        kept = !question.fresh && answer_words_ == key && !answer_.empty();
    }
    if (!kept) {
        std::vector<AudiusTrack> answer;
        const bool found = by_tags ? BandcampMusic::DiscoverTracks(BandcampMusic::TagFor(question.mood),
                                                                   BandcampMusic::TagFor(question.genre),
                                                                   question.fresh, &answer)
                                   : BandcampMusic::SearchTracks(question.words, &answer);
        if (!found) return false;
        std::lock_guard<std::mutex> lock(mutex_);
        answer_words_ = key;
        answer_ = std::move(answer);
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (offset < 0 || offset >= static_cast<int>(answer_.size())) return true;
    const int end = std::min<int>(static_cast<int>(answer_.size()), offset + kPageSize);
    tracks->assign(answer_.begin() + offset, answer_.begin() + end);
    *raw_count = end - offset;
    return true;
}

// The page that answers the question: a place past the end or a page without anything to play is asked again elsewhere.
bool AudiusMusic::LoadPage(const Question& asked, Page* page) {
    Question question = asked;
    int offset = question.offset;
    for (int attempt = 0; attempt < kMaxAttempts; ++attempt) {
        if (!Fetch(question, offset, &page->tracks, &page->raw)) return false;
        question.fresh = false;  // the other pages come from the same answer
        if (page->raw == 0) {  // past the end: a random choice looks nearer, the queue starts over
            if (offset == 0) return false;
            offset = question.random_page ? offset / 2 / kPageSize * kPageSize : 0;
            continue;
        }
        if (question.skip_played) {
            std::lock_guard<std::mutex> lock(mutex_);
            page->tracks.erase(std::remove_if(page->tracks.begin(), page->tracks.end(), [this](const AudiusTrack& t) {
                return std::find(played_.begin(), played_.end(), t.id) != played_.end();
            }), page->tracks.end());
        }
        if (!page->tracks.empty()) {
            page->offset = offset;
            return true;
        }
        offset += page->raw;  // all of this page was heard or cannot be streamed
    }
    return false;
}

void AudiusMusic::ApplyLocked(const Question& question, Page page) {
    failed_ = false;
    loaded_ = true;
    words_ = question.words;
    mood_ = question.mood;
    genre_ = question.genre;
    offset_ = page.offset;
    next_offset_ = page.offset + page.raw;
    tracks_ = std::move(page.tracks);
    RebuildOrderLocked(-1);
    // A search by words is not a place to come back to; on Bandcamp the last search is the list.
    if (words_.empty() || source_ == Source::Bandcamp) {
        saved_offset_ = offset_;
        SaveLocked();
    }
}

void AudiusMusic::RunJob(Job job) {
    Page page;
    const bool ok = LoadPage(job.question, &page);
    RadioStationInfo first;
    bool play = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (job.serial != serial_) return;  // a newer question is waiting: this answer is not shown
        loading_ = false;
        ++revision_;
        if (!ok) {
            ESP_LOGW(TAG, "no tracks (mood=%s genre=%s offset=%d)", job.question.mood.c_str(),
                     job.question.genre.c_str(), job.question.offset);
            failed_ = true;
            if (tracks_.empty()) {  // what "try again" asks for; a list on the screen keeps its own place
                words_ = job.question.words;
                offset_ = job.question.offset;
            }
            return;
        }
        ApplyLocked(job.question, std::move(page));
        if (job.play_first && !order_.empty()) {
            first = TakeLocked(static_cast<size_t>(order_.front()));
            play = true;
        }
    }
    if (play) MediaPlayer::GetInstance().ContinueOnline(first, job.since);
}

bool AudiusMusic::Search(const std::string& words, const std::string& mood, const std::string& genre,
                         std::vector<AudiusTrack>* tracks) {
    Question question{words, mood, genre};
    question.fresh = source_ == Source::Bandcamp;  // a voice search asks the site again
    uint32_t serial = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        // The same mood and genre as before: go on from the place reached, so that the same words do not play the same songs.
        // (Bandcamp asks the site for another random choice instead.)
        if (source_ == Source::Audius && words.empty() && mood == mood_ && genre == genre_ && words_.empty()) {
            question.offset = saved_offset_;
            question.skip_played = true;
        }
        pending_.reset();
        serial = ++serial_;
        loading_ = true;
        failed_ = false;
        ++revision_;
    }
    Page page;
    const bool ok = LoadPage(question, &page);
    std::lock_guard<std::mutex> lock(mutex_);
    if (serial != serial_) return false;  // the screen asked for something else meanwhile
    loading_ = false;
    ++revision_;
    if (!ok) return false;
    ApplyLocked(question, std::move(page));
    *tracks = tracks_;
    return true;
}

void AudiusMusic::RebuildOrderLocked(int first) {
    order_.clear();
    for (int i = 0; i < static_cast<int>(tracks_.size()); ++i) order_.push_back(i);
    if (shuffle_) {
        std::minstd_rand rng(esp_random());  // a small state: callers have small stacks
        std::shuffle(order_.begin(), order_.end(), rng);
        if (first >= 0) {
            if (auto it = std::find(order_.begin(), order_.end(), first); it != order_.end()) std::iter_swap(order_.begin(), it);
        }
    }
    order_pos_ = -1;
    if (first >= 0) {
        const auto it = std::find(order_.begin(), order_.end(), first);
        if (it != order_.end()) order_pos_ = static_cast<int>(it - order_.begin());
    }
}

RadioStationInfo AudiusMusic::TakeLocked(size_t index) {
    const AudiusTrack& track = tracks_[index];
    const auto it = std::find(order_.begin(), order_.end(), static_cast<int>(index));
    order_pos_ = it == order_.end() ? -1 : static_cast<int>(it - order_.begin());
    if (std::find(played_.begin(), played_.end(), track.id) == played_.end()) {
        if (played_.size() >= kMaxPlayed) played_.erase(played_.begin());
        played_.push_back(track.id);
    }
    if (words_.empty() && source_ == Source::Audius) {  // the place reached: the next start goes on after this track
        const int place = shuffle_ ? offset_ : track.position + 1;
        if (place != saved_offset_) {
            saved_offset_ = place;
            SaveLocked();
        }
    }
    RadioStationInfo station;
    station.url_resolved = TrackUrl(track.id);
    station.name = track.title;
    station.artist = track.artist;
    station.codec = "mp3";
    station.bitrate = source_ == Source::Audius ? 320 : 128;
    station.online_track = true;
    station.duration_ms = track.duration_s * 1000;
    station.cover_url = track.cover_url;
    return station;
}

void AudiusMusic::Play(const RadioStationInfo& station) {
    std::string error;
    if (!MediaPlayer::GetInstance().PlayRadio(station, error)) ESP_LOGW(TAG, "play failed: %s", error.c_str());
}

void AudiusMusic::PlayId(const std::string& id) {
    RadioStationInfo station;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        size_t index = 0;
        while (index < tracks_.size() && tracks_[index].id != id) ++index;
        if (index >= tracks_.size()) return;
        BeginTryLocked();
        station = TakeLocked(index);
    }
    Play(station);
}

void AudiusMusic::PlayCurrent() {
    RadioStationInfo station;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (order_.empty()) return;
        BeginTryLocked();
        const int pos = order_pos_ >= 0 && order_pos_ < static_cast<int>(order_.size()) ? order_pos_ : 0;
        station = TakeLocked(static_cast<size_t>(order_[pos]));
    }
    Play(station);
}

void AudiusMusic::Skip(int delta) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        BeginTryLocked();
    }
    RadioStationInfo station;
    if (Neighbour(delta, MediaPlayer::GetInstance().SourceSequence(), &station)) Play(station);
}

bool AudiusMusic::Neighbour(int delta, uint64_t since, RadioStationInfo* station) {
    std::lock_guard<std::mutex> lock(mutex_);
    const int size = static_cast<int>(order_.size());
    if (size == 0) return false;
    int pos = order_pos_ < 0 ? (delta > 0 ? 0 : size - 1) : order_pos_ + delta;
    if (pos >= size) {
        if (!repeat_) {  // the following 10
            Job job;
            job.question = {words_, mood_, genre_, next_offset_};
            job.question.skip_played = true;
            job.play_first = true;
            job.since = since;
            SubmitLocked(std::move(job));
            return false;
        }
        if (shuffle_) {
            const int last = order_.back();
            RebuildOrderLocked(-1);
            if (size > 1 && order_.front() == last) std::swap(order_.front(), order_.back());
        }
        pos = 0;
    }
    if (pos < 0) pos = size - 1;
    *station = TakeLocked(static_cast<size_t>(order_[pos]));
    return true;
}

void AudiusMusic::BeginTryLocked() {
    failures_ = 0;
    if (unavailable_) {
        unavailable_ = false;
        ++revision_;
    }
}

void AudiusMusic::OnTrackEnded(bool played, uint64_t since) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        failures_ = played ? 0 : failures_ + 1;
        if (played && unavailable_) {
            unavailable_ = false;
            ++revision_;
        }
        if (failures_ >= kMaxFailures) {
            ESP_LOGW(TAG, "%d tracks in a row did not play: stopped", failures_);
            failures_ = 0;
            unavailable_ = true;  // the list shows it until the next try
            ++revision_;
            return;
        }
    }
    auto& media = MediaPlayer::GetInstance();
    if (since != media.SourceSequence()) return;  // the user chose something else or stopped
    RadioStationInfo station;
    if (Neighbour(1, since, &station)) media.ContinueOnline(station, since);
}

bool AudiusMusic::ShuffleEnabled() {
    std::lock_guard<std::mutex> lock(mutex_);
    return shuffle_;
}

bool AudiusMusic::RepeatEnabled() {
    std::lock_guard<std::mutex> lock(mutex_);
    return repeat_;
}

void AudiusMusic::ToggleShuffle() {
    std::lock_guard<std::mutex> lock(mutex_);
    shuffle_ = !shuffle_;
    const int current = order_pos_ >= 0 && order_pos_ < static_cast<int>(order_.size()) ? order_[order_pos_] : -1;
    RebuildOrderLocked(current);
    SaveLocked();
}

void AudiusMusic::ToggleRepeat() {
    std::lock_guard<std::mutex> lock(mutex_);
    repeat_ = !repeat_;
    SaveLocked();
}

#endif  // CONFIG_FNK_AUDIUS_MUSIC
