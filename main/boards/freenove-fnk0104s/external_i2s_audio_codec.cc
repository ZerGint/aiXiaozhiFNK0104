// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "external_i2s_audio_codec.h"

#include "config.h"
#include "settings.h"

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace {
constexpr char kTag[] = "FnkExternalI2s";
constexpr int kVolumeMaximum = 100;
constexpr int kAiMinimumVolume = 20;
constexpr int kAiVolumeOffset = 20;
constexpr uint32_t kAiGainRampSamples = 480;
// 30 ms of sound in the DMA queue: the output task
// may be late by more than 10 ms (a log line, a busy core, a flash write).
constexpr int kDmaDescriptors = 6;
constexpr int kDmaFrames = 240;
// Writes closer than this belong to one continuous sound.
constexpr int64_t kContinuousGapUs = 200000;
constexpr int64_t kDropoutLogIntervalUs = 5000000;
constexpr uint32_t kDiagnosticIntervalUs = 1000000;
// With the external microphone the port runs all the time (the microphone
// needs the clocks), with 32-bit slots (an INMP441 needs 64 clocks a frame).
constexpr int64_t kMicLogIntervalUs = 5000000;
constexpr int kInternalMicGainMaxDb = 30;  // ES8311 REG17 boost (up to 32 dB)
constexpr int kExternalMicGainMaxDb = 30;  // software gain of the external microphone

int AiLogicalVolume(int user_volume) {
    return user_volume == 0 ? 0 : std::max(kAiMinimumVolume, user_volume - kAiVolumeOffset);
}

Es8311AudioCodec* g_mic_codec = nullptr;

const char* MicGainKey() { return FnkExternalMicSelected() ? "mic_gain_ext" : "mic_gain_int"; }

int DefaultMicGainDb() {
    return FnkExternalMicSelected() ? EXTERNAL_I2S_MIC_GAIN_DB
                                    : static_cast<int>(std::lround(FNK_MIC_DIGITAL_BOOST_DB));
}

void ApplyMicGainTo(Es8311AudioCodec* codec, int db) {
    if (codec == nullptr) return;
    if (FnkExternalMicSelected()) {
        static_cast<FnkExternalI2sAudioCodec*>(codec)->SetExternalMicGainDb(db);
    } else {
        codec->SetInputDigitalBoost(static_cast<float>(db));
    }
}

float PeakDbfs(int32_t peak) {
    return peak > 0 ? 20.0f * std::log10(static_cast<float>(peak) / 8388608.0f) : -144.0f;
}
}  // namespace

bool FnkExternalAmpSelected() {
    static const bool external = Settings("audio").GetBool("external_amp", false);
    return external;
}

void FnkSelectExternalAmp(bool external) {
    Settings settings("audio", true);
    settings.SetBool("external_amp", external);
}

bool FnkExternalDacSelected() {
    static const bool stereo_dac = Settings("audio").GetBool("external_dac", false);
    return stereo_dac;
}

void FnkSelectExternalDac(bool stereo_dac) {
    Settings settings("audio", true);
    settings.SetBool("external_dac", stereo_dac);
}

bool FnkExternalMicSelected() {
    static const bool external = Settings("audio").GetBool("external_mic", false);
    return external;
}

void FnkSelectExternalMic(bool external) {
    Settings settings("audio", true);
    settings.SetBool("external_mic", external);
}

int FnkMicGainMaxDb() {
    return FnkExternalMicSelected() ? kExternalMicGainMaxDb : kInternalMicGainMaxDb;
}

int FnkMicGainDb() {
    const int db = Settings("audio").GetInt(MicGainKey(), DefaultMicGainDb());
    return std::clamp(db, 0, FnkMicGainMaxDb());
}

