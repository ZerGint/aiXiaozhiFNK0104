// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "spectrum_analyzer.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace {
constexpr char TAG[] = "Spectrum";
constexpr float kPi = 3.14159265358979323846f;
constexpr size_t kWindow = 1024;
constexpr float kMinHz = 60.0f;
constexpr float kMaxHz = 10000.0f;
}  // namespace

SpectrumAnalyzer& SpectrumAnalyzer::GetInstance() {
    static SpectrumAnalyzer analyzer;
    return analyzer;
}

void SpectrumAnalyzer::SetUser(uint8_t user, bool on) {
    const uint8_t users = on ? (users_.fetch_or(user) | user) : (users_.fetch_and(~user) & ~user);
    Apply(users != 0);
}

void SpectrumAnalyzer::Apply(bool enabled) {
    if (enabled == enabled_.load(std::memory_order_acquire)) return;
    if (enabled && !task_started_.load(std::memory_order_acquire)) {
        if (pcm_ == nullptr)
            pcm_ = static_cast<int16_t*>(heap_caps_calloc(kWindow, sizeof(int16_t), MALLOC_CAP_SPIRAM));
        if (scratch_ == nullptr)
            scratch_ = static_cast<float*>(heap_caps_calloc(3 * kWindow, sizeof(float), MALLOC_CAP_SPIRAM));
        if (pcm_ == nullptr || scratch_ == nullptr) {
            ESP_LOGW(TAG, "No PSRAM for the FFT buffers; equalizer stays flat");
            return;
        }
        // Below the audio and UI tasks: the equalizer must never starve them.
        if (xTaskCreatePinnedToCoreWithCaps(TaskEntry, "spectrum", 4096, this, 1, nullptr, 0,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            ESP_LOGW(TAG, "Unable to create the analyzer task");
            return;
        }
        task_started_.store(true, std::memory_order_release);
    }
    if (!enabled) Clear();
    enabled_.store(enabled, std::memory_order_release);
}

void SpectrumAnalyzer::Clear() {
    for (int attempt = 0; attempt < 8; ++attempt) {
        if (!lock_.test_and_set(std::memory_order_acquire)) {
            output_.fill(0.0f);
            buffered_ = 0;
            lock_.clear(std::memory_order_release);
            return;
        }
        taskYIELD();
    }
}

void SpectrumAnalyzer::Feed(const int16_t* samples, size_t count, uint32_t sample_rate) {
    if (!enabled_.load(std::memory_order_acquire) || samples == nullptr || count == 0 || pcm_ == nullptr) return;
    if (lock_.test_and_set(std::memory_order_acquire)) return;  // never wait in the audio path
    sample_rate_.store(sample_rate, std::memory_order_relaxed);
    // Keep the newest kWindow samples.
    if (count >= kWindow) {
        std::memcpy(pcm_, samples + (count - kWindow), kWindow * sizeof(int16_t));
        buffered_ = kWindow;
    } else {
        if (buffered_ + count > kWindow) {
            const size_t drop = buffered_ + count - kWindow;
            std::memmove(pcm_, pcm_ + drop, (buffered_ - drop) * sizeof(int16_t));
            buffered_ -= drop;
        }
        std::memcpy(pcm_ + buffered_, samples, count * sizeof(int16_t));
        buffered_ += count;
    }
    if (buffered_ == kWindow) generation_.fetch_add(1, std::memory_order_release);
    lock_.clear(std::memory_order_release);
}

void SpectrumAnalyzer::FeedStereo(const int16_t* frames, size_t frame_count, uint32_t sample_rate) {
    if (!enabled_.load(std::memory_order_acquire) || frames == nullptr || frame_count == 0 || pcm_ == nullptr) return;
    if (lock_.test_and_set(std::memory_order_acquire)) return;  // never wait in the audio path
    sample_rate_.store(sample_rate, std::memory_order_relaxed);
    // Only the newest kWindow frames matter; mix them straight into pcm_.
    size_t count = frame_count;
    if (count >= kWindow) {
        frames += (count - kWindow) * 2;
        count = kWindow;
        buffered_ = 0;
    } else if (buffered_ + count > kWindow) {
        const size_t drop = buffered_ + count - kWindow;
        std::memmove(pcm_, pcm_ + drop, (buffered_ - drop) * sizeof(int16_t));
        buffered_ -= drop;
    }
    for (size_t i = 0; i < count; ++i) {
        pcm_[buffered_ + i] = static_cast<int16_t>((static_cast<int32_t>(frames[i * 2]) + frames[i * 2 + 1]) / 2);
    }
    buffered_ += count;
    if (buffered_ == kWindow) generation_.fetch_add(1, std::memory_order_release);
    lock_.clear(std::memory_order_release);
}

bool SpectrumAnalyzer::ReadBands(std::array<float, kBands>& bands) {
    if (lock_.test_and_set(std::memory_order_acquire)) return false;
    bands = output_;
    lock_.clear(std::memory_order_release);
    return true;
}

void SpectrumAnalyzer::TaskEntry(void* arg) {
    static_cast<SpectrumAnalyzer*>(arg)->Run();
}

void SpectrumAnalyzer::Run() {
    float* const real = scratch_;
    float* const imag = real + kWindow;
    float* const hann = imag + kWindow;
    for (size_t i = 0; i < kWindow; ++i) hann[i] = 0.5f - 0.5f * std::cos(2.0f * kPi * i / (kWindow - 1));
    std::array<size_t, kBands> first{};
    std::array<size_t, kBands> last{};
    uint32_t tables_rate = 0;
    std::array<float, kBands> smoothed{};
    std::array<float, kBands> average_db{};
    bool average_ready = false;
    float agc_top_db = -60.0f;
    uint32_t processed = 0;

    while (true) {
        if (!enabled_.load(std::memory_order_acquire)) {
            smoothed.fill(0.0f);
            average_ready = false;
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        const uint32_t generation = generation_.load(std::memory_order_acquire);
        if (generation == processed) {
            // No new audio (paused, buffering): let the bars fall.
            for (auto& value : smoothed) value *= 0.9f;
            if (!lock_.test_and_set(std::memory_order_acquire)) {
                output_ = smoothed;
                lock_.clear(std::memory_order_release);
            }
            vTaskDelay(pdMS_TO_TICKS(40));
            continue;
        }
        const uint32_t rate = std::max<uint32_t>(8000, sample_rate_.load(std::memory_order_relaxed));
        if (rate != tables_rate) {
            // Logarithmic bands between kMinHz and kMaxHz.
            const float top = std::min(kMaxHz, rate * 0.45f);
            for (size_t band = 0; band < kBands; ++band) {
                const float lo = kMinHz * std::pow(top / kMinHz, static_cast<float>(band) / kBands);
                const float hi = kMinHz * std::pow(top / kMinHz, static_cast<float>(band + 1) / kBands);
                first[band] = std::max<size_t>(1, static_cast<size_t>(lo * kWindow / rate));
                last[band] = std::min<size_t>(kWindow / 2, static_cast<size_t>(hi * kWindow / rate));
                if (last[band] <= first[band]) last[band] = std::min<size_t>(kWindow / 2, first[band] + 1);
            }
            tables_rate = rate;
        }
        if (lock_.test_and_set(std::memory_order_acquire)) {
            vTaskDelay(pdMS_TO_TICKS(1));
            continue;
        }
        for (size_t i = 0; i < kWindow; ++i) {
            real[i] = static_cast<float>(pcm_[i]) * hann[i];
            imag[i] = 0.0f;
        }
        lock_.clear(std::memory_order_release);
        processed = generation;

        // In-place radix-2 FFT.
        for (size_t i = 1, j = 0; i < kWindow; ++i) {
            size_t bit = kWindow >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) {
                std::swap(real[i], real[j]);
                std::swap(imag[i], imag[j]);
            }
        }
        for (size_t len = 2; len <= kWindow; len <<= 1) {
            const float angle = -2.0f * kPi / static_cast<float>(len);
            const float wr = std::cos(angle), wi = std::sin(angle);
            for (size_t base = 0; base < kWindow; base += len) {
                float ur = 1.0f, ui = 0.0f;
                for (size_t k = 0; k < len / 2; ++k) {
                    const size_t a = base + k, b = a + len / 2;
                    const float vr = real[b] * ur - imag[b] * ui;
                    const float vi = real[b] * ui + imag[b] * ur;
                    real[b] = real[a] - vr;
                    imag[b] = imag[a] - vi;
                    real[a] += vr;
                    imag[a] += vi;
                    const float next = ur * wr - ui * wi;
                    ui = ur * wi + ui * wr;
                    ur = next;
                }
            }
        }
        // dB with a treble tilt, an AGC on the loudest band and the contrast
        // to each band's slow average, so every band moves with the beat.
        std::array<float, kBands> db{};
        float top_db = -200.0f;
        for (size_t band = 0; band < kBands; ++band) {
            float peak = 0.0f;
            for (size_t bin = first[band]; bin <= last[band]; ++bin)
                peak = std::max(peak, std::sqrt(real[bin] * real[bin] + imag[bin] * imag[bin]));
            db[band] = 20.0f * std::log10(peak / (32768.0f * 256.0f) + 1e-6f) +
                       18.0f * static_cast<float>(band) / (kBands - 1);
            top_db = std::max(top_db, db[band]);
        }
        agc_top_db = std::max(top_db, agc_top_db - 0.2f);
        for (size_t band = 0; band < kBands; ++band) {
            const float level = std::clamp((db[band] - (agc_top_db - 28.0f)) / 28.0f, 0.0f, 1.0f);
            if (!average_ready) average_db[band] = db[band];
            average_db[band] += (db[band] - average_db[band]) * 0.02f;
            const float contrast = std::clamp(0.4f + (db[band] - average_db[band]) / 9.0f, 0.0f, 1.0f);
            const float value =
                std::clamp(0.3f * std::pow(level, 1.5f) + 0.7f * contrast * std::sqrt(level), 0.0f, 1.0f);
            smoothed[band] += (value - smoothed[band]) * (value > smoothed[band] ? 0.55f : 0.12f);
        }
        average_ready = true;
        if (!lock_.test_and_set(std::memory_order_acquire)) {
            output_ = smoothed;
            lock_.clear(std::memory_order_release);
        }
        vTaskDelay(pdMS_TO_TICKS(40));
    }
}
