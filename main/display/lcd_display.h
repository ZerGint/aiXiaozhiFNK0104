#ifndef LCD_DISPLAY_H
#define LCD_DISPLAY_H

#include "gif/lvgl_gif.h"
#include "lvgl_display.h"
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
// The AI face: anime face or neon eyes (chosen in Settings).
#include "fnk_face.h"
#endif
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
#include "media/cover_art.h"
#include "media/internet_radio_player.h"
#include "media/spectrum_analyzer.h"
#endif

#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

#define PREVIEW_IMAGE_DURATION_MS 5000

enum class MediaBrowserMode { Player, Radio, Generated };
enum class ActiveMediaSource { None, Player, Radio };

namespace OtaPartitionSwitcher {
struct Snapshot;
struct PartitionInfo;
}

class LcdDisplay : public LvglDisplay {
protected:
    esp_lcd_panel_io_handle_t panel_io_ = nullptr;
    esp_lcd_panel_handle_t panel_ = nullptr;

    lv_draw_buf_t draw_buf_;
    lv_obj_t* top_bar_ = nullptr;
    lv_obj_t* status_bar_ = nullptr;
    lv_obj_t* content_ = nullptr;
    lv_obj_t* container_ = nullptr;
    lv_obj_t* side_bar_ = nullptr;
    lv_obj_t* bottom_bar_ = nullptr;
    lv_obj_t* preview_image_ = nullptr;
    lv_obj_t* emoji_label_ = nullptr;
    lv_obj_t* emoji_image_ = nullptr;
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    FnkFace anime_face_;
    lv_timer_t* anime_face_timer_ = nullptr;
    lv_obj_t* anime_face_root_ = nullptr;
    lv_obj_t* anime_face_touch_ = nullptr;
    void UpdateAnimeFaceAnimation();
    // Beats for the face while music plays (bass of the spectrum).
    bool face_music_playing_ = false;
    bool face_spectrum_on_ = false;
    float face_bass_average_ = 0.0f;
    float face_bass_previous_ = 0.0f;
    uint32_t face_last_beat_ms_ = 0;
    uint32_t face_music_check_ms_ = 0;
    void UpdateFaceMusicFeed(uint32_t now_ms);
    void UpdateAnimeFaceRuntimeState();
    // Avatar chosen in Settings, read from NVS at start: false = AnimeFace,
    // true = neon eyes. Only the chosen one is created.
    bool avatar_neon_ = false;
    lv_obj_t* avatar_buttons_[2] = {};
    lv_obj_t* avatar_dialog_ = nullptr;
    bool avatar_pending_neon_ = false;
    int theme_pending_ = 0;
    // The GEN tab (generated music), chosen in Settings > Screen and read at
    // start (NVS display/gen_tab); without it the navigation has 3 buttons.
    bool gen_tab_enabled_ = false;
    lv_obj_t* settings_gen_button_ = nullptr;
    void ApplyGenTab();
    // Speaker amplifier (Settings > Sound): built-in or external, applied
    // at start (NVS audio/external_amp).
    lv_obj_t* settings_amp_buttons_[2] = {};
    bool amp_pending_external_ = false;
    void SelectAmplifier(bool external);
    void ApplyAmplifier();
    // Microphone (Settings > Sound): built-in or external I2S, applied at
    // start (NVS audio/external_mic); its gain applies at once.
    lv_obj_t* settings_mic_input_buttons_[2] = {};
    lv_obj_t* settings_mic_gain_label_ = nullptr;
    bool mic_pending_external_ = false;
    void SelectMicInput(bool external);
    void ApplyMicInput();
    void StepMicGain(int direction);
    // Interface language (Settings > System): installs the build of another
    // language through the normal update path; user settings stay in NVS.
    lv_obj_t* settings_language_buttons_[2] = {};
    lv_obj_t* settings_language_status_ = nullptr;
    int language_pending_ = -1;
    bool language_check_in_progress_ = false;
    char language_confirm_text_[192] = {};
    void SelectLanguage(int index);
    void OnLanguageChecked(int index);
    void ApplyLanguage();
    void CancelLanguage();
    void RefreshLanguageChoice();
    void SelectAvatar(bool neon);
    void SelectTheme(int index);
    void ApplyTheme();
    // Screensaver (replaces auto dimming): clock, date, weather and the
    // playing source, drifting slowly over the whole screen.
    lv_obj_t* saver_root_ = nullptr;
    lv_obj_t* saver_content_ = nullptr;
    lv_obj_t* saver_clock_[5] = {};
    lv_obj_t* saver_date_ = nullptr;
    lv_obj_t* saver_weather_icon_ = nullptr;
    lv_obj_t* saver_temp_[5] = {};
    lv_obj_t* saver_condition_ = nullptr;
    lv_obj_t* saver_radio_icon_ = nullptr;
    lv_obj_t* saver_music_icon_ = nullptr;
    bool saver_active_ = false;
    bool saver_panel_off_ = false;
    uint32_t saver_shown_ms_ = 0;
    int saver_minute_key_ = -1;
    uint32_t saver_weather_generation_ = UINT32_MAX;
    void CreateScreensaver();
    void ShowScreensaver();
    void HideScreensaver();
    void UpdateScreensaver(bool force);
    void CloseAvatarDialog();
    void ApplyAvatar();
    // "Перезагрузить сейчас?" with Да / Нет (avatar, wake word).
    void (LcdDisplay::*restart_apply_)() = nullptr;
    void (LcdDisplay::*restart_cancel_)() = nullptr;
    void ShowRestartDialog(const char* text, void (LcdDisplay::*apply)(), void (LcdDisplay::*cancel)());
    // Wake word (Settings > Sound): the words whose models are present.
    lv_obj_t* settings_wake_dropdown_ = nullptr;
    int settings_wake_options_[8] = {};
    int settings_wake_option_count_ = 0;
    int wake_pending_index_ = -1;
    void RefreshWakeWordChoice();
    void ApplyWakeWord();
    void CancelWakeWord();
#endif
    std::unique_ptr<LvglGif> gif_controller_ = nullptr;
    lv_obj_t* emoji_box_ = nullptr;
    lv_obj_t* chat_message_label_ = nullptr;
    esp_timer_handle_t preview_timer_ = nullptr;
    std::unique_ptr<LvglImage> preview_image_cached_ = nullptr;
    bool hide_subtitle_ = false;  // Control whether to hide chat messages/subtitles

