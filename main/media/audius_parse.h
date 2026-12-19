// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef AUDIUS_PARSE_H
#define AUDIUS_PARSE_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// One track of an online list (Audius; Bandcamp keeps the address of the track page in `id`).
struct AudiusTrack {
    std::string id, title, artist, cover_url;
    uint32_t duration_s = 0;
    int position = 0;  // its place in the results of the question
};

// Reads the "data" array of a list answer in one pass over the text. Only the few fields above are copied: building a
// cJSON tree would take thousands of small blocks out of the internal RAM for every page.
//
// `tracks` receives the tracks that may be streamed (free, public and present), `raw_count` the number of results the
// answer held; `offset` is the place of the first of them. False: not a list answer.
bool ParseAudiusTracks(const char* text, size_t size, int offset, std::vector<AudiusTrack>* tracks, int* raw_count);

// Lower case (Latin and Russian letters, "ё" as "е"), punctuation as single spaces: the form names are compared in.
std::string NormalizeMusicName(std::string_view text);

// The words of a name, in that form.
std::vector<std::string> MusicNameWords(const std::string& text);

// Every word is somewhere in `name` (already in that form).
bool HasAllMusicWords(const std::string& name, const std::vector<std::string>& words);

#endif
