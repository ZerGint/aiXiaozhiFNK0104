// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "audius_parse.h"

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace {

constexpr size_t kMaxTextBytes = 200;  // a longer name or title is cut (at a character boundary)
constexpr size_t kMaxUrlBytes = 400;

// A forward-only reader of JSON text. Values that are not asked for are stepped over without being copied.
struct Reader {
    const char* p;
    const char* end;

    void Space() {
        while (p < end && std::isspace(static_cast<unsigned char>(*p))) ++p;
    }
    bool Take(char c) {
        Space();
        if (p >= end || *p != c) return false;
        ++p;
        return true;
    }
    char Peek() {
        Space();
        return p < end ? *p : '\0';
    }

    // The text between the quotes as it is written (keys have no escapes).
    bool RawString(std::string_view* raw) {
        if (!Take('"')) return false;
        const char* begin = p;
        while (p < end && *p != '"') p += *p == '\\' && p + 1 < end ? 2 : 1;
        if (p >= end) return false;
        *raw = std::string_view(begin, static_cast<size_t>(p - begin));
        ++p;
        return true;
    }

    // Any value, nested ones included.
    bool Skip() {
        const char first = Peek();
        if (first == '"') {
            std::string_view raw;
            return RawString(&raw);
        }
        if (first != '{' && first != '[') {  // a number, true, false or null
            const char* begin = p;
            while (p < end && *p != ',' && *p != '}' && *p != ']' && !std::isspace(static_cast<unsigned char>(*p))) ++p;
            return p > begin;
        }
        int depth = 0;
        while (p < end) {
            const char c = *p;
            if (c == '"') {
                std::string_view raw;
                if (!RawString(&raw)) return false;
                continue;
            }
            ++p;
            if (c == '{' || c == '[') ++depth;
            else if ((c == '}' || c == ']') && --depth == 0) return true;
        }
        return false;
    }

    // Calls member(key) for each member of an object; member has to consume the value.
    template <typename Member>
    bool Object(Member&& member) {
        if (!Take('{')) return false;
        if (Take('}')) return true;
        for (;;) {
            std::string_view key;
            if (!RawString(&key) || !Take(':') || !member(key)) return false;
            if (Take(',')) continue;
            return Take('}');
        }
    }

    template <typename Element>
    bool Array(Element&& element) {
        if (!Take('[')) return false;
        if (Take(']')) return true;
        for (;;) {
            if (!element()) return false;
            if (Take(',')) continue;
            return Take(']');
        }
    }

    // True when the value is the literal true; any other value is stepped over.
    bool Boolean(bool* value) {
        const char first = Peek();
        if (first == 't' || first == 'f') *value = first == 't';
        return Skip();
    }
};

int HexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool Hex4(const char* p, const char* end, uint32_t* value) {
    if (end - p < 4) return false;
    uint32_t result = 0;
    for (int i = 0; i < 4; ++i) {
        const int digit = HexDigit(p[i]);
        if (digit < 0) return false;
        result = result * 16 + static_cast<uint32_t>(digit);
    }
    *value = result;
    return true;
}

void AppendUtf8(std::string& out, uint32_t code) {
    if (code < 0x80) {
        out.push_back(static_cast<char>(code));
    } else if (code < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (code >> 6)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    } else if (code < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (code >> 12)));
        out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (code >> 18)));
        out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    }
}

// A string value, unescaped, on one line and at most `limit` bytes long. Any other value leaves `out` empty.
bool Text(Reader& reader, std::string* out, size_t limit) {
    out->clear();
    if (reader.Peek() != '"') return reader.Skip();
    std::string_view raw;
    if (!reader.RawString(&raw)) return false;
    out->reserve(raw.size() < limit ? raw.size() : limit);
    const char* p = raw.data();
    const char* const end = p + raw.size();
    while (p < end && out->size() <= limit) {
        char c = *p++;
        if (c != '\\' || p >= end) {
            out->push_back(static_cast<unsigned char>(c) < 0x20 ? ' ' : c);
            continue;
        }
        c = *p++;
        if (c == 'u') {
            uint32_t code = 0;
            if (!Hex4(p, end, &code)) return false;
            p += 4;
            uint32_t low = 0;
            if (code >= 0xD800 && code <= 0xDBFF && end - p >= 6 && p[0] == '\\' && p[1] == 'u' &&
                Hex4(p + 2, end, &low) && low >= 0xDC00 && low <= 0xDFFF) {
                code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                p += 6;
            }
            if (code >= 0xD800 && code <= 0xDFFF) code = 0xFFFD;
            AppendUtf8(*out, code < 0x20 ? ' ' : code);
        } else if (c == 'n' || c == 't' || c == 'r' || c == 'b' || c == 'f') {
            out->push_back(' ');
        } else {
            out->push_back(c);  // quote, backslash, slash
        }
    }
    if (out->size() > limit) {
        size_t cut = limit;
        while (cut > 0 && (static_cast<unsigned char>((*out)[cut]) & 0xC0) == 0x80) --cut;
        out->resize(cut);
    }
    return true;
}