    // Quick Settings Drop-down Overlay & Tab Navigation
    lv_obj_t* quick_settings_panel_ = nullptr;
    lv_obj_t* volume_slider_ = nullptr;
    lv_obj_t* brightness_slider_ = nullptr;
    lv_obj_t* volume_val_label_ = nullptr;
    lv_obj_t* brightness_val_label_ = nullptr;
    lv_obj_t* auto_brightness_button_ = nullptr;
    lv_obj_t* auto_brightness_zero_button_ = nullptr;
    lv_obj_t* auto_brightness_timeout_label_ = nullptr;
    lv_obj_t* ota_update_row_ = nullptr;
    lv_obj_t* ota_update_version_label_ = nullptr;
    lv_obj_t* ota_check_button_ = nullptr;
    lv_obj_t* ota_check_button_label_ = nullptr;
    lv_obj_t* ota_update_button_ = nullptr;
    lv_obj_t* ota_update_button_label_ = nullptr;
    bool ota_install_requested_ = false;
    bool ota_check_in_progress_ = false;
    lv_obj_t* media_status_label_ = nullptr;
    lv_obj_t* media_title_label_ = nullptr;
    lv_obj_t* media_header_label_ = nullptr;
    bool quick_settings_open_ = false;
    // Volume popup (the Quick Settings panel): opened by the speaker icon and
    // value in the status bar, closed 3 s after the last touch.
    lv_obj_t* volume_hit_ = nullptr;
    lv_obj_t* volume_mute_icon_ = nullptr;
    lv_timer_t* volume_popup_timer_ = nullptr;
    int volume_before_mute_ = 50;
    bool auto_brightness_enabled_ = false;
    bool auto_brightness_zero_enabled_ = false;
    bool auto_brightness_dimmed_ = false;
    bool ai_brightness_active_ = false;
    uint8_t auto_brightness_timeout_index_ = 2;
    uint32_t last_display_activity_ms_ = 0;

