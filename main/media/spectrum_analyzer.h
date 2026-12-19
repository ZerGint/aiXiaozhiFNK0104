// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef SPECTRUM_ANALYZER_H
#define SPECTRUM_ANALYZER_H

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

// Spectrum of the media PCM for the player's equalizer (ported from the
// espP4_AI radio spectrum analyzer, fewer bands). Feed() is called from the
// audio output task just before the sound is played and never waits; a low-priority task (PSRAM stack and
// buffers, created on first use) runs a 1024-point FFT on the newest window
// and publishes smoothed band levels 0..1. Idle unless the UI enables it.
class SpectrumAnalyzer {
public:
    static constexpr size_t kBands = 12;
    static SpectrumAnalyzer& GetInstance();

    // The equalizer is on screen. Disabling clears the bands.
    void SetEnabled(bool enabled) { SetUser(kUserEqualizer, enabled); }
    // The AI face listens for beats while music plays.
    void SetFaceEnabled(bool enabled) { SetUser(kUserFace, enabled); }
    // Media PCM (mono) after rate conversion. Cheap when disabled.
    void Feed(const int16_t* samples, size_t count, uint32_t sample_rate);
    // Interleaved L/R media PCM; mixed down to mono as it is buffered.
    void FeedStereo(const int16_t* frames, size_t frame_count, uint32_t sample_rate);
    // Latest levels 0..1; false when the data is momentarily locked.
    bool ReadBands(std::array<float, kBands>& bands);

private:
    static constexpr uint8_t kUserEqualizer = 1, kUserFace = 2;
    SpectrumAnalyzer() = default;
    void SetUser(uint8_t user, bool on);
    void Apply(bool enabled);
    std::atomic<uint8_t> users_{0};
    static void TaskEntry(void* arg);
    void Run();
    void Clear();

    std::atomic<bool> enabled_{false};
    std::atomic<bool> task_started_{false};
    std::atomic<uint32_t> generation_{0};
    std::atomic<uint32_t> sample_rate_{24000};
    std::atomic_flag lock_ = ATOMIC_FLAG_INIT;
    int16_t* pcm_ = nullptr;       // kWindow samples, PSRAM
    size_t buffered_ = 0;
    float* scratch_ = nullptr;     // real, imag, window: 3 * kWindow, PSRAM
    std::array<float, kBands> output_{};
};

#endif  // SPECTRUM_ANALYZER_H
