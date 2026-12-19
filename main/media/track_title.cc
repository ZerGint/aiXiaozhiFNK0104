// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "track_title.h"

#include "flac_file.h"

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <list>
#include <mutex>
#include <unordered_map>
#include <utility>

#include <strings.h>

namespace {

// Small bounded cache: small std::string allocations land in internal RAM.
constexpr size_t kCacheEntries = 48;
// Frames are skipped with fseek (an embedded cover can be hundreds of KB and
// may precede the title), so the tag is never read into memory; the frame
// count bounds the scan instead.
constexpr uint32_t kMaxTagBytes = 4 * 1024 * 1024;
constexpr int kMaxFrames = 64;
constexpr uint32_t kMaxTextFrameBytes = 512;

std::mutex g_mutex;
// path -> (artist, title); the artist is empty when unknown.
using Parts = std::pair<std::string, std::string>;
std::list<std::pair<std::string, Parts>> g_lru;
std::unordered_map<std::string, std::list<std::pair<std::string, Parts>>::iterator> g_index;

void AppendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

// Latin-1 field. Russian tags are often CP1251 written as "Latin-1": when
// most high bytes fall in 0xC0..0xFF, decode as CP1251 instead.
std::string DecodeSingleByte(const uint8_t* data, size_t size) {
    size_t high = 0;
    size_t cyrillic = 0;
    for (size_t i = 0; i < size; ++i) {
        if (data[i] >= 0x80) {
            ++high;
            if (data[i] >= 0xC0) ++cyrillic;
        }
    }
    const bool cp1251 = high > 0 && cyrillic * 10 >= high * 7;
    std::string out;
    for (size_t i = 0; i < size && data[i] != 0; ++i) {
        const uint8_t c = data[i];
        uint32_t cp = c;
        if (cp1251 && c >= 0xC0) cp = 0x0410 + (c - 0xC0);       // А..я
        else if (cp1251 && c == 0xA8) cp = 0x0401;                 // Ё
        else if (cp1251 && c == 0xB8) cp = 0x0451;                 // ё
        AppendUtf8(out, cp);
    }
    return out;
}

std::string DecodeUtf16(const uint8_t* data, size_t size, bool big_endian) {
    std::string out;
    if (size >= 2 && data[0] == 0xFF && data[1] == 0xFE) {
        big_endian = false;
        data += 2;
        size -= 2;
    } else if (size >= 2 && data[0] == 0xFE && data[1] == 0xFF) {
        big_endian = true;
        data += 2;
        size -= 2;
    }
    for (size_t i = 0; i + 1 < size; i += 2) {
        uint32_t unit = big_endian ? (data[i] << 8) | data[i + 1] : (data[i + 1] << 8) | data[i];
        if (unit == 0) break;
        if (unit >= 0xD800 && unit <= 0xDBFF && i + 3 < size) {
            const uint32_t low = big_endian ? (data[i + 2] << 8) | data[i + 3] : (data[i + 3] << 8) | data[i + 2];
            if (low >= 0xDC00 && low <= 0xDFFF) {
                unit = 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00);
                i += 2;
            }
        }
        AppendUtf8(out, unit);
    }
    return out;
}

std::string DecodeTextFrame(const uint8_t* data, size_t size) {
    if (size < 2) return "";
    const uint8_t encoding = data[0];
    data += 1;
    size -= 1;
    switch (encoding) {
        case 1: return DecodeUtf16(data, size, false);
        case 2: return DecodeUtf16(data, size, true);
        case 3: {
            size_t length = 0;
            while (length < size && data[length] != 0) ++length;
            return std::string(reinterpret_cast<const char*>(data), length);
        }
        default: return DecodeSingleByte(data, size);
    }
}

std::string Trim(std::string text) {
    size_t begin = 0;
    while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin]))) ++begin;
    size_t end = text.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1]))) --end;
    return text.substr(begin, end - begin);
}

uint32_t SyncSafe(const uint8_t* b) {
    return (static_cast<uint32_t>(b[0] & 0x7F) << 21) | (static_cast<uint32_t>(b[1] & 0x7F) << 14) |
           (static_cast<uint32_t>(b[2] & 0x7F) << 7) | static_cast<uint32_t>(b[3] & 0x7F);
}

