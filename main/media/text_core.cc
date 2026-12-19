// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "text_core.h"

#include <algorithm>
#include <cstdint>

namespace text_core {
namespace {

// 0x80..0xBF of Windows-1251; 0xC0..0xFF are А..я.
constexpr uint16_t kCp1251[64] = {
    0x0402, 0x0403, 0x201A, 0x0453, 0x201E, 0x2026, 0x2020, 0x2021, 0x20AC, 0x2030, 0x0409,
    0x2039, 0x040A, 0x040C, 0x040B, 0x040F, 0x0452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
    0x2013, 0x2014, 0x0020, 0x2122, 0x0459, 0x203A, 0x045A, 0x045C, 0x045B, 0x045F, 0x00A0,
    0x040E, 0x045E, 0x0408, 0x00A4, 0x0490, 0x00A6, 0x00A7, 0x0401, 0x00A9, 0x0404, 0x00AB,
    0x00AC, 0x00AD, 0x00AE, 0x0407, 0x00B0, 0x00B1, 0x0406, 0x0456, 0x0491, 0x00B5, 0x00B6,
    0x00B7, 0x0451, 0x2116, 0x0454, 0x00BB, 0x0458, 0x0405, 0x0455, 0x0457};

void Append(std::string& out, uint32_t cp) {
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

bool IsContinuation(char c) { return (static_cast<uint8_t>(c) & 0xC0) == 0x80; }

bool IsUtf8(std::string_view text) {
    for (size_t i = 0; i < text.size();) {
        const uint8_t c = static_cast<uint8_t>(text[i]);
        const size_t length = c < 0x80                  ? 1
                              : (c >= 0xC2 && c < 0xE0) ? 2
                              : (c & 0xF0) == 0xE0      ? 3
                              : (c >= 0xF0 && c < 0xF5) ? 4
                                                        : 0;
        if (length == 0 || i + length > text.size())
            return false;
        for (size_t k = 1; k < length; ++k) {
            if (!IsContinuation(text[i + k]))
                return false;
        }
        i += length;
    }
    return true;
}

std::string FromUtf16(std::string_view bytes, bool big_endian) {
    std::string out;
    out.reserve(bytes.size());
    auto unit = [&](size_t i) -> uint32_t {
        const uint8_t a = static_cast<uint8_t>(bytes[i]), b = static_cast<uint8_t>(bytes[i + 1]);
        return big_endian ? (a << 8) | b : (b << 8) | a;
    };
    for (size_t i = 0; i + 1 < bytes.size(); i += 2) {
        uint32_t cp = unit(i);
        if (cp >= 0xD800 && cp < 0xE000) {
            const uint32_t low = cp < 0xDC00 && i + 3 < bytes.size() ? unit(i + 2) : 0;
            if (low >= 0xDC00 && low < 0xE000) {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                i += 2;
            } else {
                cp = '?';  // half of a pair
            }
        }
        Append(out, cp);
    }
    return out;
}

std::string FromCp1251(std::string_view bytes) {
    std::string out;
    out.reserve(bytes.size() * 2);
    for (char byte : bytes) {
        const uint8_t c = static_cast<uint8_t>(byte);
        Append(out, c < 0x80 ? c : c >= 0xC0 ? 0x0410 + (c - 0xC0) : kCp1251[c - 0x80]);
    }
    return out;
}

// Position after the last character of `text` that fits into max_bytes.
size_t CharacterEnd(std::string_view text, size_t max_bytes) {
    if (text.size() <= max_bytes)
        return text.size();
    size_t end = max_bytes;
    while (end > 0 && IsContinuation(text[end]))
        --end;
    return end;
}

// Size of the character at i, and whether it is a letter or a digit.
size_t Character(std::string_view text, size_t i, bool* letter) {
    const uint8_t c = static_cast<uint8_t>(text[i]);
    size_t size = 1;
    while (i + size < text.size() && IsContinuation(text[i + size]))
        ++size;
    if (c < 0x80) {
        *letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    } else {
        *letter = c != 0xC2 && c != 0xE2;  // quotes, dashes, the number sign
    }
    return size;
}

int CountLetters(std::string_view text) {
    int count = 0;
    bool letter = false;
    for (size_t i = 0; i < text.size();) {
        i += Character(text, i, &letter);
        if (letter)
            ++count;
    }
    return count;
}

size_t CutLength(std::string_view text, size_t max_bytes) {
    const size_t limit = CharacterEnd(text, max_bytes);
    if (limit == text.size())
        return limit;
    if (limit == 0)
        return std::min(max_bytes, text.size());  // not UTF-8 after all: still go forward
    const size_t earliest = limit * 2 / 3;        // a part stays at least this long
    const std::string_view head = text.substr(0, limit);
    size_t at = head.rfind('\n');
    if (at != std::string_view::npos && at >= earliest)
        return at + 1;
    at = head.find_last_of(".!?");
    while (at != std::string_view::npos && at >= earliest) {
        if (at + 1 < limit && head[at + 1] == ' ')
            return at + 2;
        at = at == 0 ? std::string_view::npos : head.find_last_of(".!?", at - 1);
    }
    at = head.rfind(' ');
    if (at != std::string_view::npos && at >= earliest)
        return at + 1;
    return limit;
}

}  // namespace

std::string ToUtf8(const std::string& bytes) {
    const std::string_view view(bytes);
    std::string text;
    if (view.substr(0, 3) == "\xEF\xBB\xBF") {
        text = IsUtf8(view.substr(3)) ? std::string(view.substr(3)) : FromCp1251(view.substr(3));
    } else if (view.substr(0, 2) == "\xFF\xFE" || view.substr(0, 2) == "\xFE\xFF") {
        text = FromUtf16(view.substr(2), view[0] == '\xFE');
    } else {
        text = IsUtf8(view) ? bytes : FromCp1251(view);
    }
    size_t out = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        if (c == '\r') {
            if (i + 1 < text.size() && text[i + 1] == '\n')
                continue;
            c = '\n';
        }
        if (static_cast<uint8_t>(c) < 0x20 && c != '\n' && c != '\t')
            continue;
        text[out++] = c;
    }
    text.resize(out);
    return text;
}

std::string Fold(std::string_view text) {
    std::string out(text);
    for (size_t i = 0; i < out.size(); ++i) {
        const uint8_t c = static_cast<uint8_t>(out[i]);
        if (c >= 'A' && c <= 'Z') {
            out[i] = static_cast<char>(c + 32);
        } else if (c >= 0xD0 && c <= 0xD2 && i + 1 < out.size() && IsContinuation(out[i + 1])) {
            uint32_t cp = ((c & 0x1F) << 6) | (static_cast<uint8_t>(out[i + 1]) & 0x3F);
            if (cp >= 0x0400 && cp <= 0x040F)
                cp += 0x50;  // Ё, Є, І, Ї...
            else if (cp >= 0x0410 && cp <= 0x042F)
                cp += 0x20;  // А..Я
            else if (cp == 0x0490)
                cp = 0x0491;  // Ґ
            if (cp == 0x0451)
                cp = 0x0435;  // ё as е
            out[i] = static_cast<char>(0xC0 | (cp >> 6));
            out[i + 1] = static_cast<char>(0x80 | (cp & 0x3F));
            ++i;
        }
    }
    return out;
}

std::vector<std::string> QueryStems(std::string_view query) {
    const std::string folded = Fold(query);
    std::vector<std::string> stems;
    std::string word;
    size_t characters = 0;
    auto finish = [&]() {
        const bool number =
            !word.empty() && word.find_first_not_of("0123456789") == std::string::npos;
        if (characters >= 3 || number) {
            size_t drop = number || characters < 5 ? 0 : characters < 7 ? 1 : 2;
            while (drop > 0) {
                while (word.size() > 1 && IsContinuation(word.back()))
                    word.pop_back();
                word.pop_back();
                --drop;
            }
            if (std::find(stems.begin(), stems.end(), word) == stems.end())
                stems.push_back(word);
        }
        word.clear();
        characters = 0;
    };
    for (char c : folded) {
        const uint8_t byte = static_cast<uint8_t>(c);
        if (byte >= 0x80 || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            word.push_back(c);
            if (!IsContinuation(c))
                ++characters;
        } else {
            finish();
        }
    }
    finish();
    return stems;
}

int CountStems(std::string_view folded, const std::vector<std::string>& stems, size_t* first) {
    int count = 0;
    size_t earliest = std::string_view::npos;
    for (const auto& stem : stems) {
        const size_t at = folded.find(stem);
        if (at == std::string_view::npos)
            continue;
        ++count;
        earliest = std::min(earliest, at);
    }
    if (first != nullptr)
        *first = earliest;
    return count;
}

std::string Snippet(std::string_view text, size_t position, size_t bytes) {
    if (position >= text.size())
        position = 0;
    size_t start = position > bytes / 3 ? position - bytes / 3 : 0;
    while (start > 0 && IsContinuation(text[start]))
        --start;
    const std::string_view rest = text.substr(start);
    std::string out(rest.substr(0, CharacterEnd(rest, bytes)));
    std::replace_if(out.begin(), out.end(), [](char c) { return c == '\n' || c == '\t'; }, ' ');
    return out;
}

std::string Phrase(std::string_view text, size_t position, size_t bytes) {
    const std::string_view rest = text.substr(std::min(position, text.size()));
    return std::string(rest.substr(0, CharacterEnd(rest, bytes)));
}

// How many bytes of the text fit into max_bytes of a JSON string.
static size_t JsonLength(std::string_view text, size_t max_bytes) {
    size_t used = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const unsigned char c = text[i];
        const bool pair = c == '"' || c == '\\' || c == '\n' || c == '\r' || c == '\t';
        used += pair ? 2 : c < 0x20 ? 6 : 1;
        if (used > max_bytes)
            return i;
    }
    return text.size();
}

