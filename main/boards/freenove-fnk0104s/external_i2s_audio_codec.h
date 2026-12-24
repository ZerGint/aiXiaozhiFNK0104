// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef _FNK_EXTERNAL_I2S_AUDIO_CODEC_H_
#define _FNK_EXTERNAL_I2S_AUDIO_CODEC_H_

#include "codecs/es8311_audio_codec.h"

#include <array>
#include <atomic>
#include <mutex>

// The speaker amplifier, chosen in Settings > Sound (NVS audio/external_amp,
// default: the built-in one). Read once at start; a change needs a restart.
bool FnkExternalAmpSelected();
void FnkSelectExternalAmp(bool external);  // stores the choice (main task / LVGL task)

// What sits on the external output, chosen in Settings > Sound (NVS
// audio/external_dac, default: a MAX98357A mono amplifier). A PCM5102A
// stereo DAC gets music and radio in stereo with 32-bit slots; the AI voice
// and system sounds stay mono on both channels. Read once at start; a change
// needs a restart. Only used when the external output is selected.
bool FnkExternalDacSelected();
void FnkSelectExternalDac(bool stereo_dac);

// The microphone, chosen in Settings > Sound (NVS audio/external_mic, default:
// the built-in one). Read once at start; a change needs a restart. The
// external one is an I2S MEMS microphone (INMP441-compatible, L/R to GND) on
// the external I2S port: SCK and WS shared with the external amplifier, its
// data on EXTERNAL_I2S_MIC_DATA_PIN.
bool FnkExternalMicSelected();
void FnkSelectExternalMic(bool external);

// Digital gain of the microphone in use, in dB, stored per microphone (NVS
// audio/mic_gain_int, audio/mic_gain_ext). Applied at once.
int FnkMicGainDb();
int FnkMicGainMaxDb();
constexpr int kFnkMicGainStepDb = 3;
void FnkSetMicGainDb(int db);  // LVGL task
// Called once by the board with the codec it created: applies the stored gain.
void FnkApplyMicGain(Es8311AudioCodec* codec);

// The ES8311 always stays (its ADC records the built-in microphone, its DAC
// drives the built-in amplifier). This codec adds the external I2S port when
// the external amplifier or the external microphone is chosen.
class FnkExternalI2sAudioCodec : public Es8311AudioCodec {
public:
    FnkExternalI2sAudioCodec(void* i2c_master_handle, i2c_port_t i2c_port, bool external_amp = true,
                             bool external_mic = false, bool stereo_dac = false);
    ~FnkExternalI2sAudioCodec() override;

    void SetOutputVolume(int volume) override;
    void EnableOutput(bool enable) override;
    void SetOutputSource(AudioOutputSource source, bool stream_start = false) override;
    void SetExternalMicGainDb(int db);
    bool stereo_media_output() const override { return stereo_dac_; }
    void OutputStereoData(const int16_t* data, size_t frames) override;

private:
    static constexpr size_t kConversionFrames = 120;
    // Output samples (at the codec input rate) converted per external I2S read.
    static constexpr size_t kMicChunk = 120;
    const bool external_amp_;
    const bool external_mic_;
    const bool stereo_dac_;
    // 32-bit slots: the microphone needs 64 clocks a frame, the DAC gets the
    // gain without losing the low bits.
    const bool wide_slots_;
    i2s_chan_handle_t external_tx_handle_ = nullptr;
    i2s_chan_handle_t external_rx_handle_ = nullptr;
    static constexpr int32_t kGainScale = 32768;
    static constexpr uint32_t kFadeSamples = 33600;
    static constexpr uint32_t kVolumeRampSamples = 480;
    AudioOutputSource output_source_ = AudioOutputSource::kSystem;
    int32_t current_gain_ = 0;
    int32_t fade_start_gain_ = 0;
    int32_t target_gain_ = 0;
    uint32_t fade_position_ = 0;
    uint32_t fade_length_ = 0;
    bool media_startup_fade_ = false;

    // External microphone: 48 kHz stereo 32-bit frames, two per output sample.
    std::array<int32_t, kMicChunk * 2 * 2> mic_frames_{};
    std::atomic<float> mic_gain_{1.0f};
    float mic_previous_ = 0.0f;  // last odd input sample (decimation filter state)
    int64_t mic_log_us_ = 0;
    int32_t mic_peak_left_ = 0;
    int32_t mic_peak_right_ = 0;
    bool mic_read_error_logged_ = false;

    static int32_t PerceptualGain(int volume);
    void SetImmediateGain(int32_t gain);
    void RetargetFade(int32_t gain);
    void StartFade(int32_t gain, uint32_t samples);
    int32_t NextGain();
    // Dropouts: the DMA queue ran empty between two writes of one sound.
    static bool OnDmaEmpty(i2s_chan_handle_t handle, i2s_event_data_t* event, void* context);
    void CheckDropout();
    void MarkWriteEnd();
    std::atomic<uint32_t> dma_empty_{0};
    uint32_t dma_empty_seen_ = 0;
    bool continuous_ = false;
    uint32_t dropouts_ = 0;
    uint32_t dropouts_logged_ = 0;
    int64_t last_write_end_us_ = 0;
    int64_t dropout_worst_us_ = 0;
    int64_t dropout_log_us_ = 0;
    // Writes frames of `channels` (1: mono to both sides, 2: L/R) to the
    // 32-bit port. Caller holds data_if_mutex_.
    int WriteWide(const int16_t* data, int frames, int channels);

#if CONFIG_FNK_EXTERNAL_I2S_DIAGNOSTICS
    struct PcmDiagnostics {
        int16_t input_min = INT16_MAX;
        int16_t input_max = INT16_MIN;
        uint32_t input_peak = 0;
        uint32_t output_peak = 0;
        uint64_t input_square_sum = 0;
        uint64_t sample_count = 0;
        uint32_t input_full_scale = 0;
        uint32_t above_90_percent = 0;
        uint32_t above_95_percent = 0;
        uint32_t above_99_percent = 0;
        uint32_t output_saturated = 0;
        int64_t last_log_us = 0;
    } diagnostics_;

    void UpdateDiagnostics(const int16_t* input, const int16_t* output, int samples, int volume);
#endif

    // Echo cancellation with the external amplifier and the built-in
    // microphone: the ES8311 DAC is idle, so the reference is a copy of what
    // goes to the external port (after the volume), mixed to mono and taken
    // down to the codec input rate. Write() fills the ring, Read() puts it
    // into the right input slot next to the microphone.
    const bool software_reference_;
    static constexpr size_t kReferenceCapacity = 4800;  // 200 ms at 24 kHz
    // Kept under kReferenceLimit: older samples are dropped so the reference
    // never runs far behind the sound.
    static constexpr size_t kReferenceLimit = 2400;  // 100 ms at 24 kHz
    std::mutex reference_mutex_;
    int16_t* reference_ = nullptr;  // PSRAM ring of kReferenceCapacity samples
    size_t reference_read_ = 0;
    size_t reference_count_ = 0;
    int32_t reference_half_ = 0;  // first sample of the 48 kHz pair
    bool reference_odd_ = false;
    // Adds 48 kHz output samples (mono, after the gain), every `stride`-th.
    void PushReference(const int16_t* samples, size_t count, size_t stride);

    bool UsesEs8311Output() const override { return !external_amp_; }
    int Read(int16_t* dest, int samples) override;
    int Write(const int16_t* data, int samples) override;
};

#endif