void FnkSetMicGainDb(int db) {
    db = std::clamp(db, 0, FnkMicGainMaxDb());
    {
        Settings settings("audio", true);
        settings.SetInt(MicGainKey(), db);
    }
    ApplyMicGainTo(g_mic_codec, db);
    ESP_LOGI(kTag, "MIC_GAIN mic=%s gain=%d dB", FnkExternalMicSelected() ? "external" : "internal", db);
}

void FnkApplyMicGain(Es8311AudioCodec* codec) {
    g_mic_codec = codec;
    ApplyMicGainTo(codec, FnkMicGainDb());
}

FnkExternalI2sAudioCodec::FnkExternalI2sAudioCodec(void* i2c_master_handle, i2c_port_t i2c_port,
                                                   bool external_amp, bool external_mic,
                                                   bool stereo_dac)
    : Es8311AudioCodec(i2c_master_handle, i2c_port, AUDIO_INPUT_SAMPLE_RATE,
                       AUDIO_OUTPUT_SAMPLE_RATE, AUDIO_I2S_GPIO_MCLK, AUDIO_I2S_GPIO_BCLK,
                       AUDIO_I2S_GPIO_WS, AUDIO_I2S_GPIO_DOUT, AUDIO_I2S_GPIO_DIN,
                       external_amp ? GPIO_NUM_NC : AUDIO_CODEC_PA_PIN, AUDIO_CODEC_ES8311_ADDR,
                       true, true, !external_amp),
      external_amp_(external_amp),
      external_mic_(external_mic),
      stereo_dac_(external_amp && stereo_dac),
      wide_slots_(external_mic || stereo_dac_),
      software_reference_(external_amp && !external_mic) {
    if (software_reference_) {
        reference_ = static_cast<int16_t*>(
            heap_caps_calloc(kReferenceCapacity, sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (reference_ != nullptr) {
            // Microphone left, reference right; the AFE turns on the AEC.
            input_reference_ = true;
            input_channels_ = 2;
            ESP_LOGI(kTag, "Playback reference on: built-in microphone + external output copy");
        } else {
            ESP_LOGW(kTag, "No memory for the playback reference: echo cancellation off");
        }
    }
    if (external_amp_) {
        duplex_ = false;
        output_sample_rate_ = EXTERNAL_I2S_OUTPUT_SAMPLE_RATE;
        // The built-in amplifier stays off (its enable pin is active low).
        ESP_ERROR_CHECK(gpio_set_direction(AUDIO_CODEC_PA_PIN, GPIO_MODE_OUTPUT));
        ESP_ERROR_CHECK(gpio_set_level(AUDIO_CODEC_PA_PIN, 1));
    }

    i2s_chan_config_t channel_config = {
        .id = XIAOZHI_I2S_PORT(EXTERNAL_I2S_PORT),
        .role = I2S_ROLE_MASTER,
        .dma_desc_num = kDmaDescriptors,
        .dma_frame_num = kDmaFrames,
        .auto_clear_after_cb = true,
        .auto_clear_before_cb = false,
        .intr_priority = 0,
    };
    // The microphone also needs the TX channel: in full duplex both share
    // BCLK/WS, and without the amplifier TX only drives the clocks.
    ESP_ERROR_CHECK(i2s_new_channel(&channel_config, &external_tx_handle_,
                                    external_mic_ ? &external_rx_handle_ : nullptr));

    i2s_std_config_t standard_config = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(EXTERNAL_I2S_OUTPUT_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
            wide_slots_ ? I2S_DATA_BIT_WIDTH_32BIT : I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg =
            {
                .mclk = GPIO_NUM_NC,
                .bclk = EXTERNAL_I2S_BCLK_PIN,
                .ws = EXTERNAL_I2S_WS_PIN,
                .dout = external_amp_ ? EXTERNAL_I2S_DATA_PIN : GPIO_NUM_NC,
                .din = external_mic_ ? EXTERNAL_I2S_MIC_DATA_PIN : GPIO_NUM_NC,
                .invert_flags =
                    {
                        .mclk_inv = false,
                        .bclk_inv = false,
                        .ws_inv = false,
                    },
            },
    };
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(external_tx_handle_, &standard_config));
    if (external_amp_) {
        i2s_event_callbacks_t callbacks = {};
        callbacks.on_send_q_ovf = OnDmaEmpty;
        ESP_ERROR_CHECK(i2s_channel_register_event_callback(external_tx_handle_, &callbacks, this));
    }
    if (external_mic_) {
        ESP_ERROR_CHECK(i2s_channel_init_std_mode(external_rx_handle_, &standard_config));
        ESP_ERROR_CHECK(i2s_channel_enable(external_tx_handle_));
        ESP_ERROR_CHECK(i2s_channel_enable(external_rx_handle_));
    }

    ESP_LOGI(kTag, "AUDIO_OUTPUT: %s",
             !external_amp_ ? "ES8311" : (stereo_dac_ ? "EXTERNAL_I2S_PCM5102A" : "EXTERNAL_I2S_MAX98357A"));
    ESP_LOGI(kTag, "AUDIO_INPUT: %s", external_mic_ ? "EXTERNAL_I2S_MIC" : "ES8311");
    ESP_LOGI(kTag, "I2S_PORT: %d", EXTERNAL_I2S_PORT);
    ESP_LOGI(kTag, "BCLK: GPIO%d", EXTERNAL_I2S_BCLK_PIN);
    ESP_LOGI(kTag, "WS: GPIO%d", EXTERNAL_I2S_WS_PIN);
    if (external_amp_) ESP_LOGI(kTag, "DATA: GPIO%d", EXTERNAL_I2S_DATA_PIN);
    if (external_mic_) ESP_LOGI(kTag, "MIC_DATA: GPIO%d", EXTERNAL_I2S_MIC_DATA_PIN);
    ESP_LOGI(kTag, "RATE: %d", EXTERNAL_I2S_OUTPUT_SAMPLE_RATE);
    ESP_LOGI(kTag, "BITS: %d", wide_slots_ ? 32 : 16);
    ESP_LOGI(kTag, "CHANNELS: %s", stereo_dac_ ? "2 (stereo media, mono voice duplicated)" : "2 (mono duplicated)");
}

FnkExternalI2sAudioCodec::~FnkExternalI2sAudioCodec() {
    heap_caps_free(reference_);
    if (external_rx_handle_ != nullptr) {
        i2s_channel_disable(external_rx_handle_);
        i2s_del_channel(external_rx_handle_);
    }
    if (external_tx_handle_ != nullptr) {
        if (external_mic_ || output_enabled_) {
            i2s_channel_disable(external_tx_handle_);
        }
        i2s_del_channel(external_tx_handle_);
    }
}

void FnkExternalI2sAudioCodec::SetExternalMicGainDb(int db) {
    mic_gain_.store(std::pow(10.0f, static_cast<float>(db) / 20.0f), std::memory_order_relaxed);
}

int FnkExternalI2sAudioCodec::Read(int16_t* dest, int samples) {
    if (!external_mic_) {
        const int result = Es8311AudioCodec::Read(dest, samples);
        if (input_reference_ && input_enabled_) {
            // Interleaved: microphone in even slots, the reference in odd ones.
            std::lock_guard<std::mutex> lock(reference_mutex_);
            for (int i = 1; i < samples; i += 2) {
                if (reference_count_ > 0) {
                    dest[i] = reference_[reference_read_];
                    reference_read_ = (reference_read_ + 1) % kReferenceCapacity;
                    --reference_count_;
                } else {
                    dest[i] = 0;  // nothing is playing
                }
            }
        }
        return result;
    }
    if (!input_enabled_) {
        return samples;
    }
    // INMP441 with L/R to GND: 24-bit data in the left 32-bit slot. Two 48 kHz
    // frames give one sample at the codec input rate (24 kHz): a [1 2 1]/4
    // low-pass on the odd/even pair, then the gain and 24 -> 16 bit.
    const float gain = mic_gain_.load(std::memory_order_relaxed) / 256.0f;
    int produced = 0;
    while (produced < samples) {
        const int count = std::min(samples - produced, static_cast<int>(kMicChunk));
        const size_t wanted = static_cast<size_t>(count) * 2 * 2 * sizeof(int32_t);
        size_t got = 0;
        const esp_err_t err =
            i2s_channel_read(external_rx_handle_, mic_frames_.data(), wanted, &got, pdMS_TO_TICKS(200));
        if (err != ESP_OK || got != wanted) {
            if (!mic_read_error_logged_) {
                ESP_LOGE(kTag, "EXT_MIC read failed: %s (%u/%u bytes)", esp_err_to_name(err),
                         static_cast<unsigned>(got), static_cast<unsigned>(wanted));
                mic_read_error_logged_ = true;
            }
            std::fill(dest + produced, dest + samples, 0);
            return samples;
        }
        for (int i = 0; i < count; ++i) {
            const int32_t even = mic_frames_[i * 4] >> 8;      // left slot, first frame
            const int32_t odd = mic_frames_[i * 4 + 2] >> 8;   // left slot, second frame
            const int32_t right = mic_frames_[i * 4 + 1] >> 8;
            mic_peak_left_ = std::max(mic_peak_left_, std::abs(even));
            mic_peak_right_ = std::max(mic_peak_right_, std::abs(right));
            const float filtered = (mic_previous_ + 2.0f * even + odd) * 0.25f;
            mic_previous_ = static_cast<float>(odd);
            const float scaled = filtered * gain;
            dest[produced + i] =
                static_cast<int16_t>(std::clamp(std::lround(scaled), static_cast<long>(INT16_MIN),
                                                static_cast<long>(INT16_MAX)));
        }
        produced += count;
    }
    const int64_t now = esp_timer_get_time();
    if (now - mic_log_us_ >= kMicLogIntervalUs) {
        // Wiring check: speech should move the left slot; the right one is
        // the undriven half of the frame (L/R to GND).
        ESP_LOGI(kTag, "EXT_MIC peak left=%.1f dBFS right=%.1f dBFS gain=%.1f",
                 PeakDbfs(mic_peak_left_), PeakDbfs(mic_peak_right_),
                 20.0f * std::log10(gain * 256.0f));
        mic_peak_left_ = mic_peak_right_ = 0;
        mic_log_us_ = now;
    }
    return samples;
}

void FnkExternalI2sAudioCodec::SetOutputVolume(int volume) {
    if (!external_amp_) {
        Es8311AudioCodec::SetOutputVolume(volume);
        return;
    }
    volume = std::clamp(volume, 0, kVolumeMaximum);
    {
        std::lock_guard<std::mutex> lock(data_if_mutex_);
        output_volume_ = volume;
        const int32_t user_gain = PerceptualGain(volume);
        if (output_source_ == AudioOutputSource::kSystem) {
            SetImmediateGain(user_gain);
        } else if (output_source_ == AudioOutputSource::kAiSpeech) {
            fade_start_gain_ = current_gain_;
            target_gain_ = PerceptualGain(AiLogicalVolume(volume));
            fade_position_ = 0;
            fade_length_ = kAiGainRampSamples;
        } else if (output_source_ == AudioOutputSource::kMedia) {
            if (media_startup_fade_ && fade_length_ > fade_position_) {
                RetargetFade(user_gain);
            } else {
                StartFade(user_gain, kVolumeRampSamples);
            }
        }
    }
    AudioCodec::SetOutputVolume(volume);
}

int32_t FnkExternalI2sAudioCodec::PerceptualGain(int volume) {
    struct Point {
        int volume;
        int gain;
    };
    static constexpr std::array<Point, 10> curve{{
        {0, 0},
        {5, 146},
        {10, 413},
        {20, 1163},
        {30, 2320},
        {40, 4125},
        {50, 6538},
        {60, 10362},
        {80, 16423},
        {100, 26214},
    }};
    volume = std::clamp(volume, 0, kVolumeMaximum);
    for (size_t i = 1; i < curve.size(); ++i) {
        if (volume <= curve[i].volume) {
            const auto& low = curve[i - 1];
            const auto& high = curve[i];
            return low.gain +
                   (high.gain - low.gain) * (volume - low.volume) / (high.volume - low.volume);
        }
    }
    return curve.back().gain;
}

void FnkExternalI2sAudioCodec::SetImmediateGain(int32_t gain) {
    current_gain_ = target_gain_ = fade_start_gain_ = gain;
    fade_position_ = fade_length_ = 0;
    media_startup_fade_ = false;
}

void FnkExternalI2sAudioCodec::StartFade(int32_t gain, uint32_t samples) {
    fade_start_gain_ = current_gain_;
    target_gain_ = gain;
    fade_position_ = 0;
    fade_length_ = samples;
    media_startup_fade_ = false;
    if (samples == 0) {
        SetImmediateGain(gain);
    }
}

void FnkExternalI2sAudioCodec::RetargetFade(int32_t gain) {
    const uint32_t remaining = fade_length_ > fade_position_ ? fade_length_ - fade_position_ : 0;
    fade_start_gain_ = current_gain_;
    target_gain_ = gain;
    fade_position_ = 0;
    fade_length_ = remaining;
    if (remaining == 0)
        SetImmediateGain(gain);
}

int32_t FnkExternalI2sAudioCodec::NextGain() {
    if (fade_position_ < fade_length_) {
        ++fade_position_;
        current_gain_ = fade_start_gain_ +
                        static_cast<int32_t>(static_cast<int64_t>(target_gain_ - fade_start_gain_) *
                                             fade_position_ / fade_length_);
        if (fade_position_ == fade_length_)
            current_gain_ = target_gain_;
        if (fade_position_ == fade_length_)
            media_startup_fade_ = false;
    }
    return current_gain_;
}

void FnkExternalI2sAudioCodec::SetOutputSource(AudioOutputSource source, bool stream_start) {
    if (!external_amp_) {
        return;  // the ES8311 output has no per-source gain
    }
    std::lock_guard<std::mutex> lock(data_if_mutex_);
    const bool source_changed = output_source_ != source;
    output_source_ = source;
    const int32_t user_gain = PerceptualGain(output_volume_);
    const bool media_fade_in_progress =
        source == AudioOutputSource::kMedia && fade_position_ < fade_length_;
    if (output_volume_ == 0 && !media_fade_in_progress) {
        SetImmediateGain(0);
    } else if (source == AudioOutputSource::kAiSpeech) {
        const int32_t ai_gain = PerceptualGain(AiLogicalVolume(output_volume_));
        if (source_changed || (fade_position_ >= fade_length_ && target_gain_ != ai_gain)) {
            SetImmediateGain(ai_gain);
        }
    } else if (source == AudioOutputSource::kMedia && stream_start) {
        current_gain_ = fade_start_gain_ = 0;
        target_gain_ = user_gain;
        fade_position_ = 0;
        fade_length_ = kFadeSamples;
        media_startup_fade_ = true;
        ESP_LOGI(kTag, "MEDIA_FADE_START user=%d target_gain=%ld samples=%lu", output_volume_,
                 static_cast<long>(target_gain_), static_cast<unsigned long>(fade_length_));
    } else if (source == AudioOutputSource::kMedia && fade_position_ < fade_length_) {
        if (target_gain_ != user_gain)
            RetargetFade(user_gain);
    } else {
        SetImmediateGain(user_gain);
    }
    if (source_changed && source == AudioOutputSource::kAiSpeech) {
        ESP_LOGI(kTag, "AI_VOLUME user=%d effective=%d gain=%ld", output_volume_,
                 AiLogicalVolume(output_volume_), static_cast<long>(current_gain_));
    }
}

void FnkExternalI2sAudioCodec::EnableOutput(bool enable) {
    if (!external_amp_) {
        Es8311AudioCodec::EnableOutput(enable);
        return;
    }
    std::lock_guard<std::mutex> lock(data_if_mutex_);
    if (enable == output_enabled_) {
        return;
    }
    if (external_mic_) {
        // The port keeps running for the microphone; idle output is zeros.
        AudioCodec::EnableOutput(enable);
        return;
    }

    if (enable) {
        const esp_err_t err = i2s_channel_enable(external_tx_handle_);
        if (err != ESP_OK) {
            ESP_LOGE(kTag, "Failed to enable external I2S output: %s", esp_err_to_name(err));
            return;
        }
        AudioCodec::EnableOutput(true);
        return;
    }

    AudioCodec::EnableOutput(false);
    const esp_err_t err = i2s_channel_disable(external_tx_handle_);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "Failed to disable external I2S output: %s", esp_err_to_name(err));
    }
}