std::string_view Part(std::string_view text, size_t max_bytes, int part, int* parts) {
    std::string_view found;
    int count = 0;
    while (!text.empty() && max_bytes > 0) {
        const size_t length = CutLength(text, JsonLength(text, max_bytes));
        if (++count == part)
            found = text.substr(0, length);
        text.remove_prefix(length);
    }
    if (parts != nullptr)
        *parts = count;
    return found;
}

size_t FindSpoken(std::string_view folded, size_t from, std::string_view sentence, size_t* end) {
    std::string wanted;
    bool letter = false;
    for (size_t i = 0; i < sentence.size();) {
        const size_t size = Character(sentence, i, &letter);
        if (letter)
            wanted.append(sentence.substr(i, size));
        i += size;
    }
    if (wanted.empty())
        return std::string_view::npos;
    for (size_t start = folded.find(wanted[0], from); start != std::string_view::npos;
         start = folded.find(wanted[0], start + 1)) {
        size_t matched = 0;
        size_t i = start;
        while (i < folded.size() && matched < wanted.size()) {
            const size_t size = Character(folded, i, &letter);
            if (letter) {
                if (wanted.compare(matched, size, folded.substr(i, size)) != 0)
                    break;
                matched += size;
            }
            i += size;
        }
        if (matched == wanted.size()) {
            if (end != nullptr)
                *end = i;
            return start;
        }
    }
    return std::string_view::npos;
}

