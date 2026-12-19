// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "hls_source.h"

#include <esp_crt_bundle.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>

#define TAG "HlsSource"

namespace {
constexpr size_t kMaxPlaylistBytes = 24 * 1024;
constexpr int kPlaylistTimeoutMs = 8000;
constexpr int kSegmentTimeoutMs = 4000;
constexpr int kSegmentsBehindLive = 2;   // start this many segments before the end of the list
constexpr int kMaxPlaylistFailures = 3;  // then the master playlist is read again (its session may have ended)
constexpr int64_t kNoProgressLimitMs = 20000;

int64_t NowMs() { return esp_timer_get_time() / 1000; }

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string PathOf(const std::string& url) {
    const size_t end = url.find_first_of("?#");
    return end == std::string::npos ? url : url.substr(0, end);
}

// "http://host:port" of an address
std::string OriginOf(const std::string& url) {
    const size_t scheme = url.find("://");
    if (scheme == std::string::npos) return "";
    const size_t slash = url.find('/', scheme + 3);
    return slash == std::string::npos ? PathOf(url) : url.substr(0, slash);
}

std::string ResolveUrl(const std::string& base, const std::string& reference) {
    if (reference.rfind("http://", 0) == 0 || reference.rfind("https://", 0) == 0) return reference;
    if (reference.rfind("//", 0) == 0) return base.substr(0, base.find("://") + 1) + reference;
    if (!reference.empty() && reference[0] == '/') return OriginOf(base) + reference;
    const std::string path = PathOf(base);
    const size_t slash = path.find_last_of('/');
    const size_t scheme = path.find("://");
    if (slash == std::string::npos || (scheme != std::string::npos && slash < scheme + 3)) return path + "/" + reference;
    return path.substr(0, slash + 1) + reference;
}

std::string TrimLine(const std::string& line) {
    size_t end = line.size();
    while (end > 0 && (line[end - 1] == '\r' || line[end - 1] == ' ' || line[end - 1] == '\t')) --end;
    size_t begin = 0;
    while (begin < end && (line[begin] == ' ' || line[begin] == '\t')) ++begin;
    return line.substr(begin, end - begin);
}

void Delay(int ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }
}  // namespace

HlsSource::HlsSource(StopFunction stop) : stop_(std::move(stop)) {}

HlsSource::~HlsSource() { Close(); }

bool HlsSource::IsHlsUrl(const std::string& url) {
    const std::string path = Lower(PathOf(url));
    return path.size() > 5 && path.compare(path.size() - 5, 5, ".m3u8") == 0;
}

bool HlsSource::FetchText(const std::string& url, std::string& body, std::string& error) {
    esp_http_client_config_t config = {};
    config.url = url.c_str();
    config.method = HTTP_METHOD_GET;
    config.timeout_ms = kPlaylistTimeoutMs;
    config.buffer_size = 2048;
    config.buffer_size_tx = 1536;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == nullptr) {
        error = "HTTP client";
        return false;
    }
    esp_http_client_set_header(client, "User-Agent", "xiaozhi-esp32-radio/1.0");
    esp_http_client_set_header(client, "Accept", "*/*");
    bool ok = false;
    if (esp_http_client_open(client, 0) != ESP_OK) {
        error = "Connection failed";
    } else {
        esp_http_client_fetch_headers(client);
        const int status = esp_http_client_get_status_code(client);
        if (status != 200) {
            error = "HTTP " + std::to_string(status);
        } else {
            body.clear();
            char chunk[1024];
            for (;;) {
                if (Stopped()) {
                    error = "Stopped";
                    break;
                }
                const int count = esp_http_client_read(client, chunk, sizeof(chunk));
                if (count > 0) {
                    if (body.size() + static_cast<size_t>(count) > kMaxPlaylistBytes) {
                        error = "Playlist too large";
                        break;
                    }
                    body.append(chunk, static_cast<size_t>(count));
                } else if (count == 0 || esp_http_client_is_complete_data_received(client)) {
                    ok = true;
                    break;
                } else if (count != -ESP_ERR_HTTP_EAGAIN) {
                    error = "Playlist read failed";
                    break;
                }
            }
            if (ok) {
                // the address after redirects: the segment addresses are relative to it
                char final_url[512];
                if (esp_http_client_get_url(client, final_url, sizeof(final_url)) == ESP_OK && final_url[0] != '\0') {
                    last_final_url_ = final_url;
                }
            }
        }
    }
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return ok;
}

