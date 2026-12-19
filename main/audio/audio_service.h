#ifndef AUDIO_SERVICE_H
#define AUDIO_SERVICE_H

#include <atomic>
#include <array>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <vector>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_memory_utils.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/event_groups.h>
#include <freertos/task.h>
#include <model_path.h>
#include "esp_ae_rate_cvt.h"
#include "esp_audio_enc.h"
#include "esp_audio_types.h"
#include "esp_opus_dec.h"
#include "esp_opus_enc.h"

#include "audio_codec.h"
#include "audio_debugger.h"
#include "audio_engine.h"
#include "ogg_demuxer.h"
#include "protocol.h"

/*
 * There are two types of audio data flow:
 * 1. (MIC) -> [Audio Engine] -> {Encode Queue} -> [Opus Encoder] -> {Send Queue} -> (Server)
 * 2. (Server) -> {Decode Queue} -> [Opus Decoder] -> {Playback Queue} -> (Speaker)
 *
 * We use dedicated tasks for input, output, and Opus encoding/decoding.
 *
 * Decode Queue and Send Queue are the main queues, because Opus packets are quite smaller than PCM
 * packets.
 *
 */

#define OPUS_FRAME_DURATION_MS 60
#define MAX_ENCODE_TASKS_IN_QUEUE 2
// Keep a bounded speech jitter buffer. At 60 ms per frame this is 480 ms of
// decoded audio, enough to absorb short UDP/TLS scheduling gaps without
// allowing unbounded PSRAM growth.
#define MAX_PLAYBACK_TASKS_IN_QUEUE 8
#define SPEECH_PREBUFFER_TASKS 3
#define SPEECH_PREBUFFER_MAX_MS 120
#define RADIO_PREBUFFER_MS 1800
// How much radio audio may be buffered ahead (the playback starts at RADIO_PREBUFFER_MS and goes on filling up to this)
#define MAX_RADIO_BUFFERED_MS 4000
#define MAX_DECODE_PACKETS_IN_QUEUE (1200 / OPUS_FRAME_DURATION_MS)
#define MAX_SEND_PACKETS_IN_QUEUE (2400 / OPUS_FRAME_DURATION_MS)
#define AUDIO_TESTING_MAX_DURATION_MS 10000
#define MAX_TIMESTAMPS_IN_QUEUE 3
#define MAX_AUDIO_TASK_PCM_SAMPLES (48000 * 120 / 1000)

#define AUDIO_POWER_TIMEOUT_MS 15000
#define AUDIO_POWER_CHECK_INTERVAL_MS 1000

#define AS_EVENT_AUDIO_TESTING_RUNNING (1 << 0)
#define AS_EVENT_WAKE_WORD_RUNNING (1 << 1)
#define AS_EVENT_AUDIO_PROCESSOR_RUNNING (1 << 2)
#define AS_EVENT_AUDIO_INPUT_STOP_REQUEST (1 << 4)

#define AS_OPUS_GET_FRAME_DRU_ENUM(duration_ms)                  \
    ((duration_ms) == 5     ? ESP_OPUS_ENC_FRAME_DURATION_5_MS   \
     : (duration_ms) == 10  ? ESP_OPUS_ENC_FRAME_DURATION_10_MS  \
     : (duration_ms) == 20  ? ESP_OPUS_ENC_FRAME_DURATION_20_MS  \
     : (duration_ms) == 40  ? ESP_OPUS_ENC_FRAME_DURATION_40_MS  \
     : (duration_ms) == 60  ? ESP_OPUS_ENC_FRAME_DURATION_60_MS  \
     : (duration_ms) == 80  ? ESP_OPUS_ENC_FRAME_DURATION_80_MS  \
     : (duration_ms) == 100 ? ESP_OPUS_ENC_FRAME_DURATION_100_MS \
     : (duration_ms) == 120 ? ESP_OPUS_ENC_FRAME_DURATION_120_MS \
                            : -1)

#define AS_OPUS_ENC_CONFIG()                                                                   \
    {                                                                                          \
        .sample_rate = ESP_AUDIO_SAMPLE_RATE_16K,                                              \
        .channel = ESP_AUDIO_MONO,                                                             \
        .bits_per_sample = ESP_AUDIO_BIT16,                                                    \
        .bitrate = ESP_OPUS_BITRATE_AUTO,                                                      \
        .frame_duration =                                                                      \
            (esp_opus_enc_frame_duration_t)AS_OPUS_GET_FRAME_DRU_ENUM(OPUS_FRAME_DURATION_MS), \
        .application_mode = ESP_OPUS_ENC_APPLICATION_AUDIO,                                    \
        .complexity = 0,                                                                       \
        .enable_fec = false,                                                                   \
        .enable_dtx = true,                                                                    \
        .enable_vbr = true,                                                                    \
    }