void ReadingTracker::Start(std::string folded_text) {
    text_ = std::move(folded_text);
    position_ = end_ = run_start_ = 0;
    run_ = 0;
}

ReadingTracker::Result ReadingTracker::OnSentence(std::string_view sentence) {
    constexpr int kMinLetters = 12;    // "Может быть," is in every text
    constexpr size_t kMaxStep = 1500;  // bytes between two sentences said in a row
    constexpr int kMinRun = 4;         // sentences in a row that make it reading
    constexpr int kEndLetters = 40;    // less than this is left: read to the end
    if (text_.empty() || CountLetters(sentence) < kMinLetters)
        return Result::kNothing;
    const std::string folded = Fold(sentence);
    size_t end = 0;
    size_t at = FindSpoken(text_, end_, folded, &end);
    if (at == std::string::npos)
        at = FindSpoken(text_, 0, folded, &end);  // reading went back
    if (at == std::string::npos)
        return Result::kNothing;
    run_ = run_ > 0 && at >= end_ && at - end_ < kMaxStep ? run_ + 1 : 1;
    if (run_ == 1)
        run_start_ = at;
    position_ = at;
    end_ = end;
    if (run_ < kMinRun)
        return Result::kNothing;
    return CountLetters(std::string_view(text_).substr(end_)) < kEndLetters ? Result::kFinished
                                                                            : Result::kMoved;
}

}  // namespace text_core
