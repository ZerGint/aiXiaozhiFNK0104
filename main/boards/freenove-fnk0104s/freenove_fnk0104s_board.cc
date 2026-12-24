// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include <esp_lcd_panel_vendor.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_st7796.h>

#include <wifi_station.h>
#include "wifi_board.h"
#include "codecs/es8311_audio_codec.h"
// Both speaker paths are built; the amplifier is chosen in Settings > Sound.
#include "external_i2s_audio_codec.h"
#include "display/lcd_display.h"
#include "display/emote_display.h"
#include "application.h"
#include "button.h"
#include "config.h"
#include "mcp_server.h"
#include "adc_battery_monitor.h"
#include "home_assistant.h"
#include "storage_manager.h"
#include "media/audius_music.h"
#include "media/media_resume.h"
#include "settings.h"
#include "media/radio_browser.h"
#include "media/text_files.h"
#include "notes/notes_service.h"
#include "weather/weather_service.h"
#include "music/music_service.h"

#include <esp_log.h>
#include <driver/i2c_master.h>
#include <driver/spi_common.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_timer.h>
#include <esp_rom_sys.h>

#if CONFIG_BT_ENABLED
#include "esp_bt.h"
#include "esp_nimble_hci.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#endif

#include "led/single_led.h"
#include "system_reset.h"

#define TAG "FreenoveFnk0104sBoard"

const char* GetCompiledAudioOutputVariant() {
    return FnkExternalAmpSelected() ? "external_amp" : "internal_amp";
}

class TouchDriver {
public:
    TouchDriver() : dev_(nullptr) {}

    bool Init(i2c_master_bus_handle_t bus, uint8_t addr) {
        i2c_device_config_t cfg = {
            .device_address = addr,
            .scl_speed_hz = 400000,
            .scl_wait_us = 0,
        };
        return i2c_master_bus_add_device(bus, &cfg, &dev_) == ESP_OK;
    }

    bool Read(bool &touched, uint16_t &x, uint16_t &y) {
        touched = false;
        x = y = 0;
        if (!dev_) return false;

        uint8_t reg = 0x02;
        uint8_t buf[5];
        const esp_err_t ret = i2c_master_transmit_receive(dev_, &reg, 1, buf, 5, 50);
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "TOUCH_READ_ERROR error=%s (0x%x)", esp_err_to_name(ret), ret);
            return false;
        }

        uint8_t points = buf[0] & 0x0F;
        if (points == 0) return true;

        x = ((buf[1] & 0x0F) << 8) | buf[2];
        y = ((buf[3] & 0x0F) << 8) | buf[4];
        if (points > 2 || x > 320 || y > 480) {
            ESP_LOGD(TAG, "Ignoring invalid touch sample: points=%u x=%u y=%u", points, x, y);
            return true;
        }

        touched = true;
        return true;
    }

private:
    i2c_master_dev_handle_t dev_;
};

class FreenoveFnk0104sBoard : public WifiBoard {
private:
    Button boot_button_;
    Display *display_ = nullptr;
    i2c_master_bus_handle_t codec_i2c_bus_;
    TouchDriver touch_;
    AdcBatteryMonitor* adc_battery_monitor_ = nullptr;

    void InitializeBatteryMonitor() {
        adc_battery_monitor_ = new AdcBatteryMonitor(ADC_UNIT_1, ADC_CHANNEL_8, 200000, 200000, GPIO_NUM_NC);
    }

