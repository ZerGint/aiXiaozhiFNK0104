// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef HLS_SOURCE_H
#define HLS_SOURCE_H

#include <esp_http_client.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// A live HLS (.m3u8) radio as one continuous byte stream: the transport stream segments one after another, which the
// radio player feeds to the TS decoder like the body of an ordinary stream. The master playlist is followed to its
// smallest variant, the media playlist is read again every half of its target duration, and every new segment is
// streamed straight into the caller's buffer (no segment is held in memory).
// Not supported (reported as an error): encrypted segments (EXT-X-KEY) and fragmented MP4 (EXT-X-MAP).
class HlsSource {
public:
    using StopFunction = std::function<bool()>;

    explicit HlsSource(StopFunction stop);
    ~HlsSource();
    HlsSource(const HlsSource&) = delete;
    HlsSource& operator=(const HlsSource&) = delete;

    // The path of the address (without the query) ends with .m3u8
    static bool IsHlsUrl(const std::string& url);

    bool Open(const std::string& url, std::string& error);
    // Waits for data. More than 0: bytes. Below 0: the stream failed or stopped (a new playlist is fetched by Open()).
    int Read(uint8_t* buffer, size_t size);
    void Close();

private:
    struct Segment {
        uint64_t sequence = 0;
        std::string url;
    };

    bool FetchText(const std::string& url, std::string& body, std::string& error);
    bool LoadMediaPlaylist(std::string& error);   // fetches media_url_ and fills segments_
    bool ResolveMaster(std::string& error);       // master_url_ -> media_url_
    bool OpenSegment(const Segment& segment);
    void CloseSegment();
    bool Stopped() const { return stop_ && stop_(); }

    StopFunction stop_;
    std::string master_url_;
    std::string media_url_;
    std::string last_final_url_;   // the address a playlist was served from after redirects
    std::vector<Segment> segments_;
    uint64_t next_sequence_ = 0;
    uint32_t target_ms_ = 6000;
    int64_t last_fetch_ms_ = 0;
    int64_t last_progress_ms_ = 0;
    int playlist_failures_ = 0;
    bool started_ = false;
    esp_http_client_handle_t segment_ = nullptr;
};

#endif  // HLS_SOURCE_H