    lv_obj_t* nav_buttons_[4] = {};
    lv_obj_t* firmware_version_label_ = nullptr;
    // Full-screen settings menu (below the top status bar).
    lv_obj_t* settings_button_ = nullptr;
    lv_obj_t* settings_root_ = nullptr;
    lv_obj_t* settings_title_label_ = nullptr;
    lv_obj_t* settings_section_buttons_[4] = {};
    lv_obj_t* settings_pages_[4] = {};
    int settings_section_ = 0;
    // Rows built by the Quick Settings code and moved into the settings pages.
    lv_obj_t* qs_time_row_ = nullptr;
    lv_obj_t* qs_bright_row_ = nullptr;
    lv_obj_t* qs_auto_row_ = nullptr;
    lv_obj_t* qs_ha_row_ = nullptr;
    // Live values on the settings pages.
    lv_obj_t* settings_wifi_status_label_ = nullptr;
    lv_obj_t* settings_wifi_ssid_label_ = nullptr;
    lv_obj_t* settings_wifi_signal_label_ = nullptr;
    // Weather source (Settings > Network): Open-Meteo / MET Norway and the
    // attribution of the data on screen.
    lv_obj_t* settings_weather_buttons_[2] = {};
    lv_obj_t* settings_weather_credit_ = nullptr;
    lv_obj_t* settings_wifi_ip_label_ = nullptr;
    lv_obj_t* settings_volume_slider_ = nullptr;
    lv_obj_t* settings_volume_label_ = nullptr;
    lv_obj_t* settings_mic_bar_ = nullptr;
    lv_obj_t* settings_mic_label_ = nullptr;
    lv_obj_t* settings_autoplay_button_ = nullptr;  // "Играть при старте"
    lv_obj_t* settings_memory_label_ = nullptr;
    lv_obj_t* settings_signal_bars_[4] = {};
    lv_obj_t* nav_status_[4] = {};
    lv_obj_t* nav_activity_[4] = {};
    // Navigation state icons: AI listening / speaking, generated music, and
    // the drawn radio / music icons (grey idle, accent while playing).
    lv_obj_t* nav_ai_icon_ = nullptr;
    lv_obj_t* nav_gen_icon_ = nullptr;
    lv_obj_t* nav_radio_receiver_ = nullptr;
    std::vector<lv_obj_t*> nav_icon_parts_[2];
    int nav_ai_mode_ = -1;
    int nav_media_active_mask_ = -1;
    lv_obj_t* top_time_label_ = nullptr;
    lv_obj_t* top_date_label_ = nullptr;
    lv_obj_t* time_offset_label_ = nullptr;
    int top_clock_minute_key_ = -1;  // last minute shown in top_time_label_
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    lv_obj_t* network_ip_label_ = nullptr;
    lv_obj_t* ha_status_label_ = nullptr;
    lv_obj_t* ha_settings_button_ = nullptr;
    lv_obj_t* ota0_partition_button_ = nullptr;
    lv_obj_t* ota1_partition_button_ = nullptr;
    lv_obj_t* ota_partition_dialog_ = nullptr;
    int ota_partition_dialog_index_ = -1;
    bool ota_partition_switch_in_progress_ = false;
#endif
    lv_obj_t* top_volume_value_label_ = nullptr;
    lv_obj_t* top_battery_value_label_ = nullptr;
    lv_obj_t* ai_view_ = nullptr;
    lv_obj_t* radio_view_ = nullptr;
    lv_obj_t* media_shuffle_button_ = nullptr;
    lv_obj_t* media_repeat_button_ = nullptr;
    lv_obj_t* media_stop_button_ = nullptr;
    lv_obj_t* media_play_button_ = nullptr;
    lv_obj_t* media_prev_button_ = nullptr;
    lv_obj_t* media_next_button_ = nullptr;
    lv_obj_t* radio_favorites_button_ = nullptr;
    bool radio_favorites_only_ = false;
    lv_obj_t* weather_wind_arrow_ = nullptr;
    lv_obj_t* weather_forecast_day_labels_[2] = {};
    void LayoutMediaSecondaryRow();
    bool media_online_shown_ = false;
    // Square left of the player title: cover art or spectrum, a tap switches
    // between them (NVS display/media_art: 0 cover, 1 spectrum, default).
    lv_obj_t* media_art_ = nullptr;
    lv_obj_t* media_art_placeholder_ = nullptr;
    uint8_t media_art_mode_ = 1;
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    // Radio always shows the equalizer; music the saved choice.
    lv_obj_t* media_cover_image_ = nullptr;
    lv_obj_t* media_eq_ = nullptr;
    lv_timer_t* media_eq_timer_ = nullptr;
    std::unique_ptr<CoverImage> media_cover_;
    lv_image_dsc_t media_cover_dsc_ = {};
    std::string media_cover_path_;  // the track whose cover was requested
    std::array<float, SpectrumAnalyzer::kBands> eq_level_{};
    std::array<float, SpectrumAnalyzer::kBands> eq_peak_{};
    std::array<float, SpectrumAnalyzer::kBands> eq_peak_speed_{};
    std::array<uint8_t, SpectrumAnalyzer::kBands> eq_peak_hold_{};
    void UpdateMediaArt();
    // Row between the square and the transport buttons: seek bar for SD
    // music, buffer level for the radio, grey progress for music online.
    lv_obj_t* media_seek_ = nullptr;
    lv_obj_t* media_time_left_ = nullptr;
    lv_obj_t* media_time_right_ = nullptr;
    bool media_seek_dragging_ = false;
    uint32_t media_seek_hold_until_ = 0;  // keep the dropped value until the player follows
    void UpdateMediaProgress(bool online, const RadioStationInfo& online_station);
    void TickEqualizer();
    // The equalizer is drawn into its own RGB565 picture (cheap fills), not
    // with LVGL rectangles: hundreds of rounded rects per frame were too slow.
    uint16_t* eq_buf_ = nullptr;
    lv_image_dsc_t eq_dsc_ = {};
    int eq_side_ = 0;
    bool eq_blank_ = false;  // the last picture drawn had no bars
    void DrawEqualizer();
#endif
    lv_obj_t* media_favorite_button_ = nullptr;
    lv_obj_t* radio_list_panel_ = nullptr;
    lv_obj_t* media_list_title_label_ = nullptr;
    lv_obj_t* radio_page_label_ = nullptr;
    lv_obj_t* media_list_side_ = nullptr;  // the right panel: the title, the list and the page buttons
    lv_obj_t* media_prev_page_button_ = nullptr;
    lv_obj_t* media_next_page_button_ = nullptr;
    // Which list the panel shows and which playing item it was scrolled to: a rebuild of the same list keeps the
    // scroll position, another playing item is scrolled into view.
    std::string media_list_key_;
    std::string media_list_playing_;
    void FinishMediaList(const std::string& key, const std::string& playing, lv_obj_t* playing_row, int32_t scroll);
#if CONFIG_FNK_AUDIUS_MUSIC
    // The list of the player: music of the card, or Audius, chosen by the switch above it (NVS audius/source).
    bool audius_source_ = false;
    bool audius_center_ = false;  // the transport buttons act on Audius: its track, or its list while nothing plays
    bool audius_layout_ = false;
    uint32_t audius_shown_revision_ = 0;
    lv_obj_t* source_sd_button_ = nullptr;
    lv_obj_t* source_audius_button_ = nullptr;
    lv_obj_t* audius_refresh_button_ = nullptr;
    lv_obj_t* audius_mood_button_ = nullptr;
    lv_obj_t* audius_genre_button_ = nullptr;
    lv_obj_t* audius_picker_ = nullptr;  // the choice of a mood or a genre, over the right panel
    bool audius_picking_mood_ = false;
    std::vector<std::string> audius_ids_;  // the tracks of the rows
    bool AudiusListShown() const { return audius_source_ && media_browser_mode_ == MediaBrowserMode::Player; }
    void CreateAudiusControls();
    void ApplyAudiusLayout();
    void RefreshAudiusList();
    void SelectPlayerSource(bool audius);
    void OpenAudiusPicker(bool moods);
    void CloseAudiusPicker();
#endif
    int radio_page_ = 0;
    int player_page_ = 0;
    struct RadioCatalogEntry {
        std::string stationuuid;
        std::string name;
    };
    std::vector<RadioCatalogEntry> radio_catalog_cache_;
    uint32_t radio_catalog_cache_generation_ = 0;
    bool radio_catalog_cache_loaded_ = false;
    // Favorites snapshot and the filtered row list, valid for one
    // (catalog generation, favorites file stamp, filter mode) key.
    std::unordered_set<std::string> radio_favorite_uuids_;
    std::vector<int> radio_visible_;
    uint64_t radio_visible_favorites_stamp_ = 0;
    uint32_t radio_visible_generation_ = 0;
    bool radio_visible_favorites_only_ = false;
    bool radio_visible_valid_ = false;
    bool media_radio_mode_ = false;
    MediaBrowserMode media_browser_mode_ = MediaBrowserMode::Player;
    ActiveMediaSource active_media_source_ = ActiveMediaSource::None;
    char favorite_station_uuid_[65] = {};
    bool favorite_station_cached_ = false;
    bool favorite_station_is_favorite_ = false;
    std::function<void(int)> create_page_;
    lv_timer_t* service_timer_ = nullptr;
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    lv_obj_t* weather_city_label_ = nullptr;
    lv_obj_t* weather_date_label_ = nullptr;
    lv_obj_t* weather_temperature_label_ = nullptr;
    lv_obj_t* weather_description_label_ = nullptr;
    lv_obj_t* weather_wind_label_ = nullptr;
    lv_obj_t* weather_icon_ = nullptr;
    lv_obj_t* weather_forecast_icons_[2] = {};
    lv_obj_t* weather_forecast_temp_labels_[2] = {};
    lv_obj_t* weather_forecast_rain_labels_[2] = {};
    lv_obj_t* weather_updated_label_ = nullptr;
    lv_obj_t* weather_refresh_button_ = nullptr;
    uint32_t weather_generation_ = UINT32_MAX;
    int weather_date_day_key_ = -1;  // local day shown in weather_date_label_
    bool weather_time_valid_ = false;
    std::atomic<bool> weather_location_update_pending_{false};
    void UpdateWeatherUI();
    lv_obj_t* boot_overlay_ = nullptr;
    lv_obj_t* boot_ring_ = nullptr;
    lv_obj_t* boot_dot_ = nullptr;
    lv_obj_t* boot_bars_[5] = {};
    lv_timer_t* boot_animation_timer_ = nullptr;
    std::atomic<bool> boot_server_connected_{false};
    uint32_t boot_animation_started_ms_ = 0;
    uint32_t boot_exit_started_ms_ = 0;
    int16_t boot_exit_bar_heights_[5] = {};
    bool boot_min_wait_logged_ = false;
    bool boot_intro_logged_ = false;
    bool boot_exiting_ = false;
    bool boot_frame_rendered_ = false;
    bool boot_frame_flushed_ = false;
    static void OnBootDisplayEvent(lv_event_t* event);
    void StartBootAnimation();
    void UpdateBootAnimation();
    void DestroyBootAnimation();
#endif
    void UpdateServiceIndicators();
    bool IsStationFavorite(const std::string& uuid);
    void SetStationFavoriteCache(const std::string& uuid, bool is_favorite);
    void UpdateAutoBrightness();
    void UpdateAutoBrightnessControls();
    void SetAutoBrightnessEnabled(bool enabled);
    void SetAutoBrightnessZeroEnabled(bool enabled);
    void AdjustAutoBrightnessTimeout(int delta);
    void AdjustTimeOffset(int delta);
    void UpdateTimeOffsetLabel();
    void RestoreSystemBrightness();

