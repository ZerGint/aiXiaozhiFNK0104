// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef BANDCAMP_MUSIC_H
#define BANDCAMP_MUSIC_H

#include <sdkconfig.h>

#if CONFIG_FNK_AUDIUS_MUSIC

#include <string>
#include <vector>

#include "audius_parse.h"
#include "internet_radio_player.h"

// Bandcamp, the second online source (as on the P4). There is no public streaming API: the search is the autocomplete
// call that the Bandcamp site itself uses, and the stream address is read from the page of the track (the "mp3-128"
// file of 128 kbit/s). It can stop working whenever the site changes. Streamed only, never saved.
//
// A track keeps the address of its page; the stream address expires, so the player reads it when the track starts.
namespace BandcampMusic {

// The tracks whose band name and title hold every word, in the order of the answer, without repeats (up to 50).
// Blocks on the network (one HTTPS request).
bool SearchTracks(const std::string& words, std::vector<AudiusTrack>* tracks);

// The featured track of each release that has the tags (the mood and/or genre; empty: not asked), up to 50, the way
// the Discover page of the site picks them: the best selling, or a random choice when `random`. Blocks on the network
// (one HTTPS request).
bool DiscoverTracks(const std::string& mood_tag, const std::string& genre_tag, bool random,
                    std::vector<AudiusTrack>* tracks);

// The Bandcamp tag of a mood or a genre of Audius (AudiusMusic::Moods(), Genres()); empty: none.
const char* TagFor(const std::string& audius_name);

// The address of a track page.
bool IsTrackPage(const std::string& url);

// The stream of a track page. Blocks on the network (one HTTPS request).
bool ResolveStream(const std::string& page_url, std::string* stream_url);

// A track that came from here.
bool IsBandcampTrack(const RadioStationInfo& station);

}  // namespace BandcampMusic

#endif  // CONFIG_FNK_AUDIUS_MUSIC

#endif
