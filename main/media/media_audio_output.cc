// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "media_audio_output.h"

#include "application.h"
#include "audio_codec.h"
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
#include "spectrum_analyzer.h"
#endif

#include <esp_ae_rate_cvt.h>
#include <esp_log.h>
#include <decoder/impl/esp_aac_dec.h>
#include <decoder/impl/esp_mp3_dec.h>
#include <simple_dec/esp_audio_simple_dec_default.h>

#include <atomic>
#include <mutex>
#include <utility>
#include <vector>

namespace {
constexpr char TAG[] = "MediaAudioOutput";
constexpr size_t kMaxMediaPcmSamples = 48000 * 120 / 1000;
constexpr uint32_t kMinMediaSampleRate = 8000;
constexpr uint32_t kMaxMediaSampleRate = 48000;
std::atomic<bool> stream_start_pending{false};

class MediaRateConverter {
public:
    ~MediaRateConverter() { Close(); }

    void InitializeEarly(uint32_t source_rate, uint32_t target_rate) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (handle_ != nullptr && source_rate_ == source_rate && target_rate_ == target_rate)
            return;
        Close();
        esp_ae_rate_cvt_cfg_t config = {
            .src_rate = source_rate,
            .dest_rate = target_rate,
            .channel = 1,
            .bits_per_sample = 16,
            .complexity = 3,
            .perf_type = ESP_AE_RATE_CVT_PERF_TYPE_MEMORY,
        };
        const esp_ae_err_t result = esp_ae_rate_cvt_open(&config, &handle_);
        if (result != ESP_AE_ERR_OK || handle_ == nullptr) {
            ESP_LOGE(TAG, "Early media rate converter creation failed: %d", static_cast<int>(result));
            handle_ = nullptr;
            return;
        }
        source_rate_ = source_rate;
        target_rate_ = target_rate;
    }

    void ResetStream() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (handle_ != nullptr)
            esp_ae_rate_cvt_reset(handle_);
    }

    bool Process(const int16_t* input, size_t input_samples, uint32_t source_rate,
                 uint32_t target_rate, std::vector<int16_t>& output) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (input == nullptr || input_samples == 0 || source_rate < kMinMediaSampleRate ||
            source_rate > kMaxMediaSampleRate || target_rate < kMinMediaSampleRate ||
            target_rate > kMaxMediaSampleRate || input_samples > kMaxMediaPcmSamples) {
            ESP_LOGW(TAG, "Rejecting invalid media PCM rate=%lu->%lu samples=%u",
                     static_cast<unsigned long>(source_rate), static_cast<unsigned long>(target_rate),
                     static_cast<unsigned>(input_samples));
            output.clear();
            return false;
        }
        if (source_rate == target_rate) {
            output.assign(input, input + input_samples);
            return true;
        }
        if (handle_ == nullptr || source_rate_ != source_rate || target_rate_ != target_rate) {
            Close();
            esp_ae_rate_cvt_cfg_t config = {
                .src_rate = source_rate,
                .dest_rate = target_rate,
                .channel = 1,
                .bits_per_sample = 16,
                .complexity = 3,
                .perf_type = ESP_AE_RATE_CVT_PERF_TYPE_MEMORY,
            };
            const esp_ae_err_t result = esp_ae_rate_cvt_open(&config, &handle_);
            if (result != ESP_AE_ERR_OK || handle_ == nullptr) {
                ESP_LOGE(TAG, "Unable to create media rate converter %lu -> %lu: %d",
                         static_cast<unsigned long>(source_rate),
                         static_cast<unsigned long>(target_rate), static_cast<int>(result));
                handle_ = nullptr;
                return false;
            }
            source_rate_ = source_rate;
            target_rate_ = target_rate;
            ESP_LOGI(TAG, "Stateful media resampler: %lu -> %lu Hz, mono, quality=3, memory mode",
                     static_cast<unsigned long>(source_rate),
                     static_cast<unsigned long>(target_rate));
        }
        uint32_t output_capacity = 0;
        const esp_ae_err_t size_result = esp_ae_rate_cvt_get_max_out_sample_num(
            handle_, static_cast<uint32_t>(input_samples), &output_capacity);
        if (size_result != ESP_AE_ERR_OK || output_capacity == 0 ||
            output_capacity > kMaxMediaPcmSamples)
            return false;
        output.resize(output_capacity);
        uint32_t output_samples = output_capacity;
        const esp_ae_err_t process_result = esp_ae_rate_cvt_process(
            handle_, const_cast<int16_t*>(input), static_cast<uint32_t>(input_samples),
            output.data(), &output_samples);
        if (process_result != ESP_AE_ERR_OK) {
            ESP_LOGE(TAG, "Media rate conversion failed: %d", static_cast<int>(process_result));
            output.clear();
            return false;
        }
        if (output_samples > output_capacity) {
            ESP_LOGE(TAG, "Media rate converter returned %lu samples for %lu capacity",
                     static_cast<unsigned long>(output_samples),
                     static_cast<unsigned long>(output_capacity));
            output.clear();
            return false;
        }
        output.resize(output_samples);
        return true;
    }