// Reads TPE1/TIT2 (TP1/TT2 for ID3v2.2). Returns false when there is no tag.
bool ReadId3(const std::string& path, std::string& artist, std::string& title) {
    FILE* file = fopen(path.c_str(), "rb");
    if (file == nullptr) return false;
    uint8_t header[10];
    bool ok = fread(header, 1, sizeof(header), file) == sizeof(header) && std::memcmp(header, "ID3", 3) == 0;
    if (!ok) {
        fclose(file);
        return false;
    }
    const uint8_t version = header[3];
    const uint8_t flags = header[5];
    const uint32_t tag_size = SyncSafe(header + 6);
    if (tag_size == 0 || tag_size > kMaxTagBytes) {
        fclose(file);
        return false;
    }
    uint32_t pos = 0;
    if (version >= 3 && (flags & 0x40)) {
        // Extended header: skip it.
        uint8_t ext[4];
        if (fread(ext, 1, 4, file) != 4) {
            fclose(file);
            return false;
        }
        const uint32_t ext_size = version == 4 ? SyncSafe(ext) : (ext[0] << 24 | ext[1] << 16 | ext[2] << 8 | ext[3]) + 4;
        if (ext_size < 4 || ext_size > tag_size) {
            fclose(file);
            return false;
        }
        fseek(file, static_cast<long>(ext_size - 4), SEEK_CUR);
        pos += ext_size;
    }
    const bool v22 = version == 2;
    const size_t frame_header_size = v22 ? 6 : 10;
    uint8_t buffer[kMaxTextFrameBytes];
    int frames = 0;
    while (pos + frame_header_size <= tag_size && (artist.empty() || title.empty()) && frames++ < kMaxFrames) {
        uint8_t fh[10];
        if (fread(fh, 1, frame_header_size, file) != frame_header_size) break;
        pos += frame_header_size;
        if (fh[0] == 0) break;  // padding
        uint32_t size;
        if (v22) size = (fh[3] << 16) | (fh[4] << 8) | fh[5];
        else if (version == 4) size = SyncSafe(fh + 4);
        else size = (static_cast<uint32_t>(fh[4]) << 24) | (fh[5] << 16) | (fh[6] << 8) | fh[7];
        if (size == 0 || pos + size > tag_size) break;
        const bool is_title = v22 ? std::memcmp(fh, "TT2", 3) == 0 : std::memcmp(fh, "TIT2", 4) == 0;
        const bool is_artist = v22 ? std::memcmp(fh, "TP1", 3) == 0 : std::memcmp(fh, "TPE1", 4) == 0;
        if ((is_title || is_artist) && size <= sizeof(buffer)) {
            if (fread(buffer, 1, size, file) != size) break;
            std::string text = Trim(DecodeTextFrame(buffer, size));
            if (is_title) title = text;
            else artist = text;
        } else if (fseek(file, static_cast<long>(size), SEEK_CUR) != 0) {
            break;
        }
        pos += size;
    }
    fclose(file);
    return !title.empty();
}

// ID3v1: the last 128 bytes, "TAG" + title[30] + artist[30] + ...
bool ReadId3v1(const std::string& path, std::string& artist, std::string& title) {
    FILE* file = fopen(path.c_str(), "rb");
    if (file == nullptr) return false;
    uint8_t tag[128];
    const bool ok = fseek(file, -128, SEEK_END) == 0 && fread(tag, 1, sizeof(tag), file) == sizeof(tag) &&
                    std::memcmp(tag, "TAG", 3) == 0;
    fclose(file);
    if (!ok) return false;
    title = Trim(DecodeSingleByte(tag + 3, 30));
    artist = Trim(DecodeSingleByte(tag + 33, 30));
    return !title.empty();
}

bool ReadFlac(const std::string& path, std::string& artist, std::string& title) {
    if (path.size() < 5 || strcasecmp(path.c_str() + path.size() - 5, ".flac") != 0) return false;
    FILE* file = fopen(path.c_str(), "rb");
    if (file == nullptr) return false;
    const bool ok = flac::ReadTags(file, artist, title);
    fclose(file);
    artist = Trim(artist);
    title = Trim(title);
    return ok && !title.empty();
}

// "001_Artist - Title [1a2b3c4d].mp3" -> "Artist - Title".
std::string CleanFileName(const std::string& path) {
    std::string name = path;
    const size_t slash = name.find_last_of('/');
    if (slash != std::string::npos) name.erase(0, slash + 1);
    const size_t dot = name.find_last_of('.');
    if (dot != std::string::npos && dot > 0 && name.size() - dot <= 5) name.erase(dot);
    size_t digits = 0;
    while (digits < name.size() && std::isdigit(static_cast<unsigned char>(name[digits]))) ++digits;
    if (digits > 0 && digits < name.size() && (name[digits] == '_' || name[digits] == ' ' || name[digits] == '.' ||
                                                name[digits] == '-')) {
        name.erase(0, digits + 1);
    }
    const size_t bracket = name.rfind(" [");
    if (bracket != std::string::npos && !name.empty() && name.back() == ']') name.erase(bracket);
    for (char& c : name) {
        if (c == '_') c = ' ';
    }
    name = Trim(name);
    return name.empty() ? path.substr(slash == std::string::npos ? 0 : slash + 1) : name;
}

}  // namespace

void TrackDisplayParts(const std::string& path, std::string& artist, std::string& title) {
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        auto found = g_index.find(path);
        if (found != g_index.end()) {
            g_lru.splice(g_lru.begin(), g_lru, found->second);
            artist = found->second->second.first;
            title = found->second->second.second;
            return;
        }
    }
    artist.clear();
    title.clear();
    if (!ReadFlac(path, artist, title) && !ReadId3(path, artist, title) && !ReadId3v1(path, artist, title)) {
        // "Artist - Title" file names: split at the first separator.
        artist.clear();
        title = CleanFileName(path);
        const size_t sep = title.find(" - ");
        if (sep != std::string::npos && sep > 0 && sep + 3 < title.size()) {
            artist = Trim(title.substr(0, sep));
            title = Trim(title.substr(sep + 3));
        }
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_index.find(path) == g_index.end()) {
        g_lru.emplace_front(path, Parts(artist, title));
        g_index[path] = g_lru.begin();
        if (g_lru.size() > kCacheEntries) {
            g_index.erase(g_lru.back().first);
            g_lru.pop_back();
        }
    }
}

std::string TrackDisplayName(const std::string& path) {
    std::string artist;
    std::string title;
    TrackDisplayParts(path, artist, title);
    return artist.empty() ? title : artist + " - " + title;
}
