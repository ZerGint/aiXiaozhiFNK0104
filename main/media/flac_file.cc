// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "flac_file.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <strings.h>

#include <esp_heap_caps.h>

namespace flac {
namespace {
constexpr int kMaxBlocks = 64;
constexpr uint8_t kStreamInfo = 0;
constexpr uint8_t kVorbisComment = 4;
constexpr uint8_t kPicture = 6;
constexpr size_t kMaxFrameHeader = 16;
constexpr size_t kScanChunk = 4096;
constexpr uint32_t kScanLimit = 64 * 1024;  // above the largest playable frame

uint32_t Be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | p[3];
}
uint32_t Le32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[3]) << 24) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[1]) << 8) | p[0];
}

struct Block {
    uint8_t type = 0;
    bool last = false;
    uint32_t start = 0;  // body
    uint32_t size = 0;
};

// Walks the metadata blocks after an optional ID3v2 tag.
class BlockReader {
public:
    explicit BlockReader(FILE* file) : file_(file) {
        uint8_t h[10];
        uint32_t pos = 0;
        if (std::fseek(file_, 0, SEEK_SET) != 0 || std::fread(h, 1, sizeof(h), file_) != sizeof(h)) return;
        if (std::memcmp(h, "ID3", 3) == 0) {
            pos = 10 + ((h[6] & 0x7fu) << 21 | (h[7] & 0x7fu) << 14 | (h[8] & 0x7fu) << 7 | (h[9] & 0x7fu));
            if (h[5] & 0x10) pos += 10;  // footer
            if (std::fseek(file_, static_cast<long>(pos), SEEK_SET) != 0 || std::fread(h, 1, 4, file_) != 4) return;
        }
        if (std::memcmp(h, "fLaC", 4) != 0) return;
        next_ = pos + 4;
    }
    bool Next(Block& block) {
        if (next_ == 0 || blocks_++ >= kMaxBlocks) return false;
        uint8_t h[4];
        if (std::fseek(file_, static_cast<long>(next_), SEEK_SET) != 0 || std::fread(h, 1, 4, file_) != 4)
            return false;
        block.last = (h[0] & 0x80) != 0;
        block.type = h[0] & 0x7f;
        block.start = next_ + 4;
        block.size = Be32(h) & 0xFFFFFF;
        next_ = block.last ? 0 : block.start + block.size;
        return true;
    }

private:
    FILE* file_;
    uint32_t next_ = 0;
    int blocks_ = 0;
};

// Parses a frame header at p (kMaxFrameHeader bytes readable) and returns the
// number of its first sample. The CRC-8 rejects sync codes inside audio data.
bool ParseFrameHeader(const uint8_t* p, const Layout& layout, uint64_t& sample) {
    if (p[0] != 0xFF || (p[1] & 0xFE) != 0xF8) return false;
    const uint8_t block_code = p[2] >> 4;
    const uint8_t rate_code = p[2] & 0x0F;
    if (block_code == 0 || rate_code == 15 || (p[3] >> 4) > 10 || (p[3] & 1) != 0) return false;
    size_t pos = 4;
    uint64_t number = p[pos++];
    if (number >= 0x80) {
        int extra = 0;
        while (extra < 7 && (number & (0x80u >> extra)) != 0) ++extra;
        if (extra < 2) return false;
        number &= 0x7Fu >> extra;
        for (int i = 1; i < extra; ++i) {
            if ((p[pos] & 0xC0) != 0x80) return false;
            number = (number << 6) | (p[pos++] & 0x3F);
        }
    }
    if (block_code == 6) pos += 1;
    else if (block_code == 7) pos += 2;
    if (rate_code == 12) pos += 1;
    else if (rate_code > 12) pos += 2;
    uint8_t crc = 0;
    for (size_t i = 0; i < pos; ++i) {
        crc ^= p[i];
        for (int bit = 0; bit < 8; ++bit) crc = static_cast<uint8_t>((crc << 1) ^ ((crc & 0x80) ? 0x07 : 0));
    }
    if (crc != p[pos]) return false;
    sample = (p[1] & 1) ? number : number * layout.max_block;
    return true;
}

// First frame in [from, to) with its first sample between `after` and `before`
// (a chance CRC match inside the audio has a number out of place).
bool ScanFrame(FILE* file, const Layout& layout, uint8_t* buffer, uint32_t from, uint32_t to, uint64_t after,
               uint64_t before, uint32_t& offset, uint64_t& sample) {
    to = std::min(to, from + kScanLimit);
    while (from < to) {
        if (std::fseek(file, static_cast<long>(from), SEEK_SET) != 0) return false;
        const size_t got = std::fread(buffer, 1, kScanChunk, file);
        if (got <= kMaxFrameHeader) return false;
        const size_t usable = got - kMaxFrameHeader;
        for (size_t i = 0; i < usable && from + i < to; ++i) {
            if (ParseFrameHeader(buffer + i, layout, sample) && sample > after && sample < before) {
                offset = from + static_cast<uint32_t>(i);
                return true;
            }
        }
        from += static_cast<uint32_t>(usable);
    }
    return false;
}
}  // namespace

