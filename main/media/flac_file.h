// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>

// FLAC container: stream parameters, tags, cover and seeking. Decoding is done
// by esp_audio_codec; its parser needs the stream header before any frame.
namespace flac {

constexpr size_t kHeaderBytes = 42;  // "fLaC" + block header + STREAMINFO

struct Layout {
    // The stream header with every other metadata block left out. Fed to the
    // decoder before the frames, at the start and after each seek, so that
    // embedded covers never pass through the parser.
    uint8_t header[kHeaderBytes] = {};
    uint32_t audio_start = 0;  // first frame
    uint32_t audio_end = 0;
    uint32_t sample_rate = 0;
    uint32_t max_block = 0;
    uint64_t total_samples = 0;  // 0 = unknown
    uint32_t duration_ms = 0;
    uint8_t channels = 0;
    uint8_t bits = 0;
};

// Reads the metadata. False when the file is not FLAC.
bool Probe(FILE* file, Layout& out);

// Finds a frame at or near `ms`: its file offset and exact time.
bool FindFrame(FILE* file, const Layout& layout, uint32_t ms, uint32_t& offset, uint32_t& frame_ms);

// TITLE and ARTIST of the Vorbis comment. False when there is no title.
bool ReadTags(FILE* file, std::string& artist, std::string& title);

// Leaves the file at the data of the first JPEG picture and returns its size;
// 0 when there is none.
uint32_t FindJpeg(FILE* file);

}  // namespace flac