    // Tabs (AI face, Player, Sega Emulator)
    lv_obj_t* panel_ai_ = nullptr;
    lv_obj_t* panel_player_ = nullptr;
    lv_obj_t* panel_sega_ = nullptr;
    lv_obj_t* player_track_label_ = nullptr;
    lv_obj_t* player_status_label_ = nullptr;
    int current_tab_index_ = 0; // 0 = AI face, 1 = Player, 2 = Sega

    void SetupQuickSettingsOverlay(lv_obj_t* parent);
    void SetupTabPanels(lv_obj_t* parent);
    void SwitchSettingsCategory(int cat_index);
    void UpdateWifiStatusLabel();
    void RefreshRadioCatalogPage(bool reload_radio_catalog = false);
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    void ToggleHomeAssistantSettingsServer();
    void StartOtaPartitionRefresh();
    void ApplyOtaPartitionSnapshot(const OtaPartitionSwitcher::Snapshot& snapshot, bool success);
    void StartOtaPartitionSwitch(int index);
    void ShowOtaPartitionDialog(int index, const OtaPartitionSwitcher::PartitionInfo& info);
    void CloseOtaPartitionDialog(bool reset_operation = true);
#endif

public:
    void ToggleQuickSettings();
    void RestartVolumePopupTimer();
    void SyncVolumePopup();
    void ToggleMute();
    void StartOtaCheck();
    void SetOtaUpdateAvailable(bool available, const char* version) override;
    void SwitchTab(int tab_index);
    void ShowSettings(bool show);
    void SelectSettingsSection(int section);
    void UpdateSettingsInfo();
    void RefreshMediaListForDelete() { RefreshRadioCatalogPage(); }
    void RegisterDisplayActivity(const char* source = "OTHER_UI");
    bool WakeDisplayFromTouch();