private:
    void Close() {
        if (handle_ != nullptr)
            esp_ae_rate_cvt_close(handle_);
        handle_ = nullptr;
        source_rate_ = target_rate_ = 0;
    }
    std::mutex mutex_;
    esp_ae_rate_cvt_handle_t handle_ = nullptr;
    uint32_t source_rate_ = 0;
    uint32_t target_rate_ = 0;
};

MediaRateConverter& GetMediaRateConverter() {
    static MediaRateConverter converter;
    return converter;
}
}  // namespace

void InitializeMediaRateConverterEarly(uint32_t source_rate, uint32_t target_rate) {
    GetMediaRateConverter().InitializeEarly(source_rate, target_rate);
}

uint32_t BeginMediaPcmStream() {
    GetMediaRateConverter().ResetStream();
    stream_start_pending = true;
    return Application::GetInstance().GetAudioService().GetMediaGeneration();
}

void EnsureMp3DecoderRegistered() {
    static std::once_flag registration_once;
    std::call_once(registration_once, []() {
        const esp_audio_err_t mp3_result = esp_mp3_dec_register();
        if (mp3_result != ESP_AUDIO_ERR_OK) {
            ESP_LOGW(TAG, "MP3 decoder registration returned: %d", static_cast<int>(mp3_result));
        }
        const esp_audio_err_t aac_result = esp_aac_dec_register();
        if (aac_result != ESP_AUDIO_ERR_OK) {
            ESP_LOGW(TAG, "AAC decoder registration returned: %d", static_cast<int>(aac_result));
        }
        esp_audio_simple_dec_register_default();
    });
}

void PushMediaPcm(AudioCodec* codec, const int16_t* pcm_data, size_t num_samples, uint32_t channels,
                  uint32_t sample_rate, uint32_t target_rate, bool is_radio,
                  uint32_t stream_generation) {
    if (!codec || !pcm_data || num_samples == 0) {
        return;
    }

    if (channels != 1 && channels != 2) {
        ESP_LOGW(TAG, "Dropping media PCM with unsupported channels=%lu",
                 static_cast<unsigned long>(channels));
        return;
    }
    if (num_samples > kMaxMediaPcmSamples * channels) {
        ESP_LOGW(TAG, "Dropping oversized media PCM samples=%u channels=%lu",
                 static_cast<unsigned>(num_samples), static_cast<unsigned long>(channels));
        return;
    }
    if (channels == 2 && (num_samples & 1U) != 0) {
        ESP_LOGW(TAG, "Dropping media PCM with odd stereo sample count=%u",
                 static_cast<unsigned>(num_samples));
        return;
    }

    auto& audio_service = Application::GetInstance().GetAudioService();
    if (stream_generation != 0 &&
        audio_service.GetMediaGeneration() != stream_generation) {
        return;
    }

    if (!codec->output_enabled()) {
        codec->EnableOutput(true);
    }

    std::vector<int16_t> mono;
    const int16_t* samples = pcm_data;
    size_t count = num_samples;
    if (channels == 2) {
        count = num_samples / 2;
        mono.resize(count);
        for (size_t i = 0; i < count; ++i) {
            mono[i] = static_cast<int16_t>((static_cast<int32_t>(pcm_data[i * 2]) +
                                            static_cast<int32_t>(pcm_data[i * 2 + 1])) /
                                           2);
        }
        samples = mono.data();
    }

    if (sample_rate < kMinMediaSampleRate || sample_rate > kMaxMediaSampleRate ||
        target_rate < kMinMediaSampleRate || target_rate > kMaxMediaSampleRate) {
        ESP_LOGE(TAG, "Invalid media sample rate: %lu -> %lu",
                 static_cast<unsigned long>(sample_rate), static_cast<unsigned long>(target_rate));
        return;
    }

    std::vector<int16_t> output;
    if (!GetMediaRateConverter().Process(samples, count, sample_rate, target_rate, output) ||
        output.empty()) {
        return;
    }

#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    // The player's equalizer; returns at once unless it is on screen.
    SpectrumAnalyzer::GetInstance().Feed(output.data(), output.size(), target_rate);
#endif
    const uint32_t duration_ms = static_cast<uint32_t>(output.size() * 1000ULL / target_rate);
    const bool stream_start = stream_start_pending.load(std::memory_order_acquire);
    if (audio_service.PushPlaybackTask(std::move(output), true, is_radio, duration_ms,
                                       stream_start, stream_generation) && stream_start) {
        stream_start_pending.store(false, std::memory_order_release);
    }
}