    void InitializeTouch() {
        // Toggle FT6336 reset pin (GPIO 18) using ROM delays
        gpio_config_t rst_cfg = {
            .pin_bit_mask = (1ULL << GPIO_NUM_18),
            .mode = GPIO_MODE_OUTPUT,
            .pull_up_en = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        gpio_config(&rst_cfg);
        gpio_set_level(GPIO_NUM_18, 0);
        esp_rom_delay_us(10000); // 10ms ROM delay
        gpio_set_level(GPIO_NUM_18, 1);
        esp_rom_delay_us(50000); // 50ms ROM delay

        if (!touch_.Init(codec_i2c_bus_, 0x38)) {
            ESP_LOGE(TAG, "Failed to initialize FT6336 touch driver at 0x38");
            return;
        }

        ESP_LOGI(TAG, "Successfully registered FT6336 touch driver with LVGL!");
        lv_indev_t *indev = lv_indev_create();
        lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
        lv_indev_set_read_cb(indev, [](lv_indev_t *indev, lv_indev_data_t *data) {
            auto self = static_cast<FreenoveFnk0104sBoard*>(lv_indev_get_user_data(indev));
            bool touched = false;
            uint16_t raw_x = 0, raw_y = 0;
            self->touch_.Read(touched, raw_x, raw_y);

            static int16_t last_x = 0;
            static int16_t last_y = 0;
            static bool was_pressed = false;
            static bool wake_only_gesture = false;
            static uint8_t touch_confirm_count = 0;
            static uint16_t candidate_x = 0;
            static uint16_t candidate_y = 0;

            if (touched) {
                if (!was_pressed) {
                    const uint16_t dx = raw_x > candidate_x ? raw_x - candidate_x
                                                            : candidate_x - raw_x;
                    const uint16_t dy = raw_y > candidate_y ? raw_y - candidate_y
                                                            : candidate_y - raw_y;
                    if (touch_confirm_count == 0 || dx > 12 || dy > 12) {
                        candidate_x = raw_x;
                        candidate_y = raw_y;
                        touch_confirm_count = 1;
                        data->state = LV_INDEV_STATE_RELEASED;
                        data->point.x = last_x;
                        data->point.y = last_y;
                        return;
                    }
                    if (++touch_confirm_count < 2) {
                        data->state = LV_INDEV_STATE_RELEASED;
                        return;
                    }
                }

                last_x = raw_y;
                last_y = 320 - raw_x;
                data->point.x = last_x;
                data->point.y = last_y;
                if (!was_pressed) {
                    was_pressed = true;
                    auto lcd = static_cast<LcdDisplay*>(self->GetDisplay());
                    wake_only_gesture = lcd && lcd->WakeDisplayFromTouch();
                }
                data->state = wake_only_gesture ? LV_INDEV_STATE_RELEASED
                                                : LV_INDEV_STATE_PRESSED;
                ESP_LOGD(TAG, "TOUCH_READ raw_x=%u raw_y=%u point_x=%d point_y=%d",
                         raw_x, raw_y, data->point.x, data->point.y);
            } else {
                data->state = LV_INDEV_STATE_RELEASED;
                data->point.x = last_x;
                data->point.y = last_y;
                if (was_pressed) {
                    was_pressed = false;
                    wake_only_gesture = false;
                }
                touch_confirm_count = 0;
            }
        });
        lv_indev_set_user_data(indev, this);
    }

    void InitializeI2c() {
        i2c_master_bus_config_t i2c_bus_cfg = {
            .i2c_port = AUDIO_CODEC_I2C_NUM,
            .sda_io_num = AUDIO_CODEC_I2C_SDA_PIN,
            .scl_io_num = AUDIO_CODEC_I2C_SCL_PIN,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
            .intr_priority = 0,
            .trans_queue_depth = 0,
            .flags = {
                .enable_internal_pullup = 1,
            },
        };
        ESP_ERROR_CHECK(i2c_new_master_bus(&i2c_bus_cfg, &codec_i2c_bus_));
    }

    void InitializeSpi() {
        spi_bus_config_t buscfg = {};
        buscfg.mosi_io_num = DISPLAY_MOSI_PIN;
        buscfg.miso_io_num = DISPLAY_MIS0_PIN;
        buscfg.sclk_io_num = DISPLAY_SCK_PIN;
        buscfg.quadwp_io_num = GPIO_NUM_NC;
        buscfg.quadhd_io_num = GPIO_NUM_NC;
        buscfg.max_transfer_sz = DISPLAY_WIDTH * DISPLAY_HEIGHT * sizeof(uint16_t);
        ESP_ERROR_CHECK(spi_bus_initialize(LCD_SPI_HOST, &buscfg, SPI_DMA_CH_AUTO));
    }

    void InitializeButtons() {
        boot_button_.OnClick([this]() {
#if !CONFIG_USE_EMOTE_MESSAGE_STYLE
            if (display_) static_cast<LcdDisplay*>(display_)->RegisterDisplayActivity("BOOT_BUTTON");
#endif
            auto &app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateStarting) {
                EnterWifiConfigMode();
                return;
            }
            app.ToggleChatState();
        });
    }