bool Probe(FILE* file, Layout& out) {
    if (std::fseek(file, 0, SEEK_END) != 0) return false;
    const long file_size = std::ftell(file);
    if (file_size <= 0) return false;
    BlockReader reader(file);
    Block block;
    bool info = false;
    while (reader.Next(block)) {
        if (block.type == kStreamInfo && !info && block.size == 34) {
            std::memcpy(out.header, "fLaC\x80\x00\x00\x22", 8);  // the last block, 34 bytes
            uint8_t* const b = out.header + 8;
            if (std::fread(b, 1, 34, file) != 34) return false;
            out.max_block = (static_cast<uint32_t>(b[2]) << 8) | b[3];
            out.sample_rate = Be32(b + 10) >> 12;
            out.channels = ((b[12] >> 1) & 7) + 1;
            out.bits = static_cast<uint8_t>((((b[12] & 1) << 4) | (b[13] >> 4)) + 1);
            out.total_samples = (static_cast<uint64_t>(b[13] & 0x0F) << 32) | Be32(b + 14);
            info = true;
        }
        if (!block.last) continue;
        out.audio_start = block.start + block.size;
        out.audio_end = static_cast<uint32_t>(file_size);
        if (!info || out.sample_rate == 0 || out.max_block == 0 || out.audio_start >= out.audio_end) return false;
        out.duration_ms = static_cast<uint32_t>(out.total_samples * 1000 / out.sample_rate);
        return true;
    }
    return false;
}

bool FindFrame(FILE* file, const Layout& layout, uint32_t ms, uint32_t& offset, uint32_t& frame_ms) {
    if (layout.total_samples == 0) return false;
    std::unique_ptr<uint8_t, decltype(&heap_caps_free)> buffer(
        static_cast<uint8_t*>(heap_caps_malloc(kScanChunk, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)), &heap_caps_free);
    if (!buffer) return false;
    const uint64_t target = std::min<uint64_t>(static_cast<uint64_t>(ms) * layout.sample_rate / 1000,
                                               layout.total_samples - 1);
    const uint64_t close_enough = layout.sample_rate / 2;
    uint32_t low = layout.audio_start;
    uint32_t high = layout.audio_end;
    uint64_t low_sample = 0;
    uint64_t high_sample = layout.total_samples;
    offset = low;
    uint64_t found_sample = 0;
    // The bit rate varies: narrow the range from the frames actually found.
    for (int step = 0; step < 8 && target - low_sample > close_enough; ++step) {
        const uint32_t guess =
            low + static_cast<uint32_t>((high - low) * (target - low_sample) / (high_sample - low_sample));
        uint32_t at = 0;
        uint64_t sample = 0;
        if (guess <= low || !ScanFrame(file, layout, buffer.get(), guess, high, low_sample,
                                           high_sample, at, sample))
            break;
        if (sample > target) {
            if (sample - target <= close_enough) {
                offset = at;
                found_sample = sample;
                break;
            }
            high = guess;
            high_sample = sample;
        } else {
            low = offset = at;
            low_sample = found_sample = sample;
        }
    }
    frame_ms = static_cast<uint32_t>(found_sample * 1000 / layout.sample_rate);
    return true;
}

bool ReadTags(FILE* file, std::string& artist, std::string& title) {
    BlockReader reader(file);
    Block block;
    while (reader.Next(block)) {
        if (block.type != kVorbisComment) continue;
        const uint32_t end = block.start + block.size;
        uint32_t pos = block.start;
        uint8_t size_bytes[4];
        if (std::fread(size_bytes, 1, 4, file) != 4) return false;
        const uint32_t vendor = Le32(size_bytes);
        if (vendor > block.size) return false;
        pos += 4 + vendor;
        if (std::fseek(file, static_cast<long>(pos), SEEK_SET) != 0 || std::fread(size_bytes, 1, 4, file) != 4)
            return false;
        pos += 4;
        const uint32_t count = std::min<uint32_t>(Le32(size_bytes), 128);
        for (uint32_t i = 0; i < count && pos + 4 <= end && (artist.empty() || title.empty()); ++i) {
            if (std::fseek(file, static_cast<long>(pos), SEEK_SET) != 0 || std::fread(size_bytes, 1, 4, file) != 4)
                break;
            const uint32_t size = Le32(size_bytes);
            pos += 4;
            if (size > end - pos) break;
            char text[256];
            if (size < sizeof(text)) {
                if (std::fread(text, 1, size, file) != size) break;
                text[size] = '\0';
                if (title.empty() && strncasecmp(text, "TITLE=", 6) == 0) title = text + 6;
                else if (artist.empty() && strncasecmp(text, "ARTIST=", 7) == 0) artist = text + 7;
            }
            pos += size;
        }
        return !title.empty();
    }
    return false;
}

uint32_t FindJpeg(FILE* file) {
    BlockReader reader(file);
    Block block;
    while (reader.Next(block)) {
        if (block.type != kPicture) continue;
        // type, MIME length, MIME, description length, description, 4 numbers, data length.
        const uint32_t end = block.start + block.size;
        uint32_t pos = block.start + 4;
        uint8_t b[4];
        bool ok = true;
        for (int i = 0; i < 2 && ok; ++i) {
            ok = std::fseek(file, static_cast<long>(pos), SEEK_SET) == 0 && std::fread(b, 1, 4, file) == 4 &&
                 Be32(b) < block.size;
            if (ok) pos += 4 + Be32(b);
        }
        pos += 16;
        if (!ok || pos + 8 > end || std::fseek(file, static_cast<long>(pos), SEEK_SET) != 0 ||
            std::fread(b, 1, 4, file) != 4)
            continue;
        const uint32_t size = Be32(b);
        pos += 4;
        if (size < 4 || size > end - pos || std::fread(b, 1, 2, file) != 2 || b[0] != 0xFF || b[1] != 0xD8) continue;
        return std::fseek(file, static_cast<long>(pos), SEEK_SET) == 0 ? size : 0;
    }
    return 0;
}

}  // namespace flac