bool IRAM_ATTR FnkExternalI2sAudioCodec::OnDmaEmpty(i2s_chan_handle_t, i2s_event_data_t*, void* context) {
    static_cast<FnkExternalI2sAudioCodec*>(context)->dma_empty_.fetch_add(1, std::memory_order_relaxed);
    return false;
}

// The DMA ran dry while a sound went on: an audible click or gap that the
// buffers before the codec know nothing about.
void FnkExternalI2sAudioCodec::CheckDropout() {
    const int64_t now_us = esp_timer_get_time();
    const uint32_t empty = dma_empty_.load(std::memory_order_relaxed);
    continuous_ = last_write_end_us_ != 0 && now_us - last_write_end_us_ < kContinuousGapUs;
    if (continuous_ && empty != dma_empty_seen_) {
        ++dropouts_;
        dropout_worst_us_ = std::max(dropout_worst_us_, now_us - last_write_end_us_);
    }
    if (dropouts_ != dropouts_logged_ && now_us - dropout_log_us_ >= kDropoutLogIntervalUs) {
        ESP_LOGW(kTag, "OUTPUT_DROPOUT new=%lu total=%lu worst_late=%ld ms",
                 static_cast<unsigned long>(dropouts_ - dropouts_logged_), static_cast<unsigned long>(dropouts_),
                 static_cast<long>(dropout_worst_us_ / 1000));
        dropouts_logged_ = dropouts_;
        dropout_worst_us_ = 0;
        dropout_log_us_ = now_us;
    }
    dma_empty_seen_ = empty;
}

