// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef TRACK_TITLE_H
#define TRACK_TITLE_H

#include <string>

// Display name of a music file: "Artist - Title" from the ID3v2 tag (TPE1 /
// TIT2), or the file name without the path, a leading "NNN_" number, a
// trailing "[hash]" and the extension. Results are cached (bounded), so a
// file is read at most once while it stays in the cache. Reads a few hundred
// bytes from the SD card on a cache miss: call from the UI task, not from
// audio tasks.
std::string TrackDisplayName(const std::string& path);

// The same name split for two-line display: artist (empty when unknown, also
// taken from an "Artist - Title" file name) and title. Shares the cache.
void TrackDisplayParts(const std::string& path, std::string& artist, std::string& title);

#endif