bool HlsSource::ResolveMaster(std::string& error) {
    std::string text;
    last_final_url_.clear();
    if (!FetchText(master_url_, text, error)) return false;
    const std::string base = last_final_url_.empty() ? master_url_ : last_final_url_;
    if (text.find("#EXTM3U") == std::string::npos) {
        error = "Not a playlist";
        return false;
    }
    if (text.find("#EXT-X-STREAM-INF") == std::string::npos) {
        media_url_ = base;  // it already is a media playlist
        return true;
    }
    // the variant with the smallest bandwidth: the least data for the chip
    uint64_t best = UINT64_MAX;
    std::string best_url;
    uint64_t pending = UINT64_MAX;
    bool expect_uri = false;
    size_t position = 0;
    while (position <= text.size()) {
        size_t end = text.find('\n', position);
        if (end == std::string::npos) end = text.size();
        const std::string line = TrimLine(text.substr(position, end - position));
        position = end + 1;
        if (line.empty()) continue;
        if (line.rfind("#EXT-X-STREAM-INF", 0) == 0) {
            const size_t bandwidth = line.find("BANDWIDTH=");
            pending = bandwidth == std::string::npos ? UINT64_MAX - 1 : strtoull(line.c_str() + bandwidth + 10, nullptr, 10);
            expect_uri = true;
        } else if (line[0] != '#' && expect_uri) {
            if (pending < best || best_url.empty()) {
                best = pending;
                best_url = ResolveUrl(base, line);
            }
            expect_uri = false;
        }
    }
    if (best_url.empty()) {
        error = "No stream in the playlist";
        return false;
    }
    media_url_ = best_url;
    return true;
}

bool HlsSource::LoadMediaPlaylist(std::string& error) {
    std::string text;
    last_final_url_.clear();
    if (!FetchText(media_url_, text, error)) return false;
    const std::string base = last_final_url_.empty() ? media_url_ : last_final_url_;
    if (text.find("#EXTM3U") == std::string::npos) {
        error = "Not a playlist";
        return false;
    }
    std::vector<Segment> segments;
    uint64_t sequence = 0;
    uint32_t target_ms = target_ms_;
    bool have_extinf = false;
    size_t position = 0;
    while (position <= text.size()) {
        size_t end = text.find('\n', position);
        if (end == std::string::npos) end = text.size();
        const std::string line = TrimLine(text.substr(position, end - position));
        position = end + 1;
        if (line.empty()) continue;
        if (line.rfind("#EXT-X-MEDIA-SEQUENCE:", 0) == 0) {
            sequence = strtoull(line.c_str() + 22, nullptr, 10);
        } else if (line.rfind("#EXT-X-TARGETDURATION:", 0) == 0) {
            const long seconds = strtol(line.c_str() + 22, nullptr, 10);
            if (seconds > 0 && seconds < 60) target_ms = static_cast<uint32_t>(seconds) * 1000;
        } else if (line.rfind("#EXT-X-KEY:", 0) == 0 && line.find("METHOD=NONE") == std::string::npos) {
            error = "Encrypted stream";
            return false;
        } else if (line.rfind("#EXT-X-MAP:", 0) == 0) {
            error = "fMP4 stream";
            return false;
        } else if (line.rfind("#EXTINF:", 0) == 0) {
            have_extinf = true;
        } else if (line[0] != '#' && have_extinf) {
            segments.push_back({sequence + segments.size(), ResolveUrl(base, line)});
            have_extinf = false;
        }
    }
    if (segments.empty()) {
        error = "No segments";
        return false;
    }
    segments_ = std::move(segments);
    target_ms_ = target_ms;
    last_fetch_ms_ = NowMs();
    return true;
}

bool HlsSource::Open(const std::string& url, std::string& error) {
    Close();
    master_url_ = url;
    if (!ResolveMaster(error) || !LoadMediaPlaylist(error)) return false;
    const uint64_t last = segments_.back().sequence;
    const uint64_t first = segments_.front().sequence;
    next_sequence_ = last >= first + kSegmentsBehindLive ? last - kSegmentsBehindLive + 1 : first;
    last_progress_ms_ = NowMs();
    playlist_failures_ = 0;
    started_ = true;
    ESP_LOGI(TAG, "HLS start: segments=%d first=%llu next=%llu target=%u ms", static_cast<int>(segments_.size()),
             static_cast<unsigned long long>(first), static_cast<unsigned long long>(next_sequence_),
             static_cast<unsigned>(target_ms_));
    return true;
}

