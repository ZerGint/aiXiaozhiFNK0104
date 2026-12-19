// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "cover_art.h"

#include "flac_file.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <esp_jpeg_dec.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/task.h>

#include <sdkconfig.h>

namespace {
constexpr char TAG[] = "CoverArt";
constexpr uint32_t kMaxTagBytes = 4 * 1024 * 1024;
constexpr uint32_t kMaxPictureBytes = 2 * 1024 * 1024;
constexpr int kMaxFrames = 64;

struct PsramBuffer {
    uint8_t* data = nullptr;
    explicit PsramBuffer(size_t size)
        : data(static_cast<uint8_t*>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT))) {}
    ~PsramBuffer() { heap_caps_free(data); }
    PsramBuffer(const PsramBuffer&) = delete;
    PsramBuffer& operator=(const PsramBuffer&) = delete;
};

uint32_t Synchsafe(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0] & 0x7f) << 21) | (static_cast<uint32_t>(p[1] & 0x7f) << 14) |
           (static_cast<uint32_t>(p[2] & 0x7f) << 7) | (p[3] & 0x7f);
}
uint32_t BigEndian32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

// Offset of the picture data inside an APIC (v2.3/2.4) or PIC (v2.2) body.
size_t PictureDataOffset(const uint8_t* body, size_t size, bool v22) {
    if (size < 4) return size;
    const uint8_t encoding = body[0];
    size_t pos = 1;
    if (v22) {
        pos += 3;  // image format, e.g. "JPG"
    } else {
        while (pos < size && body[pos] != 0) ++pos;  // MIME type
        ++pos;
    }
    ++pos;  // picture type
    if (encoding == 1 || encoding == 2) {
        // UTF-16 description, terminated by a zero code unit.
        while (pos + 1 < size && !(body[pos] == 0 && body[pos + 1] == 0)) pos += 2;
        pos += 2;
    } else {
        while (pos < size && body[pos] != 0) ++pos;
        ++pos;
    }
    return pos;
}

// Reads the first JPEG picture of the FLAC metadata or the ID3v2 tag into `out` (PSRAM). The
// frames are skipped with fseek; only the picture is read.
bool ReadJpegPicture(const std::string& path, std::unique_ptr<PsramBuffer>& out, size_t& out_size) {
    FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) return false;
    bool found = false;
    if (const uint32_t size = flac::FindJpeg(file); size > 0 && size <= kMaxPictureBytes) {
        auto body = std::make_unique<PsramBuffer>(size);
        if (body->data != nullptr && std::fread(body->data, 1, size, file) == size) {
            out_size = size;
            out = std::move(body);
            found = true;
        }
        std::fclose(file);
        return found;
    }
    std::fseek(file, 0, SEEK_SET);
    uint8_t header[10];
    if (std::fread(header, 1, sizeof(header), file) == sizeof(header) && std::memcmp(header, "ID3", 3) == 0 &&
        header[3] >= 2 && header[3] <= 4 && (header[5] & 0x80) == 0) {
        const int version = header[3];
        const bool v22 = version == 2;
        const uint32_t tag_size = Synchsafe(header + 6);
        uint32_t pos = 0;
        if (tag_size > 0 && tag_size <= kMaxTagBytes) {
            if ((header[5] & 0x40) != 0 && version >= 3) {
                uint8_t ext[4];
                if (std::fread(ext, 1, 4, file) == 4) {
                    const uint32_t ext_size = version == 4 ? Synchsafe(ext) : BigEndian32(ext) + 4;
                    pos = ext_size;
                    std::fseek(file, 10 + static_cast<long>(pos), SEEK_SET);
                }
            }
            const uint32_t frame_header_size = v22 ? 6 : 10;
            int frames = 0;
            while (!found && pos + frame_header_size <= tag_size && frames++ < kMaxFrames) {
                uint8_t fh[10];
                if (std::fread(fh, 1, frame_header_size, file) != frame_header_size || fh[0] == 0) break;
                const uint32_t size = v22 ? (static_cast<uint32_t>(fh[3]) << 16) | (fh[4] << 8) | fh[5]
                                          : (version == 4 ? Synchsafe(fh + 4) : BigEndian32(fh + 4));
                pos += frame_header_size;
                if (size == 0 || pos + size > tag_size) break;
                const bool picture = v22 ? std::memcmp(fh, "PIC", 3) == 0 : std::memcmp(fh, "APIC", 4) == 0;
                // Compressed, encrypted or unsynchronised frames are skipped.
                const uint8_t flags = v22 ? 0 : fh[9];
                const bool unsupported = version == 3 ? (flags & 0xC0) != 0 : version == 4 && (flags & 0x0E) != 0;
                if (picture && !unsupported && size <= kMaxPictureBytes) {
                    auto body = std::make_unique<PsramBuffer>(size);
                    if (body->data != nullptr && std::fread(body->data, 1, size, file) == size) {
                        size_t skip = version == 4 && (flags & 0x01) ? 4 : 0;  // data length indicator
                        skip += PictureDataOffset(body->data + skip, size - skip, v22);
                        if (skip + 4 < size && body->data[skip] == 0xFF && body->data[skip + 1] == 0xD8) {
                            out_size = size - skip;
                            std::memmove(body->data, body->data + skip, out_size);
                            out = std::move(body);
                            found = true;
                        }
                        pos += size;
                        continue;
                    }
                    break;
                }
                if (std::fseek(file, static_cast<long>(size), SEEK_CUR) != 0) break;
                pos += size;
            }
        }
    }
    std::fclose(file);
    return found;
}