    void InitializeLcdDisplay() {
        esp_lcd_panel_io_handle_t panel_io = nullptr;
        esp_lcd_panel_handle_t panel = nullptr;

        ESP_LOGD(TAG, "Install panel IO");
        esp_lcd_panel_io_spi_config_t io_config = {};
        io_config.cs_gpio_num = DISPLAY_CS_PIN;
        io_config.dc_gpio_num = DISPLAY_DC_PIN;
        io_config.spi_mode = DISPLAY_SPI_MODE;
        io_config.pclk_hz = LcdDisplay::SelectBusClock(DISPLAY_SPI_SCLK_HZ);
        io_config.trans_queue_depth = 10;
        io_config.lcd_cmd_bits = 8;
        io_config.lcd_param_bits = 8;
        ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(LCD_SPI_HOST, &io_config, &panel_io));

        ESP_LOGD(TAG, "Install LCD driver ST7796");
        esp_lcd_panel_dev_config_t panel_config = {};
        panel_config.reset_gpio_num = DISPLAY_RST_PIN;
        panel_config.rgb_ele_order = DISPLAY_RGB_ORDER;
        panel_config.bits_per_pixel = 16;
        ESP_ERROR_CHECK(esp_lcd_new_panel_st7796(panel_io, &panel_config, &panel));

        esp_lcd_panel_reset(panel);
        esp_lcd_panel_init(panel);
        esp_lcd_panel_invert_color(panel, DISPLAY_INVERT_COLOR);
        esp_lcd_panel_swap_xy(panel, DISPLAY_SWAP_XY);
        esp_lcd_panel_mirror(panel, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y);

#if CONFIG_USE_EMOTE_MESSAGE_STYLE
        display_ = new emote::EmoteDisplay(panel, panel_io, DISPLAY_WIDTH, DISPLAY_HEIGHT);
#else
        display_ = new SpiLcdDisplay(panel_io, panel,
            DISPLAY_WIDTH, DISPLAY_HEIGHT,
            DISPLAY_OFFSET_X, DISPLAY_OFFSET_Y,
            DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y, DISPLAY_SWAP_XY);
#endif
    }

#if CONFIG_BT_ENABLED
    void InitializeBluetoothController() {
        ESP_LOGI(TAG, "Initializing early Bluetooth controller & NimBLE stack at boot...");
        esp_bt_controller_config_t bt_cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
        esp_err_t ret = esp_bt_controller_init(&bt_cfg);
        if (ret == ESP_OK || ret == ESP_ERR_INVALID_STATE) {
            esp_bt_controller_enable(ESP_BT_MODE_BLE);
            esp_nimble_init();
            ble_store_config_init();

            ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
            ble_hs_cfg.sm_bonding = 1;
            ble_hs_cfg.sm_mitm = 0;
            ble_hs_cfg.sm_sc = 0;
            ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
            ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;

            nimble_port_freertos_init([](void *param) {
                nimble_port_run();
                nimble_port_freertos_deinit();
            });
        } else {
            ESP_LOGE(TAG, "esp_bt_controller_init failed: %s", esp_err_to_name(ret));
        }
    }
#endif

    void InitializeTools() {
        StorageManager::GetInstance().InitializeSdCard();
        HomeAssistant::GetInstance().Initialize();
        RadioBrowser::GetInstance().RegisterMcpTools();
#if CONFIG_FNK_AUDIUS_MUSIC
        RegisterAudiusMcpTools();
#endif
        // "Play at start": remembers the station / file, restores it after a restart.
        MediaResume::GetInstance().Start();
        WeatherService::GetInstance().RegisterMcpTools();
        NotesService::GetInstance().RegisterMcpTools();
        RegisterTextFileMcpTools();
        // Generated music (Settings > Screen > GEN, NVS display/gen_tab): when
        // it is off, no Music Bridge tools are registered and nothing talks to
        // the bridge; the code stays in the firmware.
        if (Settings("display").GetBool("gen_tab", false)) {
            MusicService::GetInstance().Initialize();
        } else {
            ESP_LOGI(TAG, "GEN disabled: Music Bridge tools not registered");
        }
    }