template <typename T>
struct PsramAllocator {
    using value_type = T;
    PsramAllocator() noexcept = default;
    template <typename U>
    PsramAllocator(const PsramAllocator<U>&) noexcept {}

    T* allocate(std::size_t n) {
        T* p =
            static_cast<T*>(heap_caps_malloc(n * sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!p) {
            ESP_LOGE("PsramAllocator",
                     "PSRAM allocation failed for %zu bytes! Falling back to default heap.",
                     n * sizeof(T));
            p = static_cast<T*>(heap_caps_malloc(n * sizeof(T), MALLOC_CAP_DEFAULT));
        }
        if (!p) {
            ESP_LOGE("PsramAllocator", "Allocation failed completely for %zu bytes!",
                     n * sizeof(T));
            throw std::bad_alloc();
        }
        return p;
    }

    void deallocate(T* p, std::size_t) noexcept { heap_caps_free(p); }
};

using PsramVector = std::vector<int16_t, PsramAllocator<int16_t>>;

struct AudioServiceCallbacks {
    std::function<void(void)> on_send_queue_available;
    std::function<void(const std::string&)> on_wake_word_detected;
    std::function<void(bool)> on_vad_change;
    std::function<void(void)> on_audio_testing_queue_full;
    // Fired when the decode/playback queues and their in-flight work are drained.
    std::function<void(void)> on_playback_drained;
    std::function<void(uint32_t playback_id, uint32_t media_position_ms)> on_playback_progress;
};

enum AudioTaskType {
    kAudioTaskTypeEncodeToSendQueue,
    kAudioTaskTypeEncodeToTestingQueue,
    kAudioTaskTypeDecodeToPlaybackQueue,
};

struct AudioTask {
    static constexpr uint32_t kLifecycleMagic = 0x4155544B;  // "AUTK"
    AudioTaskType type;
    std::vector<int16_t> pcm;
    // Network-decoded playback PCM is kept in PSRAM. Capture and local media
    // paths continue to use the regular vector above.
    PsramVector playback_pcm;
    PsramVector radio_pcm;
    bool pcm_in_psram = false;
    bool is_music = false;
    bool is_radio = false;
    // 2: interleaved stereo media for an output with stereo_media_output().
    uint8_t channels = 1;
    AudioOutputSource output_source = AudioOutputSource::kAiSpeech;
    bool stream_start = false;
    uint32_t duration_ms = 0;
    uint32_t timestamp = 0;
    uint32_t playback_id = 0;
    uint32_t media_position_ms = 0;
    uint32_t created_at_ms = 0;
    uint64_t lifecycle_id = 0;
    uint32_t lifecycle_generation = 0;
    uint32_t lifecycle_magic = kLifecycleMagic;

    const int16_t* GetPcmData() const {
        if (is_radio) return radio_pcm.data();
        return pcm_in_psram ? playback_pcm.data() : pcm.data();
    }
    int16_t* GetMutablePcmData() {
        if (is_radio) return radio_pcm.data();
        return pcm_in_psram ? playback_pcm.data() : pcm.data();
    }
    size_t GetPcmSize() const {
        if (is_radio) return radio_pcm.size();
        return pcm_in_psram ? playback_pcm.size() : pcm.size();
    }
};

struct DebugStatistics {
    uint32_t input_count = 0;
    uint32_t decode_count = 0;
    uint32_t encode_count = 0;
    uint32_t playback_count = 0;
    uint32_t encode_drop_count = 0;
};

class AudioService {
public:
    AudioService();
    ~AudioService();

    void Initialize(AudioCodec* codec);
    void Start();
    void Stop();
    void EncodeWakeWord();
    std::unique_ptr<AudioStreamPacket> PopWakeWordPacket();
    const std::string& GetLastWakeWord() const;
    bool IsVoiceDetected() const { return voice_detected_; }
    bool IsIdle();
    bool IsPlaybackIdle();
    bool IsWakeWordRunning() const {
        return xEventGroupGetBits(event_group_) & AS_EVENT_WAKE_WORD_RUNNING;
    }
    bool IsAudioProcessorRunning() const {
        return xEventGroupGetBits(event_group_) & AS_EVENT_AUDIO_PROCESSOR_RUNNING;
    }
    // Lock-free level of the most recently submitted AI speech PCM frame.
    // Returns zero after a short inactivity window.
    uint8_t GetAiSpeechLevel() const;
    bool IsAfeWakeWord();

    void EnableWakeWordDetection(bool enable);
    void ReleaseWakeWordResources();
    void EnableVoiceProcessing(bool enable);
    void EnableAudioTesting(bool enable);
    void EnableDeviceAec(bool enable);