int RoundUp8(int value) { return (value + 7) & ~7; }

bool IsUrl(const std::string& path) { return path.rfind("http://", 0) == 0 || path.rfind("https://", 0) == 0; }

#if CONFIG_FNK_AUDIUS_MUSIC
// One bounded download of a cover picture (150 px, a few KB: WebP of the online catalog, JPEG of Audius).
bool Download(const std::string& url, std::string& body) {
    constexpr size_t kMaxDownloadBytes = 96 * 1024;
    esp_http_client_config_t config = {};
    config.url = url.c_str();
    config.method = HTTP_METHOD_GET;
    config.timeout_ms = 8000;
    config.buffer_size = 2048;
    config.buffer_size_tx = 1024;
    if (url.rfind("https://", 0) == 0) config.crt_bundle_attach = esp_crt_bundle_attach;
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == nullptr) return false;
    esp_http_client_set_header(client, "User-Agent", "Mozilla/5.0");
    esp_http_client_set_header(client, "Accept", "image/webp,*/*");
    bool ok = false;
    if (esp_http_client_open(client, 0) == ESP_OK) {
        const int64_t length = esp_http_client_fetch_headers(client);
        const int status = esp_http_client_get_status_code(client);
        if (status == 200 && length <= static_cast<int64_t>(kMaxDownloadBytes)) {
            char chunk[1024];
            while (true) {
                const int n = esp_http_client_read(client, chunk, sizeof(chunk));
                if (n < 0) { body.clear(); break; }
                if (n == 0) { ok = !body.empty(); break; }
                body.append(chunk, n);
                if (body.size() > kMaxDownloadBytes) { body.clear(); break; }
            }
        } else {
            ESP_LOGW(TAG, "cover request: status %d length %lld", status, static_cast<long long>(length));
        }
        esp_http_client_close(client);
    }
    esp_http_client_cleanup(client);
    return ok;
}
#else
// Builds without music online fetch no covers from the network.
bool Download(const std::string&, std::string&) { return false; }
#endif

uint8_t* DecodeWebp(const std::string&, int&, int&) { return nullptr; }

// Centre crop to a square, nearest-neighbour resize to side x side (PSRAM).
uint8_t* MakeSquare(const uint16_t* source, int width, int height, int side) {
    auto* pixels = static_cast<uint16_t*>(
        heap_caps_malloc(static_cast<size_t>(side) * side * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (pixels == nullptr) return nullptr;
    const int crop = std::min(width, height);
    const int x0 = (width - crop) / 2;
    const int y0 = (height - crop) / 2;
    for (int y = 0; y < side; ++y) {
        const int sy = y0 + y * crop / side;
        for (int x = 0; x < side; ++x) pixels[y * side + x] = source[sy * width + x0 + x * crop / side];
    }
    return reinterpret_cast<uint8_t*>(pixels);
}

// Decodes the JPEG, scaled down by the decoder (to a multiple of 8, at most
// 1/8) as close to `side` as it allows. Returns the RGB565 buffer.
uint8_t* DecodeJpeg(uint8_t* data, size_t size, int side, int& width, int& height) {
    jpeg_dec_config_t config = DEFAULT_JPEG_DEC_CONFIG();
    config.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    jpeg_dec_handle_t decoder = nullptr;
    if (jpeg_dec_open(&config, &decoder) != JPEG_ERR_OK) return nullptr;
    jpeg_dec_io_t io = {};
    io.inbuf = data;
    io.inbuf_len = static_cast<int>(size);
    jpeg_dec_header_info_t info = {};
    const bool header_ok = jpeg_dec_parse_header(decoder, &io, &info) == JPEG_ERR_OK;
    jpeg_dec_close(decoder);
    if (!header_ok || info.width == 0 || info.height == 0) return nullptr;

    for (int attempt = 0; attempt < 2; ++attempt) {
        config = DEFAULT_JPEG_DEC_CONFIG();
        config.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
        width = info.width;
        height = info.height;
        const int shorter = std::min(width, height);
        if (attempt == 0 && shorter > side) {
            const float scale = std::max(static_cast<float>(side) / shorter, 0.125f);
            const int sw = RoundUp8(static_cast<int>(width * scale + 0.999f));
            const int sh = RoundUp8(static_cast<int>(height * scale + 0.999f));
            if (sw < width && sh < height) {
                config.scale.width = sw;
                config.scale.height = sh;
                width = sw;
                height = sh;
            }
        } else if (attempt == 1 && static_cast<size_t>(width) * height * 2 > 4 * 1024 * 1024) {
            return nullptr;  // too big to decode unscaled
        }
        if (jpeg_dec_open(&config, &decoder) != JPEG_ERR_OK) return nullptr;
        io = {};
        io.inbuf = data;
        io.inbuf_len = static_cast<int>(size);
        int out_len = 0;
        uint8_t* out = nullptr;
        if (jpeg_dec_parse_header(decoder, &io, &info) == JPEG_ERR_OK &&
            jpeg_dec_get_outbuf_len(decoder, &out_len) == JPEG_ERR_OK && out_len > 0 &&
            (out = static_cast<uint8_t*>(jpeg_calloc_align(out_len, 16))) != nullptr) {
            io.outbuf = out;
            if (jpeg_dec_process(decoder, &io) == JPEG_ERR_OK) {
                jpeg_dec_close(decoder);
                return out;
            }
            jpeg_free_align(out);
        }
        jpeg_dec_close(decoder);
        if (config.scale.width == 0) break;  // unscaled already failed
    }
    return nullptr;
}

}  // namespace

CoverImage::~CoverImage() { heap_caps_free(pixels); }

CoverArt& CoverArt::GetInstance() {
    static CoverArt instance;
    return instance;
}

void CoverArt::Request(const std::string& path, int side) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (path == wanted_path_ && side == wanted_side_) return;
    wanted_path_ = path;
    wanted_side_ = side;
    loaded_path_.clear();  // a path asked again after another one is reloaded
    result_.reset();
    if (busy_ || path.empty()) return;
    StartTaskLocked(IsUrl(path));
}