void FnkExternalI2sAudioCodec::MarkWriteEnd() {
    last_write_end_us_ = esp_timer_get_time();
    const uint32_t empty = dma_empty_.load(std::memory_order_relaxed);
    if (continuous_ && empty != dma_empty_seen_) ++dropouts_;  // held up inside the write
    dma_empty_seen_ = empty;
}

void FnkExternalI2sAudioCodec::PushReference(const int16_t* samples, size_t count, size_t stride) {
    if (!input_reference_) {
        return;
    }
    std::lock_guard<std::mutex> lock(reference_mutex_);
    for (size_t i = 0; i < count; ++i) {
        const int32_t value = samples[i * stride];
        if (!reference_odd_) {
            reference_half_ = value;
            reference_odd_ = true;
            continue;
        }
        reference_odd_ = false;
        // 48 -> 24 kHz: the average of the pair.
        const int16_t sample = static_cast<int16_t>((reference_half_ + value) / 2);
        if (reference_count_ >= kReferenceLimit) {
            reference_read_ = (reference_read_ + 1) % kReferenceCapacity;
            --reference_count_;
        }
        reference_[(reference_read_ + reference_count_) % kReferenceCapacity] = sample;
        ++reference_count_;
    }
}

int FnkExternalI2sAudioCodec::Write(const int16_t* data, int samples) {
    if (!external_amp_) {
        return Es8311AudioCodec::Write(data, samples);
    }
    std::lock_guard<std::mutex> lock(data_if_mutex_);
    if (!output_enabled_) {
        return samples;
    }

    if (wide_slots_) {
        return WriteWide(data, samples, 1);
    }

    CheckDropout();
    std::array<int16_t, kConversionFrames * 2> stereo{};
    int offset = 0;
    while (offset < samples) {
        const int frame_count = std::min(samples - offset, static_cast<int>(kConversionFrames));
        for (int i = 0; i < frame_count; ++i) {
            const int32_t gain = NextGain();
            const int32_t scaled =
                static_cast<int32_t>(static_cast<int64_t>(data[offset + i]) * gain / kGainScale);
            const int16_t sample =
                static_cast<int16_t>(std::clamp<int32_t>(scaled, INT16_MIN, INT16_MAX));
            stereo[i * 2] = sample;
            stereo[i * 2 + 1] = sample;
        }

#if CONFIG_FNK_EXTERNAL_I2S_DIAGNOSTICS
        UpdateDiagnostics(data + offset, stereo.data(), frame_count, output_volume_);
#endif
        PushReference(stereo.data(), frame_count, 2);

        size_t bytes_written = 0;
        const size_t bytes_to_write = static_cast<size_t>(frame_count) * 2 * sizeof(int16_t);
        const esp_err_t err = i2s_channel_write(external_tx_handle_, stereo.data(), bytes_to_write,
                                                &bytes_written, portMAX_DELAY);
        if (err != ESP_OK || bytes_written != bytes_to_write) {
            ESP_LOGE(kTag, "External I2S write failed: %s (%u/%u bytes)", esp_err_to_name(err),
                     static_cast<unsigned>(bytes_written), static_cast<unsigned>(bytes_to_write));
            break;
        }
        offset += frame_count;
    }
    MarkWriteEnd();
    return offset;
}