    void SetCallbacks(AudioServiceCallbacks& callbacks);

    bool PushPacketToDecodeQueue(std::unique_ptr<AudioStreamPacket> packet, bool wait = false);
    std::unique_ptr<AudioStreamPacket> PopPacketFromSendQueue();
    bool PushPlaybackTask(std::vector<int16_t>&& pcm, bool is_music = false,
                          bool is_radio = false, uint32_t duration_ms = 0,
                          bool stream_start = false, uint32_t expected_generation = 0,
                          uint8_t channels = 1);
    uint32_t GetPlaybackGeneration();
    // Generation used by local/radio media producers. It advances on a full
    // decoder reset and on DiscardMediaPlayback(), but not when only speech or
    // system sounds are affected.
    uint32_t GetMediaGeneration();
    // Removes queued SD/radio PCM and rejects in-flight media pushes while
    // keeping queued TTS and system sounds (wake popup, alerts) intact.
    void DiscardMediaPlayback(const char* reason);
    // Waits until no media PCM is queued or being written to the codec.
    bool WaitForMediaDrained(std::chrono::milliseconds timeout);
    uint32_t GetRadioBufferedMs();
    // How much radio audio may be buffered ahead. The playback starts at RADIO_PREBUFFER_MS and the buffer goes on
    // filling up to this (MAX_RADIO_BUFFERED_MS by default, 0 means the default). An HLS station fetches its next
    // segment in 1-2 s and asks for more.
    void SetRadioBufferCapacityMs(uint32_t ms);
    uint32_t GetRadioBufferCapacityMs() const { return radio_capacity_ms_.load(); }
    // Microphone activity meter (raw codec input, before AEC/NS/AGC). Returns
    // the peak level in dBFS (-90..0) since the previous call and clears it;
    // returns false when no input frame was read during the last second.
    bool TakeMicPeakDb(int& peak_db);
    // Returns true once the radio queue has reached the prebuffer threshold
    // for the requested playback generation. The result is latched until the
    // generation is reset, so consumers do not race the output task draining
    // the queue.
    bool IsRadioPrebufferReady(uint32_t expected_generation = 0);
    void DiscardRadioPrebuffer();
    size_t GetRadioQueueSize();
    size_t GetDecodeQueueSize() {
        std::lock_guard<std::mutex> lock(audio_queue_mutex_);
        return audio_decode_queue_.size();
    }
    size_t GetPlaybackQueueSize() {
        std::lock_guard<std::mutex> lock(audio_queue_mutex_);
        return audio_playback_queue_.size();
    }
    // Aggregated diagnostics for investigating speech playback starvation.
    void BeginSpeechDiagnostics();
    void EndSpeechDiagnostics();
    void MaybeLogSpeechDiagnostics();
    void PlaySound(const std::string_view& sound);
    bool ReadAudioData(std::vector<int16_t>& data, int sample_rate, int samples);
    void ResetDecoder();
    // Runs an ESP-IDF heap integrity check at a source-transition boundary.
    // This is intentionally not called for individual PCM frames.
    void CheckHeapIntegrity(const char* checkpoint);
    bool WaitForPlaybackDrained(std::chrono::milliseconds timeout);
    void SetModelsList(srmodel_list_t* models_list);

private:
    struct AudioTaskRegistryEntry {
        const AudioTask* pointer = nullptr;
        uint64_t task_id = 0;
    };
    // Every queued frame of a radio buffer is a task (about 21-26 ms each): 5 s of HLS is about 240 of them, with the
    // speech and system sounds on top.
    static constexpr size_t kAudioTaskRegistryCapacity = 320;

    AudioCodec* codec_ = nullptr;
    AudioServiceCallbacks callbacks_;
    std::unique_ptr<AudioEngine> audio_engine_;
    std::unique_ptr<AudioDebugger> audio_debugger_;
    void* opus_encoder_ = nullptr;
    void* opus_decoder_ = nullptr;
    std::mutex decoder_mutex_;
    std::mutex input_resampler_mutex_;
    esp_ae_rate_cvt_handle_t input_resampler_ = nullptr;
    esp_ae_rate_cvt_handle_t output_resampler_ = nullptr;

    // Encoder/Decoder state
    int encoder_sample_rate_ = 16000;
    int encoder_duration_ms_ = OPUS_FRAME_DURATION_MS;
    int encoder_frame_size_ = 0;
    int encoder_outbuf_size_ = 0;
    int decoder_sample_rate_ = 0;
    int decoder_duration_ms_ = OPUS_FRAME_DURATION_MS;
    int decoder_frame_size_ = 0;
    DebugStatistics debug_statistics_;
    int64_t last_encode_drop_log_time_ = 0;
    srmodel_list_t* models_list_ = nullptr;

