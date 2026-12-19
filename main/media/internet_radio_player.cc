// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "internet_radio_player.h"

#include "application.h"
#include "assets/lang_config.h"
#include "audio_codec.h"
#include "audio_service.h"
#include "audio_manager.h"
#include "audius_music.h"
#include "bandcamp_music.h"
#include "board.h"
#include "hls_source.h"
#include "media_audio_output.h"
#include "media_player.h"
#include "radio_memory_diag.h"
#include "system_info.h"

#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <decoder/impl/esp_aac_dec.h>
#include <decoder/impl/esp_mp3_dec.h>
#include <simple_dec/esp_audio_simple_dec.h>
#include <simple_dec/esp_audio_simple_dec_default.h>

#include <cctype>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#define TAG "InternetRadio"

namespace {
constexpr EventBits_t kStartupBitReady = (1 << 0);
constexpr EventBits_t kStartupBitFailed = (1 << 1);
constexpr int kMaxReconnectAttempts = 5;
constexpr int kReconnectDelayStepMs = 50;
// A connected stream must deliver its first bytes within this time.
constexpr int64_t kStartupDataTimeoutMs = 10000;
// Wi-Fi outages do not consume reconnect attempts for up to this long.
constexpr int kNetworkWaitMaxMs = 60000;

// 1 s, 2 s, 4 s, 8 s, 8 s ...
int ReconnectDelayMs(int attempt) {
    if (attempt <= 1) return 1000;
    if (attempt >= 4) return 8000;
    return 1000 << (attempt - 1);
}

bool IsWifiLinkUp() {
    wifi_ap_record_t ap_info = {};
    return esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK;
}
std::string ResolveRedirectUrl(const std::string& current_url, const std::string& location) {
    if (location.empty())
        return "";
    if (location.rfind("http://", 0) == 0 || location.rfind("https://", 0) == 0) {
        return location;
    }
    size_t scheme_end = current_url.find("://");
    if (scheme_end == std::string::npos)
        return location;

    size_t host_start = scheme_end + 3;
    size_t path_start = current_url.find('/', host_start);

    std::string origin;
    if (path_start == std::string::npos) {
        origin = current_url;
    } else {
        origin = current_url.substr(0, path_start);
    }

    if (location[0] == '/') {
        return origin + location;
    } else {
        size_t last_slash = current_url.rfind('/');
        if (last_slash != std::string::npos && last_slash >= host_start) {
            return current_url.substr(0, last_slash + 1) + location;
        } else {
            return origin + "/" + location;
        }
    }
}

esp_err_t HttpEventHandler(esp_http_client_event_t* evt) {
    if (evt->event_id == HTTP_EVENT_ON_HEADER) {
        if (evt->header_key && evt->header_value && evt->user_data) {
            if (strcasecmp(evt->header_key, "Location") == 0) {
                std::string* loc = static_cast<std::string*>(evt->user_data);
                *loc = evt->header_value;
            }
        }
    }
    return ESP_OK;
}

const char* GetWifiPsModeName(wifi_ps_type_t type) {
    switch (type) {
        case WIFI_PS_NONE:
            return "NONE (PERFORMANCE)";
        case WIFI_PS_MIN_MODEM:
            return "MIN_MODEM";
        case WIFI_PS_MAX_MODEM:
            return "MAX_MODEM (LOW_POWER)";
        default:
            return "UNKNOWN";
    }
}

void LogWifiPsStatus(const char* stage) {
    wifi_ps_type_t ps_type = WIFI_PS_NONE;
    if (esp_wifi_get_ps(&ps_type) == ESP_OK) {
        ESP_LOGI(TAG, "[WIFI_PS_DIAG] stage=%s mode=%d (%s)", stage, static_cast<int>(ps_type),
                 GetWifiPsModeName(ps_type));
    } else {
        ESP_LOGW(TAG, "[WIFI_PS_DIAG] stage=%s failed to get wifi ps mode", stage);
    }
}
}  // namespace

InternetRadioPlayer& InternetRadioPlayer::GetInstance() {
    static InternetRadioPlayer instance;
    return instance;
}

InternetRadioPlayer::InternetRadioPlayer() { startup_event_group_ = xEventGroupCreate(); }

InternetRadioPlayer::~InternetRadioPlayer() {
    Stop();
    if (startup_event_group_ != nullptr) {
        vEventGroupDelete(startup_event_group_);
        startup_event_group_ = nullptr;
    }
}

std::string InternetRadioPlayer::GetTitle() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return title_.empty() ? "Internet radio" : title_;
}

std::string InternetRadioPlayer::GetUrl() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return url_;
}

RadioStationInfo InternetRadioPlayer::GetCurrentStation() const {
    std::lock_guard<std::mutex> lock(mutex_);
    RadioStationInfo station = current_station_;
    if (station.online_track) {
        if (resume_snapshot_valid_) {
            station.resume_bytes = resume_snapshot_bytes_;
            station.resume_ms = resume_snapshot_ms_;
        } else {
            ComputeResumeLocked(station.resume_bytes, station.resume_ms);
        }
    }
    return station;
}

void InternetRadioPlayer::ComputeResumeLocked(uint64_t& bytes, uint32_t& ms) const {
    // Only what was actually heard counts: subtract the audio still buffered
    // (CBR MP3, so the buffered time converts to file bytes by the bitrate).
    const uint32_t buffered_ms = Application::GetInstance().GetAudioService().GetRadioBufferedMs();
    const uint64_t pushed_ms = pcm_pushed_us_.load() / 1000;
    ms = static_cast<uint32_t>(pushed_ms > buffered_ms ? pushed_ms - buffered_ms : 0);
    const uint64_t kbps = current_station_.bitrate > 0 ? current_station_.bitrate : 128;
    const uint64_t buffered_bytes = static_cast<uint64_t>(buffered_ms) * kbps / 8;
    const uint64_t received = bytes_received_.load();
    bytes = received > buffered_bytes ? received - buffered_bytes : 0;
}