public:
    FreenoveFnk0104sBoard() : boot_button_(BOOT_BUTTON_GPIO) {
        ESP_LOGI(TAG, "AUDIO_OUTPUT: %s", FnkExternalAmpSelected() ? "EXTERNAL_I2S" : "INTERNAL_ES8311");
        InitializeI2c();
        InitializeBatteryMonitor();
        InitializeSpi();
        InitializeLcdDisplay();
        InitializeTouch();
        InitializeButtons();
        InitializeTools();
        GetBacklight()->RestoreBrightness();
    }

    virtual Led *GetLed() override {
        static SingleLed led(BUILTIN_LED_GPIO);
        return &led;
    }

    virtual AudioCodec* GetAudioCodec() override {
        // The amplifier chosen in Settings > Sound (read once): the external
        // I2S amplifier (the ES8311 then only records and the built-in
        // amplifier stays off), or the built-in ES8311 output.
        static AudioCodec* const codec = [this]() -> AudioCodec* {
            Es8311AudioCodec* es8311 = nullptr;
            // The external I2S port also serves the external microphone
            // (Settings > Sound), with the built-in or the external amplifier.
            if (FnkExternalAmpSelected() || FnkExternalMicSelected()) {
                static FnkExternalI2sAudioCodec external(codec_i2c_bus_, AUDIO_CODEC_I2C_NUM,
                                                         FnkExternalAmpSelected(), FnkExternalMicSelected(),
                                                         FnkExternalDacSelected());
                es8311 = &external;
            } else {
                static Es8311AudioCodec internal(codec_i2c_bus_, AUDIO_CODEC_I2C_NUM, AUDIO_INPUT_SAMPLE_RATE,
                                                 AUDIO_OUTPUT_SAMPLE_RATE, AUDIO_I2S_GPIO_MCLK,
                                                 AUDIO_I2S_GPIO_BCLK, AUDIO_I2S_GPIO_WS, AUDIO_I2S_GPIO_DOUT,
                                                 AUDIO_I2S_GPIO_DIN, AUDIO_CODEC_PA_PIN, AUDIO_CODEC_ES8311_ADDR,
                                                 true, true);
                // Echo cancellation: the wake word is heard over music.
                internal.EnablePlaybackReference();
                es8311 = &internal;
            }
            // Measured on FNK0104S: speech at 1.5 m arrived near -60 dBFS with
            // the default 30 dB. The analog PGA is already at its 30 dB
            // maximum, so raise the digital ADC gain and leave headroom.
            es8311->SetInputGain(FNK_MIC_INPUT_GAIN_DB);
            // Digital gain of the microphone in use (Settings > Sound).
            FnkApplyMicGain(es8311);
            return es8311;
        }();
        return codec;
    }

    virtual Display *GetDisplay() override { return display_; }

    // Idle Wi-Fi power save: MIN_MODEM instead of MAX_MODEM. With MAX_MODEM the
    // idle MQTT link of this board died silently, and a wake word then waited
    // 10 s for the server before reconnecting. MIN_MODEM wakes at every DTIM.
    // As in WifiBoard, a media stream keeps the Wi-Fi at full performance.
    virtual void SetPowerSaveLevel(PowerSaveLevel level) override {
        if (level == PowerSaveLevel::LOW_POWER) {
            if (Board::IsMediaStreamingHeld()) return;
            level = PowerSaveLevel::BALANCED;
        }
        WifiBoard::SetPowerSaveLevel(level);
    }

    virtual Backlight *GetBacklight() override {
        static PwmBacklight backlight(DISPLAY_BACKLIGHT_PIN, DISPLAY_BACKLIGHT_OUTPUT_INVERT);
        return &backlight;
    }

    virtual bool GetBatteryLevel(int &level, bool& charging, bool& discharging) override {
        if (adc_battery_monitor_) {
            charging = adc_battery_monitor_->IsCharging();
            discharging = adc_battery_monitor_->IsDischarging();
            level = adc_battery_monitor_->GetBatteryLevel();
            return true;
        }
        return false;
    }
};

DECLARE_BOARD(FreenoveFnk0104sBoard);