    EventGroupHandle_t event_group_;

    // Audio encode / decode
    TaskHandle_t audio_input_task_handle_ = nullptr;
    TaskHandle_t audio_output_task_handle_ = nullptr;
    TaskHandle_t opus_codec_task_handle_ = nullptr;
    std::mutex audio_queue_mutex_;
    std::condition_variable audio_queue_cv_;
    std::condition_variable playback_drain_cv_;
    std::deque<std::unique_ptr<AudioStreamPacket>> audio_decode_queue_;
    std::deque<std::unique_ptr<AudioStreamPacket>> audio_send_queue_;
    std::deque<std::unique_ptr<AudioStreamPacket>> audio_testing_queue_;
    std::deque<std::unique_ptr<AudioTask>> audio_encode_queue_;
    std::deque<std::unique_ptr<AudioTask>> audio_playback_queue_;
    std::array<AudioTaskRegistryEntry, kAudioTaskRegistryCapacity> audio_task_registry_{};
    std::atomic<uint64_t> next_audio_task_id_{1};
    uint32_t radio_buffered_duration_ms_ = 0;
    std::atomic<uint32_t> radio_capacity_ms_{MAX_RADIO_BUFFERED_MS};
    uint32_t radio_prebuffer_ready_generation_ = 0;
    uint64_t last_radio_write_end_us_ = 0;
    uint32_t last_radio_duration_ms_ = 0;
    bool decode_in_flight_ = false;
    bool output_in_flight_ = false;
    // These fields are protected by audio_queue_mutex_. Prebuffering starts
    // with the first decoded AI frame and ends after three frames or 120 ms.
    bool speech_prebuffering_ = false;
    int64_t speech_prebuffer_started_us_ = 0;
    bool playback_drained_notified_ = true;
    // Zero is reserved for callers that do not participate in media-stream
    // generation validation. Start real media generations at one.
    uint32_t playback_generation_ = 1;
    // Protected by audio_queue_mutex_. Starts at one for the same reason.
    uint32_t media_generation_ = 1;
    bool media_output_in_flight_ = false;
    // For server AEC
    std::deque<uint32_t> timestamp_queue_;

    bool audio_engine_initialized_ = false;
    bool voice_detected_ = false;
#if CONFIG_USE_DEVICE_AEC
    bool device_aec_enabled_ = true;
#else
    bool device_aec_enabled_ = false;
#endif
    std::atomic<bool> service_stopped_{true};
    std::atomic<bool> audio_input_need_warmup_{false};
    std::atomic<uint8_t> ai_speech_level_{0};
    std::atomic<uint32_t> ai_speech_level_updated_ms_{0};
    std::atomic<uint32_t> playback_underrun_count_{0};
    std::atomic<uint32_t> decode_queue_drop_count_{0};
    std::atomic<size_t> playback_min_queue_depth_{MAX_PLAYBACK_TASKS_IN_QUEUE};
    std::atomic<bool> speech_diagnostics_active_{false};
    std::atomic<int64_t> last_speech_diagnostic_us_{0};
    esp_timer_handle_t audio_power_timer_ = nullptr;
    std::chrono::steady_clock::time_point last_input_time_;
    std::atomic<int32_t> mic_peak_abs_{0};
    std::atomic<int64_t> mic_last_frame_us_{0};
    std::chrono::steady_clock::time_point last_output_time_;

    void AudioInputTask();
    void AudioOutputTask();
    void OpusCodecTask();
    void PushTaskToEncodeQueue(AudioTaskType type, std::vector<int16_t>&& pcm);
    bool InitializeAudioEngine();
    bool SetDecodeSampleRate(int sample_rate, int frame_duration);
    void CheckAndUpdateAudioPowerState();
    bool IsPlaybackDrainedLocked() const;
    bool MarkPlaybackDrainedLocked();
    void LogSpeechDiagnostics(const char* reason);
    uint64_t AssignAudioTaskId(AudioTask* task);
    bool RegisterAudioTaskLocked(const AudioTask* task);
    void UnregisterAudioTaskLocked(const AudioTask* task);
    bool IsRegisteredAudioTaskLocked(const AudioTask* task) const;
    void TraceAudioTask(const char* event, const AudioTask* task, size_t queue_size,
                        bool object_valid = true) const;
    size_t QuarantineCorruptPlaybackTasksLocked(const char* checkpoint);
    size_t QuarantineCorruptEncodeTasksLocked(const char* checkpoint);
    void DiscardPlaybackTasksLocked(bool radio_only, bool music_only, const char* reason);
    void DiscardAllEncodeTasksLocked(const char* reason);
};

#endif
