// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "bandcamp_music.h"

#if CONFIG_FNK_AUDIUS_MUSIC

#include "audio_service.h"

#include <cJSON.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_log.h>

#include <algorithm>
#include <cstring>
#include <memory>

#define TAG "Bandcamp"

namespace {

constexpr size_t kMaxSearchBytes = 128 * 1024;
constexpr size_t kMaxPageBytes = 512 * 1024;
constexpr size_t kMaxTracks = 50;
constexpr char kUserAgent[] = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36";

using Body = std::vector<char, PsramAllocator<char>>;

struct HttpContext {
    Body* body;
    size_t limit;
    bool overflow;
};

esp_err_t HttpEventHandler(esp_http_client_event_t* event) {
    if (event->event_id != HTTP_EVENT_ON_DATA || event->data_len <= 0) return ESP_OK;
    auto* context = static_cast<HttpContext*>(event->user_data);
    if (context->body->size() + static_cast<size_t>(event->data_len) > context->limit) {
        context->overflow = true;
        return ESP_FAIL;
    }
    const char* data = static_cast<const char*>(event->data);
    context->body->insert(context->body->end(), data, data + event->data_len);
    return ESP_OK;
}

// One request; the body goes to |body|. |post| not empty: a POST with that JSON.
bool Request(const std::string& url, const std::string& post, size_t limit, Body* body) {
    HttpContext context{body, limit, false};
    esp_http_client_config_t config = {};
    config.url = url.c_str();
    config.method = post.empty() ? HTTP_METHOD_GET : HTTP_METHOD_POST;
    config.timeout_ms = 10000;
    config.buffer_size = 4096;
    config.buffer_size_tx = 2048;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.event_handler = HttpEventHandler;
    config.user_data = &context;
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == nullptr) return false;
    esp_http_client_set_header(client, "User-Agent", kUserAgent);
    esp_http_client_set_header(client, "Accept-Encoding", "identity");
    if (post.empty()) {
        esp_http_client_set_header(client, "Accept", "text/html,application/xhtml+xml");
    } else {
        esp_http_client_set_header(client, "Accept", "application/json");
        esp_http_client_set_header(client, "Content-Type", "application/json");
        esp_http_client_set_post_field(client, post.c_str(), static_cast<int>(post.size()));
    }
    const esp_err_t err = esp_http_client_perform(client);
    const int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    ESP_LOGI(TAG, "BANDCAMP_%s status=%d err=%s bytes=%u", post.empty() ? "PAGE" : "SEARCH", status,
             esp_err_to_name(err), static_cast<unsigned>(body->size()));
    return !context.overflow && err == ESP_OK && status == 200 && !body->empty();
}

const char* Text(const cJSON* item, const char* name) {
    const cJSON* value = cJSON_GetObjectItem(item, name);
    return cJSON_IsString(value) && value->valuestring[0] != '\0' ? value->valuestring : nullptr;
}

}  // namespace