void FnkExternalI2sAudioCodec::OutputStereoData(const int16_t* data, size_t frames) {
    if (!stereo_dac_) {
        AudioCodec::OutputStereoData(data, frames);
        return;
    }
    if (data == nullptr || frames == 0) return;
    std::lock_guard<std::mutex> lock(data_if_mutex_);
    if (!output_enabled_) return;
    WriteWide(data, static_cast<int>(frames), 2);
}

int FnkExternalI2sAudioCodec::WriteWide(const int16_t* data, int frames, int channels) {
    // The sample sits in the top 16 bits of the 32-bit slot; the gain
    // (kGainScale = 1.0) keeps its fraction in the low bits:
    // x * gain / 32768 * 65536 = x * gain * 2.
    constexpr int64_t kSlotMin = static_cast<int64_t>(INT16_MIN) * 65536;
    constexpr int64_t kSlotMax = static_cast<int64_t>(INT16_MAX) * 65536 + 65535;
    CheckDropout();
    std::array<int32_t, kConversionFrames * 2> wide{};
    int offset = 0;
    while (offset < frames) {
        const int frame_count = std::min(frames - offset, static_cast<int>(kConversionFrames));
        const int16_t* in = data + static_cast<size_t>(offset) * channels;
        for (int i = 0; i < frame_count; ++i) {
            const int64_t gain = NextGain();
            const int16_t left = in[i * channels];
            const int16_t right = in[i * channels + channels - 1];
            wide[i * 2] = static_cast<int32_t>(std::clamp<int64_t>(left * gain * 2, kSlotMin, kSlotMax));
            wide[i * 2 + 1] = static_cast<int32_t>(std::clamp<int64_t>(right * gain * 2, kSlotMin, kSlotMax));
        }
        if (input_reference_) {
            std::array<int16_t, kConversionFrames> mono;
            for (int i = 0; i < frame_count; ++i) {
                mono[i] = static_cast<int16_t>(((wide[i * 2] >> 16) + (wide[i * 2 + 1] >> 16)) / 2);
            }
            PushReference(mono.data(), frame_count, 1);
        }
        size_t bytes_written = 0;
        const size_t bytes_to_write = static_cast<size_t>(frame_count) * 2 * sizeof(int32_t);
        const esp_err_t err = i2s_channel_write(external_tx_handle_, wide.data(), bytes_to_write,
                                                &bytes_written, portMAX_DELAY);
        if (err != ESP_OK || bytes_written != bytes_to_write) {
            ESP_LOGE(kTag, "External I2S write failed: %s (%u/%u bytes)", esp_err_to_name(err),
                     static_cast<unsigned>(bytes_written), static_cast<unsigned>(bytes_to_write));
            break;
        }
        offset += frame_count;
    }
    MarkWriteEnd();
    return offset;
}