void CoverArt::StartTaskLocked(bool url) {
    busy_ = true;
    // Short-lived: loads and decodes, then exits.
    const BaseType_t created =
        url ? xTaskCreatePinnedToCoreWithCaps(NetTaskEntry, "cover_net", 12288, this, 1, nullptr, 0,
                                              MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
            : xTaskCreatePinnedToCore(FileTaskEntry, "cover_art", 8192, this, 2, nullptr, 0);
    if (created != pdPASS) {
        busy_ = false;
        ESP_LOGW(TAG, "Unable to create the cover task");
    }
}

std::unique_ptr<CoverImage> CoverArt::Take() {
    std::lock_guard<std::mutex> lock(mutex_);
    return std::move(result_);
}

void CoverArt::FileTaskEntry(void* arg) {
    static_cast<CoverArt*>(arg)->Run(false);
    vTaskDelete(nullptr);
}

void CoverArt::NetTaskEntry(void* arg) {
    static_cast<CoverArt*>(arg)->Run(true);
    vTaskDeleteWithCaps(nullptr);
}

void CoverArt::Run(bool url) {
    while (true) {
        std::string path;
        int side = 0;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            path = wanted_path_;
            side = wanted_side_;
            if (path.empty() || path == loaded_path_) {
                busy_ = false;
                return;
            }
            if (IsUrl(path) != url) {
                // The other kind of source: hand over to its task.
                StartTaskLocked(!url);
                return;
            }
        }
        auto image = std::make_unique<CoverImage>();
        image->path = path;
        image->side = side;
        if (side > 0 && url) {
            std::string body;
            int width = 0;
            int height = 0;
            const bool loaded = Download(path, body);
            const bool jpeg = loaded && body.size() > 4 && static_cast<uint8_t>(body[0]) == 0xFF &&
                              static_cast<uint8_t>(body[1]) == 0xD8;
            uint8_t* decoded = nullptr;
            if (jpeg) decoded = DecodeJpeg(reinterpret_cast<uint8_t*>(body.data()), body.size(), side, width, height);
            else if (loaded) decoded = DecodeWebp(body, width, height);
            body = std::string();
            if (decoded != nullptr) {
                image->pixels = MakeSquare(reinterpret_cast<const uint16_t*>(decoded), width, height, side);
                if (jpeg) jpeg_free_align(decoded);
                else heap_caps_free(decoded);
            }
        } else if (side > 0) {
            std::unique_ptr<PsramBuffer> jpeg;
            size_t jpeg_size = 0;
            if (ReadJpegPicture(path, jpeg, jpeg_size)) {
                int width = 0;
                int height = 0;
                uint8_t* decoded = DecodeJpeg(jpeg->data, jpeg_size, side, width, height);
                jpeg.reset();
                if (decoded != nullptr) {
                    image->pixels = MakeSquare(reinterpret_cast<const uint16_t*>(decoded), width, height, side);
                    jpeg_free_align(decoded);
                }
            }
        }
        ESP_LOGI(TAG, "COVER_ART %s path=%s", image->pixels ? "ok" : "none", path.c_str());
        std::lock_guard<std::mutex> lock(mutex_);
        loaded_path_ = path;
        if (path == wanted_path_ && side == wanted_side_) result_ = std::move(image);
    }
}
