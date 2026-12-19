// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "media_audio_output.h"

#include "application.h"
#include "audio_codec.h"

#include <esp_ae_rate_cvt.h>
#include <esp_log.h>
#include <decoder/impl/esp_aac_dec.h>
#include <decoder/impl/esp_flac_dec.h>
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

    void InitializeEarly(uint32_t source_rate, uint32_t target_rate, uint8_t channels) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (handle_ != nullptr && source_rate_ == source_rate && target_rate_ == target_rate &&
            channels_ == channels)
            return;
        Close();
        esp_ae_rate_cvt_cfg_t config = {
            .src_rate = source_rate,
            .dest_rate = target_rate,
            .channel = channels,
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
        channels_ = channels;
    }

    void ResetStream() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (handle_ != nullptr)
            esp_ae_rate_cvt_reset(handle_);
    }

    // input_frames frames of `channels` interleaved samples; the output has the
    // same channel count.
    bool Process(const int16_t* input, size_t input_frames, uint8_t channels, uint32_t source_rate,
                 uint32_t target_rate, std::vector<int16_t>& output) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (input == nullptr || input_frames == 0 || (channels != 1 && channels != 2) ||
            source_rate < kMinMediaSampleRate || source_rate > kMaxMediaSampleRate ||
            target_rate < kMinMediaSampleRate || target_rate > kMaxMediaSampleRate ||
            input_frames > kMaxMediaPcmSamples) {
            ESP_LOGW(TAG, "Rejecting invalid media PCM rate=%lu->%lu frames=%u channels=%u",
                     static_cast<unsigned long>(source_rate), static_cast<unsigned long>(target_rate),
                     static_cast<unsigned>(input_frames), static_cast<unsigned>(channels));
            output.clear();
            return false;
        }
        if (source_rate == target_rate) {
            output.assign(input, input + input_frames * channels);
            return true;
        }
        if (handle_ == nullptr || source_rate_ != source_rate || target_rate_ != target_rate ||
            channels_ != channels) {
            Close();
            esp_ae_rate_cvt_cfg_t config = {
                .src_rate = source_rate,
                .dest_rate = target_rate,
                .channel = channels,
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
            channels_ = channels;
            ESP_LOGI(TAG, "Stateful media resampler: %lu -> %lu Hz, %s, quality=3, memory mode",
                     static_cast<unsigned long>(source_rate),
                     static_cast<unsigned long>(target_rate), channels == 2 ? "stereo" : "mono");
        }
        // The converter counts frames (one sample of every channel).
        uint32_t output_capacity = 0;
        const esp_ae_err_t size_result = esp_ae_rate_cvt_get_max_out_sample_num(
            handle_, static_cast<uint32_t>(input_frames), &output_capacity);
        if (size_result != ESP_AE_ERR_OK || output_capacity == 0 ||
            output_capacity > kMaxMediaPcmSamples)
            return false;
        output.resize(static_cast<size_t>(output_capacity) * channels);
        uint32_t output_samples = output_capacity;
        const esp_ae_err_t process_result = esp_ae_rate_cvt_process(
            handle_, const_cast<int16_t*>(input), static_cast<uint32_t>(input_frames),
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
        output.resize(static_cast<size_t>(output_samples) * channels);
        return true;
    }

private:
    void Close() {
        if (handle_ != nullptr)
            esp_ae_rate_cvt_close(handle_);
        handle_ = nullptr;
        source_rate_ = target_rate_ = 0;
        channels_ = 0;
    }
    std::mutex mutex_;
    esp_ae_rate_cvt_handle_t handle_ = nullptr;
    uint32_t source_rate_ = 0;
    uint32_t target_rate_ = 0;
    uint8_t channels_ = 0;
};

MediaRateConverter& GetMediaRateConverter() {
    static MediaRateConverter converter;
    return converter;
}
}  // namespace

void InitializeMediaRateConverterEarly(uint32_t source_rate, uint32_t target_rate) {
    GetMediaRateConverter().InitializeEarly(source_rate, target_rate, 1);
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
        const esp_audio_err_t flac_result = esp_flac_dec_register();
        if (flac_result != ESP_AUDIO_ERR_OK) {
            ESP_LOGW(TAG, "FLAC decoder registration returned: %d", static_cast<int>(flac_result));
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

    // Keep L/R only when the output can play them; every other output gets
    // the mono mix it always had.
    const bool keep_stereo = channels == 2 && codec->stereo_media_output();
    const uint8_t out_channels = keep_stereo ? 2 : 1;
    std::vector<int16_t> mono;
    const int16_t* samples = pcm_data;
    const size_t frames = num_samples / channels;
    if (channels == 2 && !keep_stereo) {
        mono.resize(frames);
        for (size_t i = 0; i < frames; ++i) {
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
    if (!GetMediaRateConverter().Process(samples, frames, out_channels, sample_rate, target_rate,
                                         output) ||
        output.empty()) {
        return;
    }
    const size_t out_frames = output.size() / out_channels;

    const uint32_t duration_ms = static_cast<uint32_t>(out_frames * 1000ULL / target_rate);
    const bool stream_start = stream_start_pending.load(std::memory_order_acquire);
    if (audio_service.PushPlaybackTask(std::move(output), true, is_radio, duration_ms,
                                       stream_start, stream_generation, out_channels) &&
        stream_start) {
        stream_start_pending.store(false, std::memory_order_release);
    }
}