    void InitializeLcdThemes();
    virtual bool Lock(int timeout_ms = 0) override;
    virtual void Unlock() override;

protected:
    // UI layout dimensions may differ from the physical panel when a board
    // renders a logical reference canvas through a display transform.
    virtual lv_coord_t GetLayoutWidth() const { return LV_HOR_RES; }
    virtual lv_coord_t GetLayoutHeight() const { return LV_VER_RES; }

    // Add protected constructor
    LcdDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel, int width,
               int height);

public:
    ~LcdDisplay();
    virtual void SetEmotion(const char* emotion) override;
    virtual void PlayReaction(FaceReaction reaction,
                              FaceReactionSource source = FaceReactionSource::Unknown) override;
    virtual void SetChatMessage(const char* role, const char* content) override;
    virtual void ClearChatMessages() override;
    virtual void SetPreviewImage(std::unique_ptr<LvglImage> image) override;
    virtual void SetupUI() override;
    virtual void NotifyBootContentChanged() override;
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    virtual void UpdateStatusBar(bool update_all = false) override;
#endif
    virtual void OnServerConnected() override;
    // Add theme switching function
    virtual void SetTheme(Theme* theme) override;

    // Set whether to hide chat messages/subtitles
    void SetHideSubtitle(bool hide);

    bool IsQuickSettingsOpen() const { return quick_settings_open_; }
};

// SPI LCD display
class SpiLcdDisplay : public LcdDisplay {
public:
    SpiLcdDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel, int width,
                  int height, int offset_x, int offset_y, bool mirror_x, bool mirror_y,
                  bool swap_xy);
};

// RGB LCD display
class RgbLcdDisplay : public LcdDisplay {
public:
    RgbLcdDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel, int width,
                  int height, int offset_x, int offset_y, bool mirror_x, bool mirror_y,
                  bool swap_xy);
};

// MIPI LCD display
class MipiLcdDisplay : public LcdDisplay {
public:
    MipiLcdDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel, int width,
                   int height, int offset_x, int offset_y, bool mirror_x, bool mirror_y,
                   bool swap_xy);
};

#endif  // LCD_DISPLAY_H