namespace BandcampMusic {

bool SearchTracks(const std::string& words, std::vector<AudiusTrack>* tracks) {
    tracks->clear();
    const std::vector<std::string> wanted = MusicNameWords(words);
    if (wanted.empty()) return false;
    std::string payload;
    {
        std::unique_ptr<cJSON, decltype(&cJSON_Delete)> request(cJSON_CreateObject(), &cJSON_Delete);
        cJSON_AddStringToObject(request.get(), "search_text", words.c_str());
        cJSON_AddStringToObject(request.get(), "search_filter", "t");
        cJSON_AddNullToObject(request.get(), "fan_id");
        cJSON_AddBoolToObject(request.get(), "full_page", false);
        char* printed = cJSON_PrintUnformatted(request.get());
        if (printed == nullptr) return false;
        payload = printed;
        cJSON_free(printed);
    }
    Body body;
    body.reserve(32 * 1024);
    if (!Request("https://bandcamp.com/api/bcsearch_public_api/1/autocomplete_elastic", payload, kMaxSearchBytes,
                 &body))
        return false;
    body.push_back('\0');
    std::unique_ptr<cJSON, decltype(&cJSON_Delete)> root(cJSON_Parse(body.data()), &cJSON_Delete);
    if (root == nullptr) return false;
    const cJSON* results = cJSON_GetObjectItem(cJSON_GetObjectItem(root.get(), "auto"), "results");
    if (!cJSON_IsArray(results)) return false;

    std::vector<std::string> seen;
    for (const cJSON* item = results->child; item != nullptr && tracks->size() < kMaxTracks; item = item->next) {
        const char* type = Text(item, "type");
        const char* url = Text(item, "item_url_path");
        const char* name = Text(item, "name");
        const char* band = Text(item, "band_name");
        if (type == nullptr || std::strcmp(type, "t") != 0 || url == nullptr || name == nullptr) continue;
        if (!IsTrackPage(url)) continue;
        const std::string key = NormalizeMusicName(std::string(band ? band : "") + " " + name);
        if (!HasAllMusicWords(key, wanted)) continue;  // a remix or a mention by somebody else stays out
        if (std::find(seen.begin(), seen.end(), key) != seen.end()) continue;  // the same song on another album
        seen.push_back(key);
        AudiusTrack track;
        track.id = url;
        track.title = name;
        track.artist = band ? band : "";
        if (const char* img = Text(item, "img"); img != nullptr && std::strncmp(img, "https://", 8) == 0)
            track.cover_url = img;
        track.position = static_cast<int>(tracks->size());
        tracks->push_back(std::move(track));
    }
    ESP_LOGI(TAG, "BANDCAMP_FOUND tracks=%u", static_cast<unsigned>(tracks->size()));
    return !tracks->empty();
}

bool IsTrackPage(const std::string& url) {
    if (url.rfind("https://", 0) != 0) return false;
    const size_t host_end = url.find('/', 8);
    if (host_end == std::string::npos) return false;
    const std::string host = url.substr(8, host_end - 8);
    const bool bandcamp_host = host == "bandcamp.com" ||
                               (host.size() > 13 && host.compare(host.size() - 13, 13, ".bandcamp.com") == 0);
    return bandcamp_host && url.compare(host_end, 7, "/track/") == 0;
}

bool ResolveStream(const std::string& page_url, std::string* stream_url) {
    if (!IsTrackPage(page_url)) return false;
    Body body;
    body.reserve(128 * 1024);
    if (!Request(page_url, "", kMaxPageBytes, &body)) return false;
    // The first "mp3-128" of a track page is the file of that track (an attribute: the quotes are &quot;).
    static constexpr char kMark[] = "&quot;mp3-128&quot;:&quot;";
    const char* text = body.data();
    const char* limit = text + body.size();
    const void* found = memmem(text, body.size(), kMark, sizeof(kMark) - 1);
    if (found == nullptr) {
        ESP_LOGW(TAG, "BANDCAMP_NO_STREAM (the track cannot be streamed, or the site asks for a check)");
        return false;
    }
    const char* start = static_cast<const char*>(found) + sizeof(kMark) - 1;
    static constexpr char kQuote[] = "&quot;";
    const void* end = memmem(start, static_cast<size_t>(limit - start), kQuote, sizeof(kQuote) - 1);
    if (end == nullptr) return false;
    std::string url;
    for (const char* p = start; p < static_cast<const char*>(end);) {
        if (std::strncmp(p, "&amp;", 5) == 0) {
            url.push_back('&');
            p += 5;
        } else {
            url.push_back(*p++);
        }
    }
    if (url.rfind("//", 0) == 0) url = "https:" + url;
    if (url.rfind("https://", 0) != 0 || url.size() > 1024) return false;
    *stream_url = std::move(url);
    return true;
}

bool IsBandcampTrack(const RadioStationInfo& station) {
    return station.online_track && IsTrackPage(station.url_resolved);
}

}  // namespace BandcampMusic

#endif  // CONFIG_FNK_AUDIUS_MUSIC
