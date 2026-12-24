#ifndef _ES8311_AUDIO_CODEC_H
#define _ES8311_AUDIO_CODEC_H

#include "audio_codec.h"

#include <driver/i2c_master.h>
#include <driver/gpio.h>
#include <esp_codec_dev.h>
#include <esp_codec_dev_defaults.h>
#include <mutex>


class Es8311AudioCodec : public AudioCodec {
private:
    const audio_codec_data_if_t* data_if_ = nullptr;
    const audio_codec_ctrl_if_t* ctrl_if_ = nullptr;
    const audio_codec_if_t* codec_if_ = nullptr;
    const audio_codec_gpio_if_t* gpio_if_ = nullptr;

    esp_codec_dev_handle_t dev_ = nullptr;
    gpio_num_t pa_pin_ = GPIO_NUM_NC;
    bool pa_inverted_ = false;
    // false: the codec only records (ADC); the speaker is driven elsewhere
    // (an external I2S amplifier) and no I2S TX channel is created.
    bool codec_output_ = true;
    // ES8311 REG17 ADC digital volume: 0xBF is 0 dB, 0.5 dB per step.
    static constexpr uint8_t kAdcVolume0Db = 0xBF;
    uint8_t adc_volume_reg_ = kAdcVolume0Db;
    void ApplyAdcVolume();
    // Mono output expanded to both slots when the port runs in stereo for
    // the playback reference.
    static constexpr int kStereoChunkFrames = 240;
    int16_t stereo_out_[kStereoChunkFrames * 2] = {};
    void CreateDuplexChannels(gpio_num_t mclk, gpio_num_t bclk, gpio_num_t ws, gpio_num_t dout, gpio_num_t din);
    void ResetCodec();
    void UpdateDeviceState();

protected:
    virtual int Read(int16_t* dest, int samples) override;
    virtual int Write(const int16_t* data, int samples) override;
    std::mutex data_if_mutex_;
    virtual bool UsesEs8311Output() const { return true; }

public:
    Es8311AudioCodec(void* i2c_master_handle, i2c_port_t i2c_port, int input_sample_rate, int output_sample_rate,
        gpio_num_t mclk, gpio_num_t bclk, gpio_num_t ws, gpio_num_t dout, gpio_num_t din,
        gpio_num_t pa_pin, uint8_t es8311_addr, bool use_mclk = true, bool pa_inverted = false,
        bool codec_output = true);
    virtual ~Es8311AudioCodec();

    virtual void SetOutputVolume(int volume) override;
    // Also applied at once while the input is open.
    virtual void SetInputGain(float gain) override;
    // Extra ADC digital volume (REG17) on top of the input gain, 0..+32 dB in
    // 0.5 dB steps. 0 keeps the driver default. Applied whenever the input
    // device is opened.
    void SetInputDigitalBoost(float db);
    // Playback reference for echo cancellation: the ES8311 puts a digital
    // copy of its DAC into the right ADC slot (REG44 = 0x58, written by the
    // driver). Input becomes two channels, microphone left, reference right.
    // Only with the ES8311 output; call before the input is first enabled.
    void EnablePlaybackReference();
    virtual void EnableInput(bool enable) override;
    virtual void EnableOutput(bool enable) override;
};

#endif // _ES8311_AUDIO_CODEC_H
