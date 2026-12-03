// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef COVER_ART_H
#define COVER_ART_H

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

// Cover art: the JPEG picture of a music file's ID3v2 tag (APIC / PIC), or a
// WebP picture downloaded over HTTP (music online, as in espP4_AI). Decoded on
// a short-lived low-priority task, centre-cropped and resized to a square
// RGB565 (little-endian) image in PSRAM. Only the latest request is kept. PNG
// pictures and files without a picture give no image.
struct CoverImage {
    std::string path;
    int side = 0;
    uint8_t* pixels = nullptr;  // side * side RGB565, PSRAM, owned
    ~CoverImage();
};

class CoverArt {
public:
    static CoverArt& GetInstance();

    // Loads the cover of `path` (a file, or an http(s) URL) at `side` px
    // unless it is already loaded or loading. Returns at once; call from the
    // UI task.
    void Request(const std::string& path, int side);
    // The finished result for the latest request, once: nullptr while it is
    // loading or when it was taken. A result with pixels == nullptr means
    // "no cover".
    std::unique_ptr<CoverImage> Take();

private:
    CoverArt() = default;
    // Files: internal stack (SD card). URLs: PSRAM stack (network, WebP).
    static void FileTaskEntry(void* arg);
    static void NetTaskEntry(void* arg);
    void StartTaskLocked(bool url);
    void Run(bool url);

    std::mutex mutex_;
    std::string wanted_path_;
    int wanted_side_ = 0;
    std::string loaded_path_;  // the request that the last result answered
    bool busy_ = false;
    std::unique_ptr<CoverImage> result_;
};

#endif  // COVER_ART_H