bool HlsSource::OpenSegment(const Segment& segment) {
    esp_http_client_config_t config = {};
    config.url = segment.url.c_str();
    config.method = HTTP_METHOD_GET;
    config.timeout_ms = kSegmentTimeoutMs;
    config.buffer_size = 2048;
    config.buffer_size_tx = 1536;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    segment_ = esp_http_client_init(&config);
    if (segment_ == nullptr) return false;
    esp_http_client_set_header(segment_, "User-Agent", "xiaozhi-esp32-radio/1.0");
    if (esp_http_client_open(segment_, 0) != ESP_OK) {
        CloseSegment();
        return false;
    }
    esp_http_client_fetch_headers(segment_);
    const int status = esp_http_client_get_status_code(segment_);
    if (status != 200) {
        ESP_LOGW(TAG, "segment %llu: HTTP %d", static_cast<unsigned long long>(segment.sequence), status);
        CloseSegment();
        return false;
    }
    return true;
}

void HlsSource::CloseSegment() {
    if (segment_ == nullptr) return;
    esp_http_client_close(segment_);
    esp_http_client_cleanup(segment_);
    segment_ = nullptr;
}

void HlsSource::Close() {
    CloseSegment();
    segments_.clear();
    started_ = false;
}

int HlsSource::Read(uint8_t* buffer, size_t size) {
    if (!started_) return -1;
    while (!Stopped()) {
        if (segment_ != nullptr) {
            const int count = esp_http_client_read(segment_, reinterpret_cast<char*>(buffer), static_cast<int>(size));
            if (count > 0) {
                last_progress_ms_ = NowMs();
                return count;
            }
            if (count == 0 || esp_http_client_is_complete_data_received(segment_)) {
                CloseSegment();   // the segment is done: the next one follows
                ++next_sequence_;
                continue;
            }
            if (count == -ESP_ERR_HTTP_EAGAIN) {
                if (NowMs() - last_progress_ms_ > kNoProgressLimitMs) return -1;
                continue;
            }
            ESP_LOGW(TAG, "segment read failed (%d); skipped", count);
            CloseSegment();
            ++next_sequence_;
            continue;
        }
        // the next segment of the list
        auto found = std::find_if(segments_.begin(), segments_.end(),
                                  [&](const Segment& s) { return s.sequence == next_sequence_; });
        if (found != segments_.end()) {
            if (OpenSegment(*found)) continue;
            ++next_sequence_;  // this one cannot be had: go on with the next
            if (NowMs() - last_progress_ms_ > kNoProgressLimitMs) return -1;
            continue;
        }
        if (!segments_.empty() && next_sequence_ < segments_.front().sequence) {
            next_sequence_ = segments_.front().sequence;   // too slow: the old ones have left the list
            continue;
        }
        // the list is exhausted: ask for a fresh one every half target duration
        const int64_t wait_ms = std::max<int64_t>(500, target_ms_ / 2) - (NowMs() - last_fetch_ms_);
        if (wait_ms > 0) {
            Delay(static_cast<int>(std::min<int64_t>(wait_ms, 100)));
        } else {
            std::string error;
            if (LoadMediaPlaylist(error)) {
                playlist_failures_ = 0;
            } else {
                last_fetch_ms_ = NowMs();
                ESP_LOGW(TAG, "playlist: %s", error.c_str());
                if (error == "Encrypted stream" || error == "fMP4 stream") return -1;
                if (++playlist_failures_ >= kMaxPlaylistFailures) {
                    playlist_failures_ = 0;
                    // the session of the address may have ended: start again from the master playlist
                    std::string again;
                    if (ResolveMaster(again) && LoadMediaPlaylist(again)) {
                        next_sequence_ = segments_.back().sequence >= segments_.front().sequence + kSegmentsBehindLive
                                             ? segments_.back().sequence - kSegmentsBehindLive + 1
                                             : segments_.front().sequence;
                    }
                }
            }
        }
        if (NowMs() - last_progress_ms_ > kNoProgressLimitMs) {
            ESP_LOGW(TAG, "no new segment for %lld ms", static_cast<long long>(NowMs() - last_progress_ms_));
            return -1;
        }
    }
    return -1;
}