#if CONFIG_FNK_EXTERNAL_I2S_DIAGNOSTICS
void FnkExternalI2sAudioCodec::UpdateDiagnostics(const int16_t* input, const int16_t* output,
                                                 int samples, int volume) {
    for (int i = 0; i < samples; ++i) {
        const int32_t value = input[i];
        const uint32_t absolute =
            value < 0 ? static_cast<uint32_t>(-value) : static_cast<uint32_t>(value);
        diagnostics_.input_min = std::min(diagnostics_.input_min, input[i]);
        diagnostics_.input_max = std::max(diagnostics_.input_max, input[i]);
        diagnostics_.input_peak = std::max(diagnostics_.input_peak, absolute);
        diagnostics_.input_square_sum += static_cast<uint64_t>(value * value);
        diagnostics_.sample_count++;
        diagnostics_.input_full_scale += input[i] == INT16_MIN || input[i] == INT16_MAX;
        diagnostics_.above_90_percent += absolute > 29490;
        diagnostics_.above_95_percent += absolute > 31128;
        diagnostics_.above_99_percent += absolute > 32439;

        const int32_t scaled = value * volume / kVolumeMaximum;
        diagnostics_.output_saturated += scaled < INT16_MIN || scaled > INT16_MAX;
        const int32_t output_value = output[i * 2];
        const uint32_t output_absolute = output_value < 0 ? static_cast<uint32_t>(-output_value)
                                                          : static_cast<uint32_t>(output_value);
        diagnostics_.output_peak = std::max(diagnostics_.output_peak, output_absolute);
    }

    const int64_t now_us = esp_timer_get_time();
    if (diagnostics_.sample_count == 0 ||
        now_us - diagnostics_.last_log_us < kDiagnosticIntervalUs) {
        return;
    }

    const double rms = std::sqrt(static_cast<double>(diagnostics_.input_square_sum) /
                                 static_cast<double>(diagnostics_.sample_count));
    ESP_LOGI(kTag,
             "PCM_DIAG samples=%llu volume=%d input[min=%d max=%d peak=%lu rms=%.1f "
             "full_scale=%lu >90%%=%lu >95%%=%lu >99%%=%lu] "
             "output[peak=%lu saturated=%lu]",
             static_cast<unsigned long long>(diagnostics_.sample_count), volume,
             diagnostics_.input_min, diagnostics_.input_max,
             static_cast<unsigned long>(diagnostics_.input_peak), rms,
             static_cast<unsigned long>(diagnostics_.input_full_scale),
             static_cast<unsigned long>(diagnostics_.above_90_percent),
             static_cast<unsigned long>(diagnostics_.above_95_percent),
             static_cast<unsigned long>(diagnostics_.above_99_percent),
             static_cast<unsigned long>(diagnostics_.output_peak),
             static_cast<unsigned long>(diagnostics_.output_saturated));
    diagnostics_ = {};
    diagnostics_.input_min = INT16_MAX;
    diagnostics_.input_max = INT16_MIN;
    diagnostics_.last_log_us = now_us;
}
#endif