bool ReadTrack(Reader& reader, AudiusTrack* track, bool* playable) {
    bool gated = false, streamable = true, deleted = false, available = true, access = true;
    const bool ok = reader.Object([&](std::string_view key) {
        if (key == "id") return Text(reader, &track->id, kMaxTextBytes);
        if (key == "title") return Text(reader, &track->title, kMaxTextBytes);
        if (key == "duration") {
            reader.Space();
            const char* begin = reader.p;
            if (!reader.Skip()) return false;
            char number[16] = {};
            std::memcpy(number, begin, static_cast<size_t>(reader.p - begin) < sizeof(number) - 1
                                           ? static_cast<size_t>(reader.p - begin)
                                           : sizeof(number) - 1);
            const double seconds = std::atof(number);
            if (seconds > 0 && seconds < 4.0e6) track->duration_s = static_cast<uint32_t>(seconds);
            return true;
        }
        if (key == "is_stream_gated") return reader.Boolean(&gated);
        if (key == "is_streamable") return reader.Boolean(&streamable);
        if (key == "is_delete") return reader.Boolean(&deleted);
        if (key == "is_available") return reader.Boolean(&available);
        if (key == "access" && reader.Peek() == '{') {
            return reader.Object([&](std::string_view inner) {
                return inner == "stream" ? reader.Boolean(&access) : reader.Skip();
            });
        }
        if (key == "user" && reader.Peek() == '{') {
            return reader.Object([&](std::string_view inner) {
                return inner == "name" ? Text(reader, &track->artist, kMaxTextBytes) : reader.Skip();
            });
        }
        if (key == "artwork" && reader.Peek() == '{') {
            return reader.Object([&](std::string_view inner) {
                return inner == "150x150" ? Text(reader, &track->cover_url, kMaxUrlBytes) : reader.Skip();
            });
        }
        return reader.Skip();
    });
    *playable = ok && !gated && streamable && !deleted && available && access && !track->id.empty() &&
                !track->title.empty();
    return ok;
}

}  // namespace

bool ParseAudiusTracks(const char* text, size_t size, int offset, std::vector<AudiusTrack>* tracks, int* raw_count) {
    tracks->clear();
    *raw_count = 0;
    Reader reader{text, text + size};
    bool found = false;
    const bool ok = reader.Object([&](std::string_view key) {
        if (key != "data" || reader.Peek() != '[') return reader.Skip();
        found = true;
        return reader.Array([&]() {
            if (reader.Peek() != '{') return reader.Skip();
            AudiusTrack track;
            bool playable = false;
            if (!ReadTrack(reader, &track, &playable)) return false;
            track.position = offset + (*raw_count)++;
            if (playable) tracks->push_back(std::move(track));
            return true;
        });
    });
    return ok && found;
}

std::string NormalizeMusicName(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    bool space = true;
    for (size_t i = 0; i < text.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        if (c < 0x80 && !std::isalnum(c)) {
            if (!space) out.push_back(' ');
            space = true;
            continue;
        }
        space = false;
        if ((c == 0xD0 || c == 0xD1) && i + 1 < text.size()) {
            unsigned char d = static_cast<unsigned char>(text[++i]);
            if (c == 0xD0 && d >= 0x90 && d <= 0x9F) d += 0x20;                  // А-П
            else if (c == 0xD0 && d >= 0xA0 && d <= 0xAF) c = 0xD1, d -= 0x20;   // Р-Я
            else if ((c == 0xD0 && d == 0x81) || (c == 0xD1 && d == 0x91)) c = 0xD0, d = 0xB5;  // Ё, ё -> е
            out.push_back(static_cast<char>(c));
            out.push_back(static_cast<char>(d));
            continue;
        }
        out.push_back(static_cast<char>(c < 0x80 ? std::tolower(c) : c));
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

std::vector<std::string> MusicNameWords(const std::string& text) {
    std::vector<std::string> words;
    const std::string normalized = NormalizeMusicName(text);
    size_t begin = 0;
    while (begin < normalized.size()) {
        size_t end = normalized.find(' ', begin);
        if (end == std::string::npos) end = normalized.size();
        words.push_back(normalized.substr(begin, end - begin));
        begin = end + 1;
    }
    return words;
}

bool HasAllMusicWords(const std::string& name, const std::vector<std::string>& words) {
    for (const auto& word : words) {
        if (name.find(word) == std::string::npos) return false;
    }
    return true;
}