uint32_t InternetRadioPlayer::GetPositionMs() const {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!current_station_.online_track) return 0;
        if (resume_snapshot_valid_) return resume_snapshot_ms_;
    }
    const uint32_t buffered_ms = Application::GetInstance().GetAudioService().GetRadioBufferedMs();
    const uint64_t pushed_ms = pcm_pushed_us_.load() / 1000;
    return static_cast<uint32_t>(pushed_ms > buffered_ms ? pushed_ms - buffered_ms : 0);
}

bool InternetRadioPlayer::Play(const RadioStationInfo& station) {
    std::string err_msg;
    return Play(station, err_msg);
}

bool InternetRadioPlayer::Play(const std::string& url, const std::string& title) {
    std::string err_msg;
    return Play(url, title, err_msg);
}

bool InternetRadioPlayer::Play(const std::string& url, const std::string& title,
                               std::string& err_msg) {
    RadioStationInfo station;
    station.url_resolved = url;
    station.name = title;
    return Play(station, err_msg);
}

bool InternetRadioPlayer::Play(const RadioStationInfo& station, std::string& err_msg,
                               std::function<void()> on_startup_ready,
                               std::function<void()> on_startup_failed, bool emit_failure_bip) {
    std::lock_guard<std::mutex> play_lock(play_mutex_);
    if (station.url_resolved.empty()) {
        err_msg = "Station URL is empty";
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        const bool same_uuid =
            !station.stationuuid.empty() && station.stationuuid == current_station_.stationuuid;
        const bool same_url = station.stationuuid.empty() && current_station_.stationuuid.empty() &&
                              station.url_resolved == current_station_.url_resolved;
        if ((playing_ || task_handle_.load() != nullptr) && (same_uuid || same_url)) {
            return true;
        }
    }
    if (playing_ || task_handle_.load() != nullptr || !cleanup_complete_.load()) {
        Stop();
    }

    SystemInfo::PrintRamSnapshot("RADIO_START");
    {
        std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
        if (playing_ || task_handle_.load() != nullptr || !cleanup_complete_.load()) {
            err_msg = "Radio is still stopping";
            return false;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        const uint64_t generation = generation_.fetch_add(1) + 1;
        active_generation_ = generation;
        current_station_ = station;
        resume_snapshot_valid_ = false;
        pcm_pushed_us_ = station.online_track ? static_cast<uint64_t>(station.resume_ms) * 1000 : 0;
        bytes_received_ = station.online_track ? station.resume_bytes : 0;
        url_ = station.url_resolved;
        title_ = station.name;
        startup_err_msg_.clear();
        reconnect_exhausted_ = false;
        emit_failure_bip_ = emit_failure_bip;
        auto* attempt = new AttemptContext{this, generation, std::move(on_startup_ready),
                                           std::move(on_startup_failed), emit_failure_bip};
        on_startup_ready_ = {};
        on_startup_failed_ = {};
        startup_ready_notified_ = false;
        stop_requested_ = false;
        reconnect_requested_ = false;
        paused_ = false;
        playing_ = true;
        cleanup_complete_ = false;
        initial_ready_ = false;
        ESP_LOGI(TAG, "Radio current:\nname=%s\nuuid=%s\ncodec=%s\nbitrate=%lu\ncountry=%s\nurl=%s",
                 current_station_.name.c_str(), current_station_.stationuuid.c_str(),
                 current_station_.codec.c_str(),
                 static_cast<unsigned long>(current_station_.bitrate),
                 current_station_.country.c_str(), current_station_.url_resolved.c_str());
        if (startup_event_group_ != nullptr) {
            xEventGroupClearBits(startup_event_group_, kStartupBitReady | kStartupBitFailed);
        }
        ESP_LOGI(TAG, "Radio stream startup: connecting");
        TaskHandle_t new_task_handle = nullptr;
        if (xTaskCreatePinnedToCoreWithCaps(TaskFunction, "InternetRadio", 6144, attempt, 3,
                                            &new_task_handle, 1,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            delete attempt;
            playing_ = false;
            task_handle_.store(nullptr);
            active_generation_ = 0;
            completed_generation_ = generation;
            cleanup_complete_ = true;
            err_msg = "Unable to create stream task";
            ESP_LOGE(TAG, "%s", err_msg.c_str());
            return false;
        }
        task_handle_.store(new_task_handle);
        // Mirrors IsActive(): Wi-Fi stays in PERFORMANCE until the worker
        // of this generation has exited.
        Board::SetMediaStreamingHold(true);
        return true;
    }
}

void InternetRadioPlayer::TogglePlayPause() {
    if (!playing_)
        return;
    paused_ = !paused_;
}

void InternetRadioPlayer::Stop() {
    Application::GetInstance().GetAudioService().CheckHeapIntegrity("stop_radio_begin");
    SystemInfo::PrintRamSnapshot("RADIO_STOP");
    uint64_t wait_generation = 0;
    TaskHandle_t task = nullptr;
    {
        std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
        if (!playing_ && task_handle_.load() == nullptr && cleanup_complete_.load()) {
            ESP_LOGI(TAG, "RADIO_STOP_FAST_NOOP");
            return;
        }
        {
            // Snapshot the heard position before the buffered audio is dropped.
            std::lock_guard<std::mutex> lock(mutex_);
            if (current_station_.online_track && !resume_snapshot_valid_) {
                ComputeResumeLocked(resume_snapshot_bytes_, resume_snapshot_ms_);
                resume_snapshot_valid_ = true;
            }
        }
        stop_requested_ = true;
        generation_.fetch_add(1);
        paused_ = false;
        wait_generation = active_generation_.load();
        task = task_handle_.load();
        if (startup_event_group_ != nullptr) {
            xEventGroupSetBits(startup_event_group_, kStartupBitFailed);
        }
        ESP_LOGI(TAG, "AUDIO_SOURCE_STOP_REQUEST source=radio generation=%llu",
                 static_cast<unsigned long long>(wait_generation));
    }
    // Remove only radio/SD PCM. A full decoder reset would also drop the wake
    // popup or the beginning of TTS when Stop() runs for a voice interaction.
    Application::GetInstance().GetAudioService().DiscardMediaPlayback("radio_stop");
    const bool playback_drained =
        Application::GetInstance().GetAudioService().WaitForMediaDrained(std::chrono::seconds(3));
    if (!playback_drained) {
        ESP_LOGE(TAG, "Radio stop timed out waiting for playback drain");
    }
    if (xTaskGetCurrentTaskHandle() != task) {
        for (int i = 0; completed_generation_.load() != wait_generation && i < 300; ++i)
            vTaskDelay(pdMS_TO_TICKS(10));
        if (completed_generation_.load() != wait_generation) {
            ESP_LOGW(TAG, "Radio stop timed out; cleanup still in progress");
        }
    }
    ESP_LOGI(TAG, "AUDIO_SOURCE_STOP_COMPLETE source=radio generation=%llu drained=%d",
             static_cast<unsigned long long>(wait_generation), playback_drained ? 1 : 0);
    Application::GetInstance().GetAudioService().CheckHeapIntegrity("stop_radio_end");
}

void InternetRadioPlayer::TaskFunction(void* arg) {
    auto* attempt = static_cast<AttemptContext*>(arg);
    auto* player = attempt->player;
    LogRadioMemory(TAG, "RADIO_TASK_START");
    player->StreamLoop(attempt);
    LogRadioMemory(TAG, "RADIO_STREAMLOOP_EXIT");
    const bool current_attempt = player->generation_.load() == attempt->generation;
    const bool reconnect_exhausted = current_attempt &&
        player->reconnect_exhausted_.exchange(false) && !player->stop_requested_;
    AudioManager::GetInstance().ReleaseAudioFocus(kAudioSourceInternetRadio);
    LogRadioMemory(TAG, "RADIO_TASK_AFTER_FOCUS_RELEASE");
    const bool startup_failed = current_attempt && !attempt->startup_ready_notified &&
                                !player->initial_ready_ && !player->stop_requested_;
    const bool startup_bip_failure = current_attempt && !player->initial_ready_ &&
                                     !player->stop_requested_;
    if ((startup_bip_failure && attempt->emit_failure_bip) || reconnect_exhausted) {
        Application::GetInstance().Schedule(
            []() { Application::GetInstance().PlaySound(Lang::Sounds::OGG_RADIO_ERROR); });
    }
    if (startup_failed && attempt->on_startup_failed)
        std::move(attempt->on_startup_failed)();
#if CONFIG_FNK_AUDIUS_MUSIC
    // A track of the Audius queue that ended (or failed) by itself: the next one follows.
    AudiusMusic* queue = nullptr;  // the list (Audius or Bandcamp) whose track it was
    uint64_t since = 0;
#endif
    {
        std::lock_guard<std::mutex> lifecycle_lock(player->lifecycle_mutex_);
        if (player->active_generation_.load() == attempt->generation) {
#if CONFIG_FNK_AUDIUS_MUSIC
            since = MediaPlayer::GetInstance().SourceSequence();  // before looking at the stop request
            if (current_attempt && !player->stop_requested_) {
                std::lock_guard<std::mutex> lock(player->mutex_);
                queue = AudiusMusic::ForTrack(player->current_station_);
            }
#endif
            player->playing_ = false;
            player->paused_ = false;
            player->task_handle_.store(nullptr);
            Board::SetMediaStreamingHold(false);
            // Restore low-power Wi-Fi only after Radio is no longer active. The
            // lifecycle lock prevents a new generation from starting here.
            if (Application::GetInstance().GetDeviceState() == kDeviceStateIdle) {
                Board::GetInstance().SetPowerSaveLevel(PowerSaveLevel::LOW_POWER);
                ESP_LOGI(TAG, "[WIFI_PS_RADIO] restored to LOW_POWER (MAX_MODEM)");
                LogWifiPsStatus("stopped");
            }
            player->completed_generation_ = attempt->generation;
            player->cleanup_complete_ = true;
        }
    }
#if CONFIG_FNK_AUDIUS_MUSIC
    if (queue != nullptr) {
        Application::GetInstance().Schedule([queue, played = attempt->track_ended, since]() {
            queue->OnTrackEnded(played, since);
        });
    }
#endif
    delete attempt;
    vTaskDeleteWithCaps(nullptr);
}

void InternetRadioPlayer::StreamLoop(AttemptContext* attempt) {
    auto wait_for_retry = [this](int delay_ms) {
        for (int elapsed_ms = 0; elapsed_ms < delay_ms && !stop_requested_; elapsed_ms += kReconnectDelayStepMs) {
            const int remaining_ms = delay_ms - elapsed_ms;
            vTaskDelay(pdMS_TO_TICKS(remaining_ms < kReconnectDelayStepMs ? remaining_ms
                                                                          : kReconnectDelayStepMs));
        }
        return !stop_requested_.load();
    };

    AudioManager::GetInstance().RequestAudioFocus(kAudioSourceInternetRadio);
    LogRadioMemory(TAG, "RADIO_BEFORE_BUFFERS");
    EnsureMp3DecoderRegistered();
    Board::GetInstance().SetPowerSaveLevel(PowerSaveLevel::PERFORMANCE);
    ESP_LOGI(TAG, "[WIFI_PS_RADIO] switched to PERFORMANCE (NONE)");
    auto* codec = Board::GetInstance().GetAudioCodec();
    uint32_t target_rate = codec ? codec->output_sample_rate() : 24000;
    if (target_rate == 0)
        target_rate = 24000;

    // Waits for the access point to come back after a Wi-Fi drop without
    // spending reconnect attempts. Returns false when stopping or timed out.
    auto wait_for_network = [this]() {
        int waited_ms = 0;
        while (!stop_requested_ && !IsWifiLinkUp() && waited_ms < kNetworkWaitMaxMs) {
            if (waited_ms == 0) {
                ESP_LOGW(TAG, "[RADIO_RECONNECT_WAIT_NETWORK] Wi-Fi link is down");
            }
            vTaskDelay(pdMS_TO_TICKS(250));
            waited_ms += 250;
        }
        if (waited_ms > 0 && IsWifiLinkUp()) {
            ESP_LOGI(TAG, "[RADIO_RECONNECT_NETWORK_BACK] waited=%d ms", waited_ms);
        }
        return !stop_requested_.load() && IsWifiLinkUp();
    };

    int reconnect_attempts = 0;
    bool finite = false;
    // Radio stations often serve a certificate of another name, so it is not checked; leaving the check out also leaves
    // the server name out of the TLS greeting (SNI), and Audius and its content nodes refuse such a connection.
    bool check_host_name = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        finite = current_station_.online_track;
#if CONFIG_FNK_AUDIUS_MUSIC
        check_host_name = AudiusMusic::IsAudiusTrack(current_station_) ||
                          BandcampMusic::IsBandcampTrack(current_station_);
#endif
    }
    bool track_ended = false;

    while (!stop_requested_ && !track_ended) {
        std::string current_url;
        std::string current_uuid;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            current_url = url_;
            current_uuid = current_station_.stationuuid;
        }
        // A finite file continues where it stopped (pause or dropped link).
        const uint64_t range_start = finite ? bytes_received_.load() : 0;

        if (initial_ready_) {
            if (!wait_for_network()) {
                if (!stop_requested_) {
                    reconnect_exhausted_ = true;
                    ESP_LOGE(TAG, "[RADIO_RECONNECT_EXHAUSTED] reason=network_unavailable");
                }
                break;
            }
            ++reconnect_attempts;
            ESP_LOGW(TAG, "[RADIO_RECONNECT_ATTEMPT] attempt=%d/%d uuid=%s url=%s",
                     reconnect_attempts, kMaxReconnectAttempts, current_uuid.c_str(),
                     current_url.c_str());
        }

        int status = -1;
        int redirect_count = 0;
        const int kMaxRedirects = 5;
        bool connect_success = false;
        esp_http_client_handle_t client = nullptr;
        bool no_stream = false;
#if CONFIG_FNK_AUDIUS_MUSIC
        // A Bandcamp track is the address of its page: the stream address is read from it now, for every connection
        // (the signed address expires, a pause may outlast it).
        if (finite && BandcampMusic::IsTrackPage(current_url)) {
            std::string stream_url;
            if (BandcampMusic::ResolveStream(current_url, &stream_url)) {
                current_url = stream_url;
            } else {
                no_stream = true;  // counted as a failed connection below
                ESP_LOGW(TAG, "[RADIO_HTTP_ERROR] no Bandcamp stream on %.96s", current_url.c_str());
            }
        }
#endif
        // A live .m3u8 station: HlsSource joins its transport stream segments into one byte stream for the TS decoder.
        const bool hls_mode = !finite && HlsSource::IsHlsUrl(current_url);
        std::unique_ptr<HlsSource> hls;
        // Fetching the next segment takes 1-2 s: an HLS station buffers up to 5 s (the start stays at the usual prebuffer).
        Application::GetInstance().GetAudioService().SetRadioBufferCapacityMs(hls_mode ? 5000 : 0);
        if (hls_mode) {
            hls = std::make_unique<HlsSource>([this]() { return stop_requested_.load(); });
            std::string hls_error;
            connect_success = hls->Open(current_url, hls_error);
            status = connect_success ? 200 : 0;
            if (!connect_success) {
                ESP_LOGW(TAG, "[RADIO_HTTP_ERROR] HLS open failed: %s url=%.96s", hls_error.c_str(), current_url.c_str());
            }
        }

        while (!hls_mode && !no_stream && redirect_count <= kMaxRedirects && !stop_requested_) {
            std::string redirect_location;
            esp_http_client_config_t config = {};
            config.url = current_url.c_str();
            config.method = HTTP_METHOD_GET;
            config.event_handler = HttpEventHandler;
            config.user_data = &redirect_location;
            config.timeout_ms = 2000;
            config.buffer_size = 4096;
#if CONFIG_FNK_AUDIUS_MUSIC
            // The request line holds the whole address; Audius redirects to a long signed one (509 bytes, more than the
            // default of 512 bytes leaves room for).
            config.buffer_size_tx = 2048;
#endif
            config.crt_bundle_attach = esp_crt_bundle_attach;
            config.skip_cert_common_name_check = !check_host_name;
            config.disable_auto_redirect = true;

            client = esp_http_client_init(&config);
            if (!client) {
                ESP_LOGE(TAG, "[RADIO_HTTP_ERROR] Failed to initialize HTTP client for %s",
                         current_url.c_str());
                break;
            }

            // Metadata interleaving is not MP3 data and would confuse the decoder.
            esp_http_client_set_header(client, "Icy-MetaData", "0");
            esp_http_client_set_header(client, "User-Agent", "xiaozhi-esp32-radio/1.0");
            if (range_start > 0) {
                char range[40];
                snprintf(range, sizeof(range), "bytes=%llu-",
                         static_cast<unsigned long long>(range_start));
                esp_http_client_set_header(client, "Range", range);
                ESP_LOGI(TAG, "[ONLINE_TRACK] resume Range: %s", range);
            }

            LogWifiPsStatus("before_connect");

            if (esp_http_client_open(client, 0) != ESP_OK) {
                ESP_LOGW(TAG, "[RADIO_HTTP_ERROR] Failed to open stream: %s", current_url.c_str());
                esp_http_client_cleanup(client);
                client = nullptr;
                break;
            }

            esp_http_client_fetch_headers(client);
            status = esp_http_client_get_status_code(client);

            if (status >= 300 && status < 400) {
                std::string new_url = ResolveRedirectUrl(current_url, redirect_location);

                ESP_LOGI(TAG, "[RADIO_REDIRECT] status=%d from=%s to=%s redirect=%d", status,
                         current_url.c_str(), new_url.c_str(), redirect_count + 1);

                esp_http_client_close(client);
                esp_http_client_cleanup(client);
                client = nullptr;

                if (new_url.empty()) {
                    ESP_LOGE(TAG, "[RADIO_HTTP_ERROR] Redirect Location header missing or invalid");
                    break;
                }

                redirect_count++;
                if (redirect_count > kMaxRedirects) {
                    ESP_LOGE(TAG, "[RADIO_HTTP_ERROR] Exceeded maximum redirects (%d)",
                             kMaxRedirects);
                    break;
                }

                current_url = new_url;
                continue;
            }

            if (status >= 200 && status < 300) {
                if (redirect_count > 0) {
                    ESP_LOGI(TAG, "[RADIO_REDIRECT] followed successfully to %s",
                             current_url.c_str());
                }
                connect_success = true;
            }
            break;
        }

        if ((!client && !hls_mode) || !connect_success || status < 200 || status >= 400) {
            if (client && status > 0) {
                // e.g. 503 from a stream server behind a redirect: otherwise the
                // track just ends without a trace in the log.
                ESP_LOGW(TAG, "[RADIO_HTTP_ERROR] status=%d url=%.96s", status, current_url.c_str());
            }
            if (client) {
                esp_http_client_close(client);
                esp_http_client_cleanup(client);
            }
            if (!initial_ready_) {
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (status >= 300 && status < 400) {
                        startup_err_msg_ = "HTTP " + std::to_string(status) + " redirect failed";
                    } else if (status > 0) {
                        startup_err_msg_ = "HTTP " + std::to_string(status);
                    } else {
                        startup_err_msg_ = "Connection failed";
                    }
                }
                if (startup_event_group_ != nullptr) {
                    xEventGroupSetBits(startup_event_group_, kStartupBitFailed);
                }
                break;
            }
            reconnect_count_++;
            if (reconnect_attempts >= kMaxReconnectAttempts) {
                reconnect_exhausted_ = true;
                ESP_LOGE(TAG, "[RADIO_RECONNECT_EXHAUSTED] attempts=%d/%d reason=connect_failed",
                         reconnect_attempts, kMaxReconnectAttempts);
                break;
            }
            if (!wait_for_retry(ReconnectDelayMs(reconnect_attempts))) {
                ESP_LOGI(TAG, "[RADIO_RECONNECT_ABORTED] reason=stop_requested attempts=%d",
                         reconnect_attempts);
                break;
            }
            continue;
        }

        if (range_start > 0 && status != 206) {
            // The server ignored the Range: do not replay the file from zero.
            ESP_LOGW(TAG, "[ONLINE_TRACK] Range ignored (status=%d); ending track", status);
            esp_http_client_close(client);
            esp_http_client_cleanup(client);
            if (!initial_ready_) {
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    startup_err_msg_ = "Resume not supported";
                }
                if (startup_event_group_ != nullptr) {
                    xEventGroupSetBits(startup_event_group_, kStartupBitFailed);
                }
            }
            break;
        }
        // Expected end of a finite file (0 when the length is unknown).
        const int64_t content_length = hls_mode ? 0 : esp_http_client_get_content_length(client);
        const uint64_t file_end =
            finite && content_length > 0 ? range_start + static_cast<uint64_t>(content_length) : 0;

        char* content_type = nullptr;
        if (!hls_mode) esp_http_client_get_header(client, "Content-Type", &content_type);
        ESP_LOGI(TAG, "Stream connected: status=%d content_type=%s", status,
                 content_type != nullptr ? content_type : "unknown");
        LogWifiPsStatus("connected");

        std::string st_codec;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            st_codec = current_station_.codec;
        }

        std::string st_codec_lower = st_codec;
        for (auto& c : st_codec_lower)
            c = std::tolower(static_cast<unsigned char>(c));

        std::string ct_lower = content_type != nullptr ? content_type : "";
        for (auto& c : ct_lower)
            c = std::tolower(static_cast<unsigned char>(c));

        bool is_aac = false;
        if (st_codec_lower.find("aac") != std::string::npos) {
            is_aac = true;
        } else if (st_codec_lower.find("mp3") != std::string::npos) {
            is_aac = false;
        } else {
            // Fallback for direct URL playback when station codec is empty or unknown
            if (ct_lower.find("audio/aac") != std::string::npos ||
                ct_lower.find("audio/aacp") != std::string::npos ||
                ct_lower.find("audio/x-aac") != std::string::npos ||
                ct_lower.find("aac") != std::string::npos) {
                is_aac = true;
            } else if (current_url.find(".aac") != std::string::npos) {
                is_aac = true;
            }
        }

        const char* const decoder_name = hls_mode ? "TS" : (is_aac ? "AAC" : "MP3");
        ESP_LOGI(TAG,
                 "Radio codec selection:\nstation_codec=%s\ncontent_type=%s\nselected_decoder=%s",
                 st_codec.empty() ? "unknown" : st_codec.c_str(),
                 content_type != nullptr ? content_type : "unknown", decoder_name);

        esp_aac_dec_cfg_t aac_cfg = ESP_AAC_DEC_CONFIG_DEFAULT();
        aac_cfg.aac_plus_enable = true;

        esp_audio_simple_dec_cfg_t dec_cfg = {};
        if (hls_mode) {
            dec_cfg.dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_TS;   // AAC or MP3 inside MPEG transport stream segments
        } else if (is_aac) {
            dec_cfg.dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_AAC;
            dec_cfg.dec_cfg = &aac_cfg;
            dec_cfg.cfg_size = sizeof(aac_cfg);
        } else {
            dec_cfg.dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_MP3;
        }

        esp_audio_simple_dec_handle_t decoder = nullptr;
        const esp_err_t decoder_error = esp_audio_simple_dec_open(&dec_cfg, &decoder);
        if (decoder_error != ESP_AUDIO_ERR_OK) {
            ESP_LOGE(TAG, "%s decoder open failed: %d", decoder_name,
                     static_cast<int>(decoder_error));
            if (client) {
                esp_http_client_close(client);
                esp_http_client_cleanup(client);
            }
            if (!initial_ready_) {
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    startup_err_msg_ = "Decoder open failed";
                }
                if (startup_event_group_ != nullptr) {
                    xEventGroupSetBits(startup_event_group_, kStartupBitFailed);
                }
                break;
            }
            reconnect_count_++;
            if (reconnect_attempts >= kMaxReconnectAttempts) {
                reconnect_exhausted_ = true;
                ESP_LOGE(TAG, "[RADIO_RECONNECT_EXHAUSTED] attempts=%d/%d reason=decoder_open",
                         reconnect_attempts, kMaxReconnectAttempts);
                break;
            }
            if (!wait_for_retry(ReconnectDelayMs(reconnect_attempts))) {
                ESP_LOGI(TAG, "[RADIO_RECONNECT_ABORTED] reason=stop_requested attempts=%d",
                         reconnect_attempts);
            }
            continue;
        }
        const uint32_t stream_generation = BeginMediaPcmStream();
        // Scratch buffers live in PSRAM; internal RAM is reserved for DMA,
        // Wi-Fi and the voice path.
        std::vector<uint8_t, PsramAllocator<uint8_t>> in(2048);
        constexpr size_t kMaxDecodedFrameBytes = 256 * 1024;
        std::vector<uint8_t, PsramAllocator<uint8_t>> out(16384);
        std::vector<uint8_t, PsramAllocator<uint8_t>> pending(in.size() * 4);
        const int64_t stream_open_ms = esp_timer_get_time() / 1000;
        bool startup_failed = false;
        LogRadioMemory(TAG, "RADIO_AFTER_BUFFERS");
        size_t pending_len = 0;
        bool first_read_logged = false;
        int hls_decode_log = hls_mode ? 40 : 0;   // the first decoder calls of an HLS station are logged
        bool first_frame_logged = false;
        bool reconnect_success_logged = false;
        bool invalid_info_logged = false;
        int64_t last_radio_log_time = 0;
        while (!stop_requested_) {
            if (initial_ready_ &&
                (paused_ || IsVoiceAudioState(Application::GetInstance().GetDeviceState()))) {
                vTaskDelay(pdMS_TO_TICKS(100));
                continue;
            }
            int64_t now = esp_timer_get_time();
            if (now - last_radio_log_time >= 5000000) {
                last_radio_log_time = now;
                LogWifiPsStatus("playing_periodic");
                uint32_t buf_ms = Application::GetInstance().GetAudioService().GetRadioBufferedMs();
                size_t queue_len = Application::GetInstance().GetAudioService().GetRadioQueueSize();
                ESP_LOGI(
                    TAG,
                    "[RADIO] buffer=%lu ms queue=%u underruns=%lu reconnects=%lu dec_err=%lu "
                    "status=%s",
                    (unsigned long)buf_ms, (unsigned)queue_len,
                    (unsigned long)underrun_count_.load(), (unsigned long)reconnect_count_.load(),
                    (unsigned long)decoder_error_count_.load(), paused_ ? "PAUSED" : "PLAYING");
            }
            int64_t t_read_start = esp_timer_get_time();
            int read = hls_mode ? hls->Read(in.data(), in.size())
                                : esp_http_client_read(client, reinterpret_cast<char*>(in.data()), in.size());
            int64_t t_read_dur_ms = (esp_timer_get_time() - t_read_start) / 1000;
            if (t_read_dur_ms > 250) {
                ESP_LOGW(TAG, "[RADIO_HTTP_GAP] read_time=%lld ms bytes=%d", t_read_dur_ms, read);
            }
            if (finite && initial_ready_ && read <= 0 &&
                ((read == 0 && esp_http_client_is_complete_data_received(client)) ||
                 (file_end > 0 && bytes_received_.load() >= file_end))) {
                ESP_LOGI(TAG, "[ONLINE_TRACK] end of file bytes=%llu",
                         static_cast<unsigned long long>(bytes_received_.load()));
                track_ended = true;
                break;
            }
            if (read <= 0) {
                if (!initial_ready_) {
                    // read < 0 is a socket error; read == 0 with a finished
                    // body means the server closed the stream. Otherwise wait,
                    // but never longer than the startup timeout.
                    const bool closed = read < 0 || (!hls_mode && esp_http_client_is_complete_data_received(client));
                    const bool timed_out =
                        esp_timer_get_time() / 1000 - stream_open_ms > kStartupDataTimeoutMs;
                    if (closed || timed_out) {
                        ESP_LOGW(TAG, "[RADIO_STARTUP_FAILED] reason=%s read=%d",
                                 closed ? "stream_closed" : "no_data_timeout", read);
                        {
                            std::lock_guard<std::mutex> lock(mutex_);
                            startup_err_msg_ = closed ? "Stream closed" : "No stream data";
                        }
                        if (startup_event_group_ != nullptr) {
                            xEventGroupSetBits(startup_event_group_, kStartupBitFailed);
                        }
                        startup_failed = true;
                        break;
                    }
                    ESP_LOGD(TAG, "Waiting for initial stream data... (read=%d)", read);
                    vTaskDelay(pdMS_TO_TICKS(50));
                    continue;
                }
                ESP_LOGW(TAG, "[RADIO_HTTP_ERROR] read returned %d", read);
                reconnect_count_++;
                break;
            }
            bytes_received_ += static_cast<uint64_t>(read);
            if (!initial_ready_) {
                initial_ready_ = true;
                LogRadioMemory(TAG, "RADIO_INITIAL_READY");
                if (startup_event_group_ != nullptr) {
                    xEventGroupSetBits(startup_event_group_, kStartupBitReady);
                }
            }
            if (!first_read_logged) {
                ESP_LOGI(TAG, "Received first stream data: bytes=%d", read);
                first_read_logged = true;
            }
            if (pending_len + static_cast<size_t>(read) > pending.size()) {
                ESP_LOGW(TAG, "%s decoder made no progress; reconnecting", decoder_name);
                reconnect_count_++;
                break;
            }
            std::memcpy(pending.data() + pending_len, in.data(), read);
            pending_len += read;
            size_t consumed_total = 0;
            esp_audio_simple_dec_raw_t raw = {};
            raw.buffer = pending.data();
            raw.len = pending_len;
            int idle_decode_calls = 0;
            while (raw.len > 0 && !stop_requested_ && !reconnect_requested_) {
                esp_audio_simple_dec_out_t frame = {};
                frame.buffer = out.data();
                frame.len = out.size();
                int64_t t_dec_start = esp_timer_get_time();
                esp_err_t result = esp_audio_simple_dec_process(decoder, &raw, &frame);
                if (hls_decode_log > 0) {
                    --hls_decode_log;
                    ESP_LOGI(TAG, "[HLS_DEC] result=%d input=%u consumed=%u decoded=%u", static_cast<int>(result),
                             static_cast<unsigned>(raw.len), static_cast<unsigned>(raw.consumed),
                             static_cast<unsigned>(frame.decoded_size));
                }
                int64_t t_dec_dur_ms = (esp_timer_get_time() - t_dec_start) / 1000;
                if (t_dec_dur_ms > 30) {
                    ESP_LOGW(TAG, "[RADIO_DEC_GAP] decode_time=%lld ms decoded_bytes=%d",
                             t_dec_dur_ms, frame.decoded_size);
                }
                if (result == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH) {
                    const size_t new_size =
                        frame.needed_size > out.size() ? frame.needed_size : out.size() * 2;
                    if (new_size <= out.size() || new_size > kMaxDecodedFrameBytes) {
                        ESP_LOGE(TAG, "%s decoder requested invalid output size=%u current=%u",
                                 decoder_name, static_cast<unsigned>(new_size),
                                 static_cast<unsigned>(out.size()));
                        reconnect_count_++;
                        break;
                    }
                    out.resize(new_size);
                    continue;
                }
                if (raw.consumed > raw.len) {
                    ESP_LOGE(TAG, "%s decoder returned invalid consumed=%u input=%u",
                             decoder_name, static_cast<unsigned>(raw.consumed),
                             static_cast<unsigned>(raw.len));
                    reconnect_count_++;
                    break;
                }
                if (result != ESP_AUDIO_ERR_OK) {
                    decoder_error_count_++;
                    ESP_LOGW(TAG, "%s decode failed: ret=%d consumed=%u input=%u",
                             decoder_name, static_cast<int>(result),
                             static_cast<unsigned>(raw.consumed), static_cast<unsigned>(raw.len));
                    break;
                }
                if (frame.decoded_size > 0 && (frame.decoded_size & 1U) == 0) {
                    esp_audio_simple_dec_info_t info = {};
                    if (esp_audio_simple_dec_get_info(decoder, &info) == ESP_AUDIO_ERR_OK &&
                        info.sample_rate > 0 && info.bits_per_sample == 16 &&
                        (info.channel == 1 || info.channel == 2) &&
                        frame.decoded_size <= out.size()) {
                        if (!first_frame_logged) {
                            ESP_LOGI(
                                TAG,
                                "First %s frame decoded: rate=%lu channels=%lu bits=%lu bytes=%d",
                                decoder_name,
                                static_cast<unsigned long>(info.sample_rate),
                                static_cast<unsigned long>(info.channel),
                                static_cast<unsigned long>(info.bits_per_sample),
                                static_cast<int>(frame.decoded_size));
                            first_frame_logged = true;
                            SystemInfo::PrintRamSnapshot("RADIO_PLAYING");
                        }
                        PushMediaPcm(codec, reinterpret_cast<const int16_t*>(out.data()),
                                     frame.decoded_size / 2, info.channel, info.sample_rate,
                                     target_rate, true, stream_generation);
                        if (finite) {
                            pcm_pushed_us_ += static_cast<uint64_t>(frame.decoded_size) / 2 /
                                              info.channel * 1000000ULL / info.sample_rate;
                        }
                        if (reconnect_attempts > 0 && !reconnect_success_logged) {
                            ESP_LOGI(TAG, "[RADIO_RECONNECT_SUCCESS] attempt=%d/%d",
                                     reconnect_attempts, kMaxReconnectAttempts);
                            reconnect_attempts = 0;
                            reconnect_success_logged = true;
                        }
                        if (!attempt->startup_ready_notified && !stop_requested_ &&
                            Application::GetInstance().GetAudioService().IsRadioPrebufferReady(
                                stream_generation)) {
                            attempt->startup_ready_notified = true;
                            if (attempt->on_startup_ready)
                                std::move(attempt->on_startup_ready)();
                        }
                    } else if (!invalid_info_logged) {
                        ESP_LOGW(TAG,
                                 "Decoded frame has unsupported audio info: rate=%lu channels=%lu "
                                 "bits=%lu bytes=%d buffer=%u",
                                 static_cast<unsigned long>(info.sample_rate),
                                 static_cast<unsigned long>(info.channel),
                                 static_cast<unsigned long>(info.bits_per_sample),
                                 static_cast<int>(frame.decoded_size),
                                 static_cast<unsigned>(out.size()));
                        invalid_info_logged = true;
                    }
                } else if (frame.decoded_size > 0 && !invalid_info_logged) {
                    ESP_LOGW(TAG, "%s decoder returned odd PCM byte count=%d",
                             decoder_name, static_cast<int>(frame.decoded_size));
                    invalid_info_logged = true;
                }
                if (!hls_mode) {
                    if (raw.consumed == 0)
                        break;
                } else if (raw.consumed == 0 && frame.decoded_size == 0) {
                    // The TS decoder (as in the Espressif example) moves its inner state in some calls that
                    // take nothing and give nothing: call again with the same input, but not for ever.
                    if (++idle_decode_calls >= 16) break;
                } else {
                    idle_decode_calls = 0;
                }
                consumed_total += raw.consumed;
                raw.buffer += raw.consumed;
                raw.len -= raw.consumed;
                raw.consumed = 0;
            }
            if (consumed_total > 0) {
                std::memmove(pending.data(), pending.data() + consumed_total,
                             pending_len - consumed_total);
                pending_len -= consumed_total;
            }
        }
        esp_audio_simple_dec_close(decoder);
        if (client) {
            esp_http_client_close(client);
            esp_http_client_cleanup(client);
        }
        hls.reset();
        if (!attempt->startup_ready_notified && !stop_requested_) {
            Application::GetInstance().GetAudioService().DiscardRadioPrebuffer();
        }
        if (startup_failed) {
            // Startup never produced audio: report failure instead of
            // reconnecting forever (initial failures do not count attempts).
            break;
        }
        if (track_ended) {
            // Let the buffered tail play, then finish without reconnecting.
            auto& audio = Application::GetInstance().GetAudioService();
            for (int i = 0; i < 60 && !stop_requested_; ++i) {
                if (audio.WaitForMediaDrained(std::chrono::milliseconds(500))) break;
            }
            ESP_LOGI(TAG, "[ONLINE_TRACK] finished");
            attempt->track_ended = !stop_requested_;
            break;
        }
        if (reconnect_requested_) {
            reconnect_count_++;
        }
        reconnect_requested_ = false;
        if (!stop_requested_) {
            if (reconnect_attempts >= kMaxReconnectAttempts) {
                reconnect_exhausted_ = true;
                ESP_LOGE(TAG, "[RADIO_RECONNECT_EXHAUSTED] attempts=%d/%d reason=stream_failed",
                         reconnect_attempts, kMaxReconnectAttempts);
                break;
            }
            if (!wait_for_retry(ReconnectDelayMs(reconnect_attempts))) {
                ESP_LOGI(TAG, "[RADIO_RECONNECT_ABORTED] reason=stop_requested attempts=%d",
                         reconnect_attempts);
                break;
            }
        }
    }
    // Stop() already discarded queued media. A natural stream end may let the
    // remaining buffer play out; an aborted startup drops its partial buffer.
    // Never reset the shared decoder here: this worker can exit up to one HTTP
    // read timeout after Stop(), when a voice turn may already be playing.
    if (stop_requested_ && active_generation_.load() == attempt->generation) {
        Application::GetInstance().GetAudioService().DiscardRadioPrebuffer();
    }
}
