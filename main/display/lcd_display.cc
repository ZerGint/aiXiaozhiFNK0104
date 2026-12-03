#ifndef LV_USE_KEYBOARD
#define LV_USE_KEYBOARD 1
#endif
#include "lcd_display.h"
#include "media/media_player.h"
#include "media/radio_storage.h"
#include "assets/lang_config.h"
#include "gif/lvgl_gif.h"
#include "lvgl_theme.h"
#include "settings.h"
#include "ui_theme.h"

#include "home_assistant.h"
#include "time_offset.h"
#include "saver_glyphs.h"
#include "nav_icons.h"
#include "media/track_title.h"
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
#include "media/media_resume.h"
#include "audio/wake_words/wake_model_choice.h"
#include "boards/freenove-fnk0104s/external_i2s_audio_codec.h"
#endif
#include <esp_err.h>
#include <esp_app_desc.h>
#include <esp_log.h>
#include <esp_heap_caps.h>
#include <esp_lvgl_port.h>
#include <esp_psram.h>
#include <material_symbols.h>
#include <noto_emoji.h>
#include <sdkconfig.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#ifndef LV_USE_KEYBOARD
#define LV_USE_KEYBOARD 1
#endif
#include <src/misc/cache/lv_cache.h>
#include <src/misc/lv_timer.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#include <vector>

#include "board.h"
#include "application.h"
#include "custom_ota_policy.h"
#include "ota/partition_switcher.h"
#include "audio/audio_codec.h"
#include "media/radio_browser.h"
#include "media/audius_music.h"
#include "media/sd_music_player.h"
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
#include <wifi_manager.h>
#include "boards/freenove-fnk0104s/home_assistant_settings_server.h"
#include "weather/weather_service.h"
#endif

#define TAG "LcdDisplay"

#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
// FNK0104B runs the FNK0104S interface on a 320x240 panel. The layout code in
// this file is written for the S 480x320 canvas; for B every coordinate is
// converted to the panel when an object is configured, so LVGL renders
// natively (no screen-wide transform layer) and touch hit-testing stays exact.
// Width scales by 2/3 and height by 3/4; square sizes and radii use the width
// factor so circles and square buttons keep their shape. Fonts are swapped for
// the next smaller face at compile time.
#define font_noto_sans_radio_16_4 font_noto_sans_radio_12_4
#define font_noto_sans_radio_14_4 font_noto_sans_radio_12_4
#define font_noto_sans_basic_30_4 font_noto_sans_basic_20_4
#define font_material_symbols_30_4 font_material_symbols_20_4
#undef LV_FONT_DEFAULT
#define LV_FONT_DEFAULT (&lv_font_montserrat_12)
#define FNK_B_SMALL_FONT (&lv_font_montserrat_10)
// Overlays sized from the screen resolution use the same logical canvas.
#undef LV_HOR_RES
#define LV_HOR_RES 480
#undef LV_VER_RES
#define LV_VER_RES 320

namespace fnk_b_layout {
constexpr int32_t kLogicalWidth = 480;
constexpr int32_t kLogicalHeight = 320;
constexpr int32_t kPanelWidth = 320;
constexpr int32_t kPanelHeight = 240;

inline bool IsSpecial(int32_t value) {
    return LV_COORD_IS_SPEC(value) || value == LV_RADIUS_CIRCLE;
}

inline int32_t Scale(int32_t value, int32_t num, int32_t den) {
    if (IsSpecial(value)) return value;
    return value >= 0 ? (value * num + den / 2) / den : -((-value * num + den / 2) / den);
}

inline int32_t X(int32_t value) { return Scale(value, kPanelWidth, kLogicalWidth); }
inline int32_t Y(int32_t value) { return Scale(value, kPanelHeight, kLogicalHeight); }
inline int32_t Stroke(int32_t value) {
    return value > 0 ? std::max<int32_t>(1, X(value)) : value;
}

inline void SetPos(lv_obj_t* obj, int32_t x, int32_t y) { lv_obj_set_pos(obj, X(x), Y(y)); }
inline void SetSize(lv_obj_t* obj, int32_t w, int32_t h) {
    if (w == h && !IsSpecial(w)) {
        const int32_t side = X(w);
        lv_obj_set_size(obj, side, side);
        return;
    }
    lv_obj_set_size(obj, X(w), Y(h));
}
inline void SetWidth(lv_obj_t* obj, int32_t w) { lv_obj_set_width(obj, X(w)); }
inline void SetHeight(lv_obj_t* obj, int32_t h) { lv_obj_set_height(obj, Y(h)); }
inline void Align(lv_obj_t* obj, lv_align_t align, int32_t x, int32_t y) {
    lv_obj_align(obj, align, X(x), Y(y));
}
inline void Radius(lv_obj_t* obj, int32_t v, lv_style_selector_t s) {
    lv_obj_set_style_radius(obj, X(v), s);
}
inline void BorderWidth(lv_obj_t* obj, int32_t v, lv_style_selector_t s) {
    lv_obj_set_style_border_width(obj, Stroke(v), s);
}
inline void ShadowWidth(lv_obj_t* obj, int32_t v, lv_style_selector_t s) {
    lv_obj_set_style_shadow_width(obj, X(v), s);
}
inline void PadAll(lv_obj_t* obj, int32_t v, lv_style_selector_t s) {
    lv_obj_set_style_pad_all(obj, X(v), s);
}
inline void PadLeft(lv_obj_t* obj, int32_t v, lv_style_selector_t s) {
    lv_obj_set_style_pad_left(obj, X(v), s);
}
inline void PadRight(lv_obj_t* obj, int32_t v, lv_style_selector_t s) {
    lv_obj_set_style_pad_right(obj, X(v), s);
}
inline void PadTop(lv_obj_t* obj, int32_t v, lv_style_selector_t s) {
    lv_obj_set_style_pad_top(obj, Y(v), s);
}
inline void PadBottom(lv_obj_t* obj, int32_t v, lv_style_selector_t s) {
    lv_obj_set_style_pad_bottom(obj, Y(v), s);
}
inline void PadRow(lv_obj_t* obj, int32_t v, lv_style_selector_t s) {
    lv_obj_set_style_pad_row(obj, Y(v), s);
}
inline void MarginLeft(lv_obj_t* obj, int32_t v, lv_style_selector_t s) {
    lv_obj_set_style_margin_left(obj, X(v), s);
}
inline void MinWidth(lv_obj_t* obj, int32_t v, lv_style_selector_t s) {
    lv_obj_set_style_min_width(obj, X(v), s);
}
inline int32_t PanelToLogicalHeight(int32_t h) { return Scale(h, kLogicalHeight, kPanelHeight); }
}  // namespace fnk_b_layout

#define lv_obj_set_pos(obj, x, y) fnk_b_layout::SetPos(obj, x, y)
#define lv_obj_set_size(obj, w, h) fnk_b_layout::SetSize(obj, w, h)
#define lv_obj_set_width(obj, w) fnk_b_layout::SetWidth(obj, w)
#define lv_obj_set_height(obj, h) fnk_b_layout::SetHeight(obj, h)
#define lv_obj_align(obj, align, x, y) fnk_b_layout::Align(obj, align, x, y)
#define lv_obj_set_style_radius(obj, v, s) fnk_b_layout::Radius(obj, v, s)
#define lv_obj_set_style_border_width(obj, v, s) fnk_b_layout::BorderWidth(obj, v, s)
#define lv_obj_set_style_shadow_width(obj, v, s) fnk_b_layout::ShadowWidth(obj, v, s)
#define lv_obj_set_style_pad_all(obj, v, s) fnk_b_layout::PadAll(obj, v, s)
#define lv_obj_set_style_pad_left(obj, v, s) fnk_b_layout::PadLeft(obj, v, s)
#define lv_obj_set_style_pad_right(obj, v, s) fnk_b_layout::PadRight(obj, v, s)
#define lv_obj_set_style_pad_top(obj, v, s) fnk_b_layout::PadTop(obj, v, s)
#define lv_obj_set_style_pad_bottom(obj, v, s) fnk_b_layout::PadBottom(obj, v, s)
#define lv_obj_set_style_pad_row(obj, v, s) fnk_b_layout::PadRow(obj, v, s)
#define lv_obj_set_style_margin_left(obj, v, s) fnk_b_layout::MarginLeft(obj, v, s)
#define lv_obj_set_style_min_width(obj, v, s) fnk_b_layout::MinWidth(obj, v, s)
#endif

LV_FONT_DECLARE(BUILTIN_TEXT_FONT);
LV_FONT_DECLARE(BUILTIN_ICON_FONT);
LV_FONT_DECLARE(font_material_symbols_30_4);
LV_FONT_DECLARE(font_noto_emoji_30_4);
LV_FONT_DECLARE(font_noto_sans_basic_30_4);
LV_FONT_DECLARE(font_noto_sans_radio_16_4);
LV_FONT_DECLARE(font_noto_sans_radio_14_4);
LV_FONT_DECLARE(font_noto_sans_symbols_star_20_4);
LV_FONT_DECLARE(font_material_symbols_shuffle_20_4);

namespace {

// Panel pixels of a width on the logical (FNK0104S) canvas.
int32_t PanelWidth(int32_t width) {
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    return fnk_b_layout::X(width);
#else
    return width;
#endif
}

int32_t TextWidth(const std::string& text, const lv_font_t* font) {
    lv_point_t size;
    lv_text_get_size(&size, text.c_str(), font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}

std::string TrimSpaces(const std::string& text) {
    const size_t begin = text.find_first_not_of(' ');
    if (begin == std::string::npos) return std::string();
    return text.substr(begin, text.find_last_not_of(' ') - begin + 1);
}

// One line that fits `width` panel pixels, cut at a UTF-8 character with "...".
std::string FitLine(std::string text, const lv_font_t* font, int32_t width) {
    if (TextWidth(text, font) <= width) return text;
    while (!text.empty()) {
        size_t cut = text.size() - 1;
        while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) --cut;
        text = TrimSpaces(text.substr(0, cut));
        if (TextWidth(text + "...", font) <= width) return text + "...";
    }
    return "...";
}

// A name on at most two lines of `width` panel pixels. One line when it fits;
// otherwise broken at a separator (" - ", " | ", " / ", ": ", " (") whose head
// fits, else after the last word that fits; the second line is cut with "...".
std::string SplitTwoLines(const std::string& text, const lv_font_t* font, int32_t width) {
    if (TextWidth(text, font) <= width) return text;
    struct Separator {
        const char* text;
        bool keep_in_tail;
    };
    static constexpr Separator kSeparators[] = {{" - ", false}, {" | ", false}, {" / ", false},
                                                {": ", false},  {" (", true}};
    for (const auto& sep : kSeparators) {
        const size_t sep_len = std::strlen(sep.text);
        for (size_t pos = text.rfind(sep.text); pos != std::string::npos && pos > 0;
             pos = text.rfind(sep.text, pos - 1)) {
            std::string head = TrimSpaces(text.substr(0, pos + (sep.text[0] == ':' ? 1 : 0)));
            if (!head.empty() && TextWidth(head, font) <= width) {
                const std::string tail = TrimSpaces(text.substr(sep.keep_in_tail ? pos + 1 : pos + sep_len));
                if (tail.empty()) break;
                return head + "\n" + FitLine(tail, font, width);
            }
        }
    }
    for (size_t pos = text.rfind(' '); pos != std::string::npos && pos > 0; pos = text.rfind(' ', pos - 1)) {
        const std::string head = TrimSpaces(text.substr(0, pos));
        if (!head.empty() && TextWidth(head, font) <= width)
            return head + "\n" + FitLine(TrimSpaces(text.substr(pos + 1)), font, width);
    }
    return FitLine(text, font, width);
}

// "Artist" over "Title" for a music file, each line cut to `width`.
std::string TrackTwoLines(const std::string& path, const lv_font_t* font, int32_t width) {
    std::string artist;
    std::string title;
    TrackDisplayParts(path, artist, title);
    if (artist.empty()) return SplitTwoLines(title, font, width);
    if (title.empty()) return FitLine(artist, font, width);
    return FitLine(artist, font, width) + "\n" + FitLine(title, font, width);
}

}  // namespace

namespace {

#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
struct OtaPartitionInspectTaskData {
    std::function<void(const OtaPartitionSwitcher::Snapshot&, bool)> completion;
};

void OtaPartitionInspectTask(void* arg) {
    auto* data = static_cast<OtaPartitionInspectTaskData*>(arg);
    if (!data) {
        vTaskDelete(nullptr);
        return;
    }

    auto completion = std::move(data->completion);
    delete data;

    OtaPartitionSwitcher::Snapshot snapshot;
    const bool success = OtaPartitionSwitcher::GetSnapshot(&snapshot);
    Application::GetInstance().Schedule([completion = std::move(completion), snapshot, success]() mutable {
        if (completion) completion(snapshot, success);
    });
    vTaskDelete(nullptr);
}
#endif

struct DeletePromptData {
    LcdDisplay* display;
    int index;
    lv_obj_t* box;
};
static void ShowDeletePrompt(LcdDisplay* display, int index, const char* name);
struct TrackItemData {
    LcdDisplay* display;
    int index;
    lv_timer_t* timer = nullptr;
    bool suppress_click = false;
};
static void TrackLongPressTimer(lv_timer_t* timer) {
    auto* item = static_cast<TrackItemData*>(lv_timer_get_user_data(timer));
    if (!item) return;
    item->timer = nullptr;
    // The release following a long press still produces LV_EVENT_CLICKED.
    // Consume that event so opening the delete prompt never starts playback.
    item->suppress_click = true;
    std::string name = SdMusicPlayer::GetInstance().GetPlaylistTrack(item->index);
    if (!name.empty()) {
        const size_t slash = name.find_last_of('/');
        if (slash != std::string::npos) name.erase(0, slash + 1);
        ShowDeletePrompt(item->display, item->index, name.c_str());
    }
    lv_timer_delete(timer);
}

static void CloseDeletePrompt(DeletePromptData* data) {
    if (data && data->box) lv_obj_delete(data->box);
    delete data;
}

static void DeletePromptEvent(lv_event_t* event) {
    auto* data = static_cast<DeletePromptData*>(lv_event_get_user_data(event));
    if (!data || lv_event_get_code(event) != LV_EVENT_CLICKED) return;
    const auto* label = static_cast<lv_obj_t*>(lv_event_get_target(event));
    const char* text = lv_label_get_text(lv_obj_get_child(label, 0));
    if (text && std::strcmp(text, Lang::Strings::UI_YES) == 0) {
        std::string error;
        if (!SdMusicPlayer::GetInstance().DeleteTrack(data->index, error))
            ESP_LOGW(TAG, "Track delete rejected: %s", error.c_str());
        else if (data->display) data->display->RefreshMediaListForDelete();
    }
    CloseDeletePrompt(data);
}

static void ShowDeletePrompt(LcdDisplay* display, int index, const char* name) {
    auto* box = lv_obj_create(lv_layer_top());
    lv_obj_set_size(box, 300, 130); lv_obj_center(box);
    // Make the modal itself the touch target outside its buttons. Without
    // CLICKABLE, LVGL can pass a touch through to controls behind the dialog.
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(box, lv_color_black(), 0);
    lv_obj_set_style_border_width(box, 2, 0);
    auto* text = lv_label_create(box);
    lv_label_set_text_fmt(text, Lang::Strings::UI_DELETE_TRACK_CONFIRM, name);
    lv_obj_set_style_text_font(text, &font_noto_sans_radio_16_4, 0);
    lv_obj_set_style_text_color(text, lv_color_white(), 0);
    lv_obj_set_style_text_align(text, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(text, LV_ALIGN_TOP_MID, 0, 12);
    auto* yes = lv_btn_create(box);
    lv_obj_set_size(yes, 90, 38);
    lv_obj_align(yes, LV_ALIGN_BOTTOM_LEFT, 35, -7);
    auto* yl = lv_label_create(yes);
    lv_label_set_text(yl, Lang::Strings::UI_YES);
    lv_obj_set_style_text_font(yl, &font_noto_sans_radio_16_4, 0);
    lv_obj_set_style_text_color(yl, lv_color_white(), 0);
    lv_obj_center(yl);
    auto* no = lv_btn_create(box);
    lv_obj_set_size(no, 90, 38);
    lv_obj_align(no, LV_ALIGN_BOTTOM_RIGHT, -35, -7);
    auto* nl = lv_label_create(no);
    lv_label_set_text(nl, Lang::Strings::UI_NO);
    lv_obj_set_style_text_font(nl, &font_noto_sans_radio_16_4, 0);
    lv_obj_set_style_text_color(nl, lv_color_white(), 0);
    lv_obj_center(nl);
    auto* data = new DeletePromptData{display, index, box};
    lv_obj_add_event_cb(yes, DeletePromptEvent, LV_EVENT_CLICKED, data);
    lv_obj_add_event_cb(no, DeletePromptEvent, LV_EVENT_CLICKED, data);
}

static void LogUiMemory(const char* marker) {
    ESP_LOGI(TAG, "%s internal_free=%u internal_largest=%u dma_free=%u dma_largest=%u spiram_free=%u spiram_largest=%u", marker,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
}

// Colours of the active theme (see ui_theme.h).
#define kBg (ui_theme::Active().bg)
#define kTop (ui_theme::Active().top)
#define kNav (ui_theme::Active().nav)
#define kPanel (ui_theme::Active().panel)
#define kPanel2 (ui_theme::Active().panel2)
#define kCard (ui_theme::Active().card)
#define kCardHi (ui_theme::Active().card_hi)
#define kAccent (ui_theme::Active().accent)
#define kBorder (ui_theme::Active().border)
#define kText (ui_theme::Active().text)
#define kMuted (ui_theme::Active().muted)
#define kOnAccent (ui_theme::Active().on_accent)

constexpr uint32_t kAutoBrightnessTimeoutMs[] = {
    30 * 1000,
    60 * 1000,
    3 * 60 * 1000,
    5 * 60 * 1000,
    10 * 60 * 1000,
};
constexpr const char* kAutoBrightnessTimeoutLabels[] = {Lang::Strings::UI_DELAY_30_S, Lang::Strings::UI_DELAY_1_MIN, Lang::Strings::UI_DELAY_3_MIN, Lang::Strings::UI_DELAY_5_MIN, Lang::Strings::UI_DELAY_10_MIN};
constexpr uint8_t kDefaultAutoBrightnessTimeoutIndex = 2;

#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
constexpr uint32_t kBootIntroDurationMs = 1400;
constexpr uint32_t kBootMinimumDisplayMs = 1750;
constexpr uint32_t kBootMaximumDisplayMs = 8000;
constexpr uint32_t kBootExitDurationMs = 300;
constexpr uint32_t kBootTimerPeriodMs = 33;
constexpr int kBootBarCount = 5;
constexpr int kBootBarXOffsets[kBootBarCount] = {-38, -19, 0, 19, 38};
constexpr int kBootBarAmplitudes[kBootBarCount] = {14, 24, 34, 24, 14};
#endif



static void DisableScroll(lv_obj_t* obj)
{
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(obj, LV_SCROLLBAR_MODE_OFF);
}

// A list row is one line high when its text is one line, two lines high otherwise.
static int RowHeight(const std::string& text) { return text.find('\n') == std::string::npos ? 28 : 44; }

static lv_obj_t* MakePanel(lv_obj_t* parent, int w, int h)
{
    auto p = lv_obj_create(parent);

    lv_obj_set_size(p, w, h);

    lv_obj_set_style_radius(p, 14, 0);
    lv_obj_set_style_bg_color(p, kPanel, 0);
    lv_obj_set_style_border_width(p, 1, 0);
    lv_obj_set_style_border_color(p, kBorder, 0);

    DisableScroll(p);

    return p;
}

static lv_obj_t* MakeButton(lv_obj_t* parent,
                            const char* text,
                            int w,
                            int h,
                            lv_color_t bg)
{
    auto b = lv_btn_create(parent);

    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, 10, 0);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    DisableScroll(b);

    auto l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, kText, 0);
    lv_obj_center(l);

    return b;
}

#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
static lv_obj_t* WeatherShape(lv_obj_t* parent, int x, int y, int w, int h, lv_color_t color,
                              int radius = 0) {
    auto object = lv_obj_create(parent);
    lv_obj_set_pos(object, x, y);
    lv_obj_set_size(object, w, h);
    lv_obj_set_style_pad_all(object, 0, 0);
    lv_obj_set_style_border_width(object, 0, 0);
    lv_obj_set_style_bg_color(object, color, 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(object, radius, 0);
    lv_obj_remove_flag(
        object, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
    return object;
}

static void DrawWeatherIcon(lv_obj_t* root, WeatherIcon icon, bool large, bool night = false) {
    lv_obj_clean(root);
    const int scale = large ? 2 : 1;
    const lv_color_t sun_color = lv_color_hex(0xFFD54F);
    const lv_color_t cloud_color = lv_color_hex(0xD7E3EE);
    const lv_color_t rain_color = lv_color_hex(0x42A5F5);
    const lv_color_t storm_color = lv_color_hex(0xFFC107);
    const lv_color_t snow_color = lv_color_hex(0xEAF6FF);
    const lv_color_t fog_color = lv_color_hex(0x90A4AE);
    if ((icon == WeatherIcon::Clear || icon == WeatherIcon::PartlyCloudy) && night) {
        // Crescent moon: a disc with a background-coloured disc cut out of its
        // lower right, so the crescent shows at the upper left and still peeks
        // out above the cloud for "partly cloudy".
        WeatherShape(root, 4 * scale, 1 * scale, 13 * scale, 13 * scale, lv_color_hex(0xE6EEF8),
                     LV_RADIUS_CIRCLE);
        WeatherShape(root, 8 * scale, 3 * scale, 12 * scale, 12 * scale, kPanel2, LV_RADIUS_CIRCLE);
    } else if (icon == WeatherIcon::Clear || icon == WeatherIcon::PartlyCloudy) {
        WeatherShape(root, 5 * scale, 3 * scale, 12 * scale, 12 * scale, sun_color,
                     LV_RADIUS_CIRCLE);
    }
    if (icon == WeatherIcon::Cloudy || icon == WeatherIcon::PartlyCloudy ||
        icon == WeatherIcon::Rain || icon == WeatherIcon::Storm || icon == WeatherIcon::Snow) {
        WeatherShape(root, 4 * scale, 10 * scale, 22 * scale, 8 * scale, cloud_color,
                     4 * scale);
        WeatherShape(root, 8 * scale, 6 * scale, 10 * scale, 10 * scale, cloud_color,
                     LV_RADIUS_CIRCLE);
        WeatherShape(root, 15 * scale, 8 * scale, 9 * scale, 9 * scale, cloud_color,
                     LV_RADIUS_CIRCLE);
    }
    if (icon == WeatherIcon::Fog) {
        for (int i = 0; i < 3; ++i)
            WeatherShape(root, (3 + i * 2) * scale, (6 + i * 6) * scale,
                         (23 - i * 4) * scale, 2 * scale, fog_color, scale);
    } else if (icon == WeatherIcon::Rain || icon == WeatherIcon::Storm) {
        for (int i = 0; i < 3; ++i)
            WeatherShape(root, (7 + i * 7) * scale, 21 * scale, 2 * scale,
                         (icon == WeatherIcon::Storm && i == 1 ? 7 : 5) * scale,
                         icon == WeatherIcon::Storm ? storm_color : rain_color, scale);
    } else if (icon == WeatherIcon::Snow) {
        for (int i = 0; i < 3; ++i)
            WeatherShape(root, (7 + i * 7) * scale, 22 * scale, 3 * scale, 3 * scale,
                         snow_color, LV_RADIUS_CIRCLE);
    }
}
#endif

}

namespace {
constexpr const char* kProjectShuffleIcon = "\xEE\x81\x83"; // U+E043
}

void LcdDisplay::InitializeLcdThemes() {
    auto text_font = std::make_shared<LvglBuiltInFont>(&BUILTIN_TEXT_FONT);
    auto icon_font = std::make_shared<LvglBuiltInFont>(&BUILTIN_ICON_FONT);
    auto large_icon_font = std::make_shared<LvglBuiltInFont>(&font_material_symbols_30_4);
    auto emoji_font = std::make_shared<LvglBuiltInFont>(&font_noto_emoji_30_4);

    // light theme
    auto light_theme = new LvglTheme("light");
    light_theme->set_background_color(lv_color_hex(0xFFFFFF));
    light_theme->set_text_color(lv_color_hex(0x000000));
    light_theme->set_chat_background_color(lv_color_hex(0xE0E0E0));
    light_theme->set_user_bubble_color(lv_color_hex(0x00FF00));
    light_theme->set_assistant_bubble_color(lv_color_hex(0xDDDDDD));
    light_theme->set_system_bubble_color(lv_color_hex(0xFFFFFF));
    light_theme->set_system_text_color(lv_color_hex(0x000000));
    light_theme->set_border_color(lv_color_hex(0x000000));
    light_theme->set_low_battery_color(lv_color_hex(0x000000));
    light_theme->set_text_font(text_font);
    light_theme->set_icon_font(icon_font);
    light_theme->set_large_icon_font(large_icon_font);
    light_theme->set_emoji_font(emoji_font);

    // dark theme
    auto dark_theme = new LvglTheme("dark");
    dark_theme->set_background_color(lv_color_hex(0x000000));
    dark_theme->set_text_color(lv_color_hex(0xFFFFFF));
    dark_theme->set_chat_background_color(lv_color_hex(0x1F1F1F));
    dark_theme->set_user_bubble_color(lv_color_hex(0x00FF00));
    dark_theme->set_assistant_bubble_color(lv_color_hex(0x222222));
    dark_theme->set_system_bubble_color(lv_color_hex(0x000000));
    dark_theme->set_system_text_color(lv_color_hex(0xFFFFFF));
    dark_theme->set_border_color(lv_color_hex(0xFFFFFF));
    dark_theme->set_low_battery_color(lv_color_hex(0xFF0000));
    dark_theme->set_text_font(text_font);
    dark_theme->set_icon_font(icon_font);
    dark_theme->set_large_icon_font(large_icon_font);
    dark_theme->set_emoji_font(emoji_font);

    auto& theme_manager = LvglThemeManager::GetInstance();
    theme_manager.RegisterTheme("light", light_theme);
    theme_manager.RegisterTheme("dark", dark_theme);
}



LcdDisplay::LcdDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel, int width,
                       int height)
    : panel_io_(panel_io), panel_(panel) {
    width_ = width;
    height_ = height;

    // Initialize LCD themes
    InitializeLcdThemes();

    // Load theme from settings
    Settings settings("display", false);
    settings.SetString("theme", "dark");
    std::string theme_name = "dark";
    current_theme_ = LvglThemeManager::GetInstance().GetTheme(theme_name);

    // Create a timer to hide the preview image
    esp_timer_create_args_t preview_timer_args = {
        .callback =
            [](void* arg) {
                LcdDisplay* display = static_cast<LcdDisplay*>(arg);
                display->SetPreviewImage(nullptr);
            },
        .arg = this,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "preview_timer",
        .skip_unhandled_events = false,
    };
    esp_timer_create(&preview_timer_args, &preview_timer_);
}


SpiLcdDisplay::SpiLcdDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel,
                             int width, int height, int offset_x, int offset_y, bool mirror_x,
                             bool mirror_y, bool swap_xy)
    : LcdDisplay(panel_io, panel, width, height) {
    // draw white
    std::vector<uint16_t> buffer(width_, 0xFFFF);
    for (int y = 0; y < height_; y++) {
        esp_lcd_panel_draw_bitmap(panel_, 0, y, width_, y + 1, buffer.data());
    }

    // Set the display to on
    ESP_LOGI(TAG, "Turning display on");
    {
        esp_err_t __err = esp_lcd_panel_disp_on_off(panel_, true);
        if (__err == ESP_ERR_NOT_SUPPORTED) {
            ESP_LOGW(TAG, "Panel does not support disp_on_off; assuming ON");
        } else {
            ESP_ERROR_CHECK(__err);
        }
    }

    ESP_LOGI(TAG, "Initialize LVGL library");
    lv_init();

#if CONFIG_SPIRAM
    // lv image cache, currently only PNG is supported
    size_t psram_size_mb = esp_psram_get_size() / 1024 / 1024;
    if (psram_size_mb >= 8) {
        lv_image_cache_resize(2 * 1024 * 1024, true);
        ESP_LOGI(TAG, "Use 2MB of PSRAM for image cache");
    } else if (psram_size_mb >= 2) {
        lv_image_cache_resize(512 * 1024, true);
        ESP_LOGI(TAG, "Use 512KB of PSRAM for image cache");
    }
#endif

    ESP_LOGI(TAG, "Initialize LVGL port");
    lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    port_cfg.task_priority = 1;
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    // The layered face uses LVGL's PNG image decoder for several persistent
    // image objects. Keep the 12 KiB stack required for image composition.
    // The LVGL task must remain in internal RAM: it can run while Wi-Fi/TLS
    // or audio code temporarily disables the flash cache, when PSRAM stacks
    // are not safe to access.
    port_cfg.task_stack = 9216;
#endif
#if CONFIG_SOC_CPU_CORES_NUM > 1
    port_cfg.task_affinity = 1;
#endif
    lvgl_port_init(&port_cfg);

    ESP_LOGI(TAG, "Adding LCD display");
    const lvgl_port_display_cfg_t display_cfg = {
        .io_handle = panel_io_,
        .panel_handle = panel_,
        .control_handle = nullptr,
        .buffer_size = static_cast<uint32_t>(width_ * 20),
        .double_buffer = false,
        .trans_size = 0,
        .hres = static_cast<uint32_t>(width_),
        .vres = static_cast<uint32_t>(height_),
        .monochrome = false,
        .rotation =
            {
                .swap_xy = swap_xy,
                .mirror_x = mirror_x,
                .mirror_y = mirror_y,
            },
        .color_format = LV_COLOR_FORMAT_RGB565,
        .flags =
            {
                .buff_dma = 1,
                .buff_spiram = 0,
                .sw_rotate = 0,
                .swap_bytes = 1,
                .full_refresh = 0,
                .direct_mode = 0,
            },
    };

    display_ = lvgl_port_add_disp(&display_cfg);
    if (display_ == nullptr) {
        ESP_LOGE(TAG, "Failed to add display");
        return;
    }
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    lv_display_add_event_cb(display_, LcdDisplay::OnBootDisplayEvent, LV_EVENT_ALL, this);
#endif

    if (offset_x != 0 || offset_y != 0) {
        lv_display_set_offset(display_, offset_x, offset_y);
    }
}

// RGB LCD implementation
RgbLcdDisplay::RgbLcdDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel,
                             int width, int height, int offset_x, int offset_y, bool mirror_x,
                             bool mirror_y, bool swap_xy)
    : LcdDisplay(panel_io, panel, width, height) {
    // draw white
    std::vector<uint16_t> buffer(width_, 0xFFFF);
    for (int y = 0; y < height_; y++) {
        esp_lcd_panel_draw_bitmap(panel_, 0, y, width_, y + 1, buffer.data());
    }

    ESP_LOGI(TAG, "Initialize LVGL library");
    lv_init();

    ESP_LOGI(TAG, "Initialize LVGL port");
    lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    port_cfg.task_priority = 1;
    port_cfg.timer_period_ms = 50;
    lvgl_port_init(&port_cfg);

    ESP_LOGI(TAG, "Adding LCD display");
    const lvgl_port_display_cfg_t display_cfg = {
        .io_handle = panel_io_,
        .panel_handle = panel_,
        .buffer_size = static_cast<uint32_t>(width_ * 20),
        .double_buffer = true,
        .hres = static_cast<uint32_t>(width_),
        .vres = static_cast<uint32_t>(height_),
        .rotation =
            {
                .swap_xy = swap_xy,
                .mirror_x = mirror_x,
                .mirror_y = mirror_y,
            },
        .flags =
            {
                .buff_dma = 1,
                .swap_bytes = 0,
                .full_refresh = 1,
                .direct_mode = 1,
            },
    };

    const lvgl_port_display_rgb_cfg_t rgb_cfg = {.flags = {
                                                     .bb_mode = true,
                                                     .avoid_tearing = true,
                                                 }};

    display_ = lvgl_port_add_disp_rgb(&display_cfg, &rgb_cfg);
    if (display_ == nullptr) {
        ESP_LOGE(TAG, "Failed to add RGB display");
        return;
    }

    if (offset_x != 0 || offset_y != 0) {
        lv_display_set_offset(display_, offset_x, offset_y);
    }
}

MipiLcdDisplay::MipiLcdDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel,
                               int width, int height, int offset_x, int offset_y, bool mirror_x,
                               bool mirror_y, bool swap_xy)
    : LcdDisplay(panel_io, panel, width, height) {
    ESP_LOGI(TAG, "Initialize LVGL library");
    lv_init();

    ESP_LOGI(TAG, "Initialize LVGL port");
    lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    lvgl_port_init(&port_cfg);

    ESP_LOGI(TAG, "Adding LCD display");
    const lvgl_port_display_cfg_t disp_cfg = {
        .io_handle = panel_io,
        .panel_handle = panel,
        .control_handle = nullptr,
        .buffer_size = static_cast<uint32_t>(width_ * 50),
        .double_buffer = false,
        .hres = static_cast<uint32_t>(width_),
        .vres = static_cast<uint32_t>(height_),
        .monochrome = false,
        /* Rotation values must be same as used in esp_lcd for initial settings of the screen */
        .rotation =
            {
                .swap_xy = swap_xy,
                .mirror_x = mirror_x,
                .mirror_y = mirror_y,
            },
        .flags =
            {
                .buff_dma = true,
                .buff_spiram = false,
                .sw_rotate = true,
            },
    };

    const lvgl_port_display_dsi_cfg_t dpi_cfg = {.flags = {
                                                     .avoid_tearing = false,
                                                 }};
    display_ = lvgl_port_add_disp_dsi(&disp_cfg, &dpi_cfg);
    if (display_ == nullptr) {
        ESP_LOGE(TAG, "Failed to add display");
        return;
    }

    if (offset_x != 0 || offset_y != 0) {
        lv_display_set_offset(display_, offset_x, offset_y);
    }
}

LcdDisplay::~LcdDisplay() {
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    DestroyBootAnimation();
#endif
    if (service_timer_) lv_timer_delete(service_timer_);
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    if (anime_face_timer_) {
        lv_timer_delete(anime_face_timer_);
        anime_face_timer_ = nullptr;
    }
    if (anime_face_touch_ != nullptr) {
        lv_obj_del(anime_face_touch_);
        anime_face_touch_ = nullptr;
    }
#endif

    SetPreviewImage(nullptr);

    // Clean up GIF controller
    if (gif_controller_) {
        gif_controller_->Stop();
        gif_controller_.reset();
    }

    if (preview_timer_ != nullptr) {
        esp_timer_stop(preview_timer_);
        esp_timer_delete(preview_timer_);
    }

    if (preview_image_ != nullptr) {
        lv_obj_del(preview_image_);
    }
    if (chat_message_label_ != nullptr) {
        lv_obj_del(chat_message_label_);
    }
    if (emoji_label_ != nullptr) {
        lv_obj_del(emoji_label_);
    }
    if (emoji_image_ != nullptr) {
        lv_obj_del(emoji_image_);
    }
    if (emoji_box_ != nullptr) {
        lv_obj_del(emoji_box_);
    }
    if (content_ != nullptr) {
        lv_obj_del(content_);
    }
    if (bottom_bar_ != nullptr) {
        lv_obj_del(bottom_bar_);
    }
    if (status_bar_ != nullptr) {
        lv_obj_del(status_bar_);
    }
    if (top_bar_ != nullptr) {
        lv_obj_del(top_bar_);
    }
    if (side_bar_ != nullptr) {
        lv_obj_del(side_bar_);
    }
    if (container_ != nullptr) {
        lv_obj_del(container_);
    }
    if (display_ != nullptr) {
        lv_display_delete(display_);
    }

    if (panel_ != nullptr) {
        esp_lcd_panel_del(panel_);
    }
    if (panel_io_ != nullptr) {
        esp_lcd_panel_io_del(panel_io_);
    }
}

bool LcdDisplay::Lock(int timeout_ms) { return lvgl_port_lock(timeout_ms); }

void LcdDisplay::Unlock() { lvgl_port_unlock(); }

#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
void LcdDisplay::UpdateStatusBar(bool update_all) {
    LvglDisplay::UpdateStatusBar(update_all);
    {
        // The common status bar clears the speaker icon when unmuted; FNK
        // always shows it (crossed out at 0).
        DisplayLockGuard lock(this);
        SyncVolumePopup();
    }

    if (network_ip_label_ == nullptr) {
        return;
    }

    const std::string ip_address = WifiManager::GetInstance().GetIpAddress();
    DisplayLockGuard lock(this);
    lv_label_set_text(network_ip_label_,
                      ip_address.empty() ? "--.--.--.--" : ip_address.c_str());
    if (ha_status_label_ != nullptr) {
        lv_label_set_text(ha_status_label_,
                          HomeAssistant::GetInstance().IsConnectionVerified() ? "HA" : "");
    }
    if (ha_settings_button_ != nullptr) {
        lv_obj_set_style_bg_color(ha_settings_button_,
                                  HomeAssistantSettingsServer::GetInstance().IsRunning() ? kAccent : kCard, 0);
        auto* caption = lv_obj_get_child(ha_settings_button_, 0);
        if (caption != nullptr) {
            lv_label_set_text(caption, HomeAssistantSettingsServer::GetInstance().IsRunning()
                                           ? Lang::Strings::UI_STOP : Lang::Strings::UI_SET_UP);
        }
    }
}
#endif

#if CONFIG_USE_WECHAT_MESSAGE_STYLE
void LcdDisplay::SetupUI() {
    // Prevent duplicate calls - if already called, return early
    if (setup_ui_called_) {
        ESP_LOGW(TAG, "SetupUI() called multiple times, skipping duplicate call");
        return;
    }

    LogUiMemory("UI_MEM_BEFORE_SETUP");
    LogUiMemory("UI_MEM_BEFORE_SETUP");
    Display::SetupUI();  // Mark SetupUI as called
    DisplayLockGuard lock(this);
    LogUiMemory("UI_MEM_BEFORE_COMMON_SHELL");

    auto lvgl_theme = static_cast<LvglTheme*>(current_theme_);
    auto text_font = lvgl_theme->text_font()->font();
    auto icon_font = lvgl_theme->icon_font()->font();
    auto large_icon_font = lvgl_theme->large_icon_font()->font();

    auto screen = lv_screen_active();
    lv_obj_set_style_text_font(screen, text_font, 0);
    lv_obj_set_style_text_color(screen, lvgl_theme->text_color(), 0);
    lv_obj_set_style_bg_color(screen, lvgl_theme->background_color(), 0);

    /* Container */
    container_ = lv_obj_create(screen);
    lv_obj_set_size(container_, GetLayoutWidth(), GetLayoutHeight());
    lv_obj_set_style_radius(container_, 0, 0);
    lv_obj_set_flex_flow(container_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(container_, 0, 0);
    lv_obj_set_style_border_width(container_, 0, 0);
    lv_obj_set_style_pad_row(container_, 0, 0);
    lv_obj_set_style_bg_color(container_, lvgl_theme->background_color(), 0);
    lv_obj_set_style_border_color(container_, lvgl_theme->border_color(), 0);

    /* Layer 1: Top bar - for status icons */
    top_bar_ = lv_obj_create(container_);
    lv_obj_set_size(top_bar_, GetLayoutWidth(), LV_SIZE_CONTENT);
    lv_obj_set_style_radius(top_bar_, 0, 0);
    lv_obj_set_style_bg_opa(top_bar_, LV_OPA_50, 0);  // 50% opacity background
    lv_obj_set_style_bg_color(top_bar_, lvgl_theme->background_color(), 0);
    lv_obj_set_style_border_width(top_bar_, 0, 0);
    lv_obj_set_style_pad_all(top_bar_, 0, 0);
    lv_obj_set_style_pad_top(top_bar_, lvgl_theme->spacing(2), 0);
    lv_obj_set_style_pad_bottom(top_bar_, lvgl_theme->spacing(2), 0);
    lv_obj_set_style_pad_left(top_bar_, lvgl_theme->spacing(4), 0);
    lv_obj_set_style_pad_right(top_bar_, lvgl_theme->spacing(4), 0);
    lv_obj_set_flex_flow(top_bar_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top_bar_, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollbar_mode(top_bar_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(top_bar_, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_ELASTIC | LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_SCROLL_CHAIN_HOR | LV_OBJ_FLAG_SCROLL_CHAIN_VER);

    // Left icon
    network_label_ = lv_label_create(top_bar_);
    lv_label_set_text(network_label_, MATERIAL_SYMBOLS_WIFI);
    lv_obj_set_style_text_font(network_label_, icon_font, 0);
    lv_obj_set_style_text_color(network_label_, lvgl_theme->text_color(), 0);

    // Right icons container
    lv_obj_t* right_icons = lv_obj_create(top_bar_);
    lv_obj_set_size(right_icons, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(right_icons, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(right_icons, 0, 0);
    lv_obj_set_style_pad_all(right_icons, 0, 0);
    lv_obj_set_flex_flow(right_icons, LV_FLEX_FLOW_ROW);
    lv_obj_set_width(right_icons, 160);
    lv_obj_set_height(right_icons, 24);
    lv_obj_remove_flag(right_icons, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_ELASTIC | LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_SCROLL_CHAIN_HOR | LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    lv_obj_set_scrollbar_mode(right_icons, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_align(right_icons, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    mute_label_ = lv_label_create(right_icons);
    auto initial_codec = Board::GetInstance().GetAudioCodec();
    lv_label_set_text(mute_label_, MATERIAL_SYMBOLS_VOLUME_UP);
    lv_obj_set_style_text_font(mute_label_, icon_font, 0);
    lv_obj_set_style_text_color(mute_label_, lvgl_theme->text_color(), 0);
    top_volume_value_label_ = lv_label_create(right_icons);
    lv_label_set_text_fmt(top_volume_value_label_, "%d%%", initial_codec ? initial_codec->output_volume() : 0);
    lv_obj_set_style_text_font(top_volume_value_label_, text_font, 0);
    lv_obj_set_style_text_color(top_volume_value_label_, lvgl_theme->text_color(), 0);
    lv_obj_set_style_margin_left(top_volume_value_label_, 3, 0);

    battery_label_ = lv_label_create(right_icons);
    lv_label_set_text(battery_label_, "");
    lv_obj_set_style_text_font(battery_label_, icon_font, 0);
    lv_obj_set_style_text_color(battery_label_, lvgl_theme->text_color(), 0);
    lv_obj_set_style_margin_left(battery_label_, lvgl_theme->spacing(2), 0);
    top_battery_value_label_ = lv_label_create(right_icons);
    lv_label_set_text(top_battery_value_label_, "--%");
    lv_obj_set_style_text_font(top_battery_value_label_, text_font, 0);
    lv_obj_set_style_text_color(top_battery_value_label_, lvgl_theme->text_color(), 0);
    lv_obj_set_style_margin_left(top_battery_value_label_, 3, 0);

    /* Layer 2: Status bar - for center text labels */
    status_bar_ = lv_obj_create(screen);
    lv_obj_set_size(status_bar_, GetLayoutWidth(), LV_SIZE_CONTENT);
    lv_obj_set_style_radius(status_bar_, 0, 0);
    lv_obj_set_style_bg_opa(status_bar_, LV_OPA_TRANSP, 0);  // Transparent background
    lv_obj_set_style_border_width(status_bar_, 0, 0);
    lv_obj_set_style_pad_all(status_bar_, 0, 0);
    lv_obj_set_style_pad_top(status_bar_, lvgl_theme->spacing(2), 0);
    lv_obj_set_style_pad_bottom(status_bar_, lvgl_theme->spacing(2), 0);
    lv_obj_set_scrollbar_mode(status_bar_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_layout(status_bar_, LV_LAYOUT_NONE, 0);  // Use absolute positioning
    lv_obj_align(status_bar_, LV_ALIGN_TOP_MID, 0, 0);        // Overlap with top_bar_

    notification_label_ = lv_label_create(status_bar_);
    lv_obj_set_width(notification_label_, GetLayoutWidth() * 0.8);
    lv_obj_set_style_text_align(notification_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(notification_label_, lvgl_theme->text_color(), 0);
    lv_label_set_text(notification_label_, "");
    lv_obj_align(notification_label_, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(notification_label_, LV_OBJ_FLAG_HIDDEN);

    status_label_ = lv_label_create(status_bar_);
    lv_obj_set_width(status_label_, GetLayoutWidth() * 0.8);
    lv_label_set_long_mode(status_label_, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(status_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(status_label_, lvgl_theme->text_color(), 0);
    lv_label_set_text(status_label_, Lang::Strings::INITIALIZING);
    lv_obj_align(status_label_, LV_ALIGN_CENTER, 0, 0);

    /* Content - Chat area */
    content_ = lv_obj_create(container_);
    lv_obj_set_style_radius(content_, 0, 0);
    lv_obj_set_width(content_, GetLayoutWidth());
    lv_obj_set_flex_grow(content_, 1);
    lv_obj_set_style_pad_all(content_, lvgl_theme->spacing(4), 0);
    lv_obj_set_style_border_width(content_, 0, 0);
    lv_obj_set_style_bg_color(content_, lvgl_theme->chat_background_color(),
                              0);  // Background for chat area

    // Enable scrolling for chat content
    lv_obj_set_scrollbar_mode(content_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_dir(content_, LV_DIR_VER);

    // Create a flex container for chat messages
    lv_obj_set_flex_flow(content_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(content_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(content_, lvgl_theme->spacing(4), 0);  // Space between messages

    // We'll create chat messages dynamically in SetChatMessage
    chat_message_label_ = nullptr;

    low_battery_popup_ = lv_obj_create(screen);
    lv_obj_set_scrollbar_mode(low_battery_popup_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_size(low_battery_popup_, GetLayoutWidth() * 0.9, text_font->line_height * 2);
    lv_obj_align(low_battery_popup_, LV_ALIGN_BOTTOM_MID, 0, -lvgl_theme->spacing(4));
    lv_obj_set_style_bg_color(low_battery_popup_, lvgl_theme->low_battery_color(), 0);
    lv_obj_set_style_radius(low_battery_popup_, lvgl_theme->spacing(4), 0);
    low_battery_label_ = lv_label_create(low_battery_popup_);
    lv_label_set_text(low_battery_label_, Lang::Strings::BATTERY_NEED_CHARGE);
    lv_obj_set_style_text_color(low_battery_label_, lv_color_white(), 0);
    lv_obj_center(low_battery_label_);
    lv_obj_add_flag(low_battery_popup_, LV_OBJ_FLAG_HIDDEN);

    emoji_image_ = lv_img_create(screen);
    lv_obj_align(emoji_image_, LV_ALIGN_TOP_MID, 0,
                 text_font->line_height + lvgl_theme->spacing(8));

    // Display AI logo while booting
    emoji_label_ = lv_label_create(screen);
    lv_obj_center(emoji_label_);
    lv_obj_set_style_text_font(emoji_label_, large_icon_font, 0);
    lv_obj_set_style_text_color(emoji_label_, lvgl_theme->text_color(), 0);
    lv_label_set_text(emoji_label_, MATERIAL_SYMBOLS_ROBOT_2);

    // Make top_bar_ and status_bar_ clickable to toggle Quick Settings drop-down panel
    auto top_bar_cb = [](lv_event_t* e) {
        auto display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
        lv_event_code_t code = lv_event_get_code(e);
        ESP_LOGI(TAG, "TOP BAR EVENT DETECTED: code=%d", (int)code);
        if (code == LV_EVENT_CLICKED) {
            if (display) {
                ESP_LOGW(TAG,
                         "TOP_BAR_LVGL event=CLICKED task=%s core=%u quick_settings_open_before=%d",
                         pcTaskGetName(nullptr),
                         static_cast<unsigned>(xPortGetCoreID()),
                         display->IsQuickSettingsOpen());
                display->ToggleQuickSettings();
                ESP_LOGW(TAG, "TOP_BAR_LVGL done quick_settings_open_after=%d",
                         display->IsQuickSettingsOpen());
            }
        }
    };

    lv_obj_add_flag(top_bar_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(top_bar_, top_bar_cb, LV_EVENT_ALL, this);

    lv_obj_add_flag(status_bar_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(status_bar_, top_bar_cb, LV_EVENT_ALL, this);

    lv_obj_add_flag(status_label_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(status_label_, top_bar_cb, LV_EVENT_ALL, this);

    // Initialize tabs & quick settings overlay
    panel_ai_ = content_;
    SetupQuickSettingsOverlay(screen);
    lv_obj_move_foreground(top_bar_);
    lv_obj_move_foreground(status_bar_);
}
#if CONFIG_IDF_TARGET_ESP32P4
#define MAX_MESSAGES 40
#else
#define MAX_MESSAGES 20
#endif
void LcdDisplay::SetChatMessage(const char* role, const char* content) {
    if (!setup_ui_called_) {
        ESP_LOGW(TAG, "SetChatMessage('%s', '%s') called before SetupUI() - message will be lost!",
                 role, content);
    }
    DisplayLockGuard lock(this);
    if (content_ == nullptr) {
        if (setup_ui_called_) {
            ESP_LOGW(TAG,
                     "SetChatMessage('%s', '%s') failed: content_ is nullptr (SetupUI() was called "
                     "but container not created)",
                     role, content);
        }
        return;
    }

    // Check if message count exceeds limit
    uint32_t child_count = lv_obj_get_child_cnt(content_);
    if (child_count >= MAX_MESSAGES) {
        // Delete the oldest message (first child object)
        lv_obj_t* first_child = lv_obj_get_child(content_, 0);
        if (first_child != nullptr) {
            lv_obj_del(first_child);
            // Refresh child count after deletion
            child_count = lv_obj_get_child_cnt(content_);
        }
        // Scroll to the last message immediately (get last_child after deletion)
        if (child_count > 0) {
            lv_obj_t* last_child = lv_obj_get_child(content_, child_count - 1);
            if (last_child != nullptr && lv_obj_is_valid(last_child)) {
                lv_obj_scroll_to_view_recursive(last_child, LV_ANIM_OFF);
            }
        }
    }

    // Collapse system messages (if it's a system message, check if the last message is also a
    // system message)
    if (strcmp(role, "system") == 0) {
        // Refresh child count to get accurate count after potential deletion above
        child_count = lv_obj_get_child_cnt(content_);
        if (child_count > 0) {
            // Get the last message container
            lv_obj_t* last_container = lv_obj_get_child(content_, child_count - 1);
            if (last_container != nullptr && lv_obj_is_valid(last_container) &&
                lv_obj_get_child_cnt(last_container) > 0) {
                // Get the bubble inside the container
                lv_obj_t* last_bubble = lv_obj_get_child(last_container, 0);
                if (last_bubble != nullptr && lv_obj_is_valid(last_bubble)) {
                    // Check if bubble type is system message
                    void* bubble_type_ptr = lv_obj_get_user_data(last_bubble);
                    if (bubble_type_ptr != nullptr &&
                        strcmp((const char*)bubble_type_ptr, "system") == 0) {
                        // If the last message is also a system message, delete it
                        lv_obj_del(last_container);
                    }
                }
            }
        }
    } else {
        // Hide the centered AI logo
        lv_obj_add_flag(emoji_label_, LV_OBJ_FLAG_HIDDEN);
    }

    // Avoid empty message boxes
    if (strlen(content) == 0) {
        return;
    }

    auto lvgl_theme = static_cast<LvglTheme*>(current_theme_);

    // Create a message bubble
    lv_obj_t* msg_bubble = lv_obj_create(content_);
    lv_obj_set_style_radius(msg_bubble, 8, 0);
    lv_obj_set_scrollbar_mode(msg_bubble, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_border_width(msg_bubble, 0, 0);
    lv_obj_set_style_pad_all(msg_bubble, lvgl_theme->spacing(4), 0);

    // Create the message text
    lv_obj_t* msg_text = lv_label_create(msg_bubble);
    lv_label_set_text(msg_text, content);

    // Calculate bubble width constraints
    lv_coord_t max_width = GetLayoutWidth() * 85 / 100 - 16;  // 85% of screen width
    lv_coord_t min_width = 20;

    // Let LVGL calculate the natural text width first
    lv_obj_set_width(msg_text, LV_SIZE_CONTENT);
    lv_obj_update_layout(msg_text);
    lv_coord_t text_width = lv_obj_get_width(msg_text);

    // Ensure text width is not less than minimum width
    if (text_width < min_width) {
        text_width = min_width;
    }

    // Constrain to max width
    lv_coord_t bubble_width = (text_width < max_width) ? text_width : max_width;

    // Set message text width
    lv_obj_set_width(msg_text, bubble_width);
    lv_label_set_long_mode(msg_text, LV_LABEL_LONG_WRAP);

    // Set bubble width
    lv_obj_set_width(msg_bubble, bubble_width);
    lv_obj_set_height(msg_bubble, LV_SIZE_CONTENT);

    // Set alignment and style based on message role
    if (strcmp(role, "user") == 0) {
        // User messages are right-aligned with green background
        lv_obj_set_style_bg_color(msg_bubble, lvgl_theme->user_bubble_color(), 0);
        lv_obj_set_style_bg_opa(msg_bubble, LV_OPA_70, 0);
        // Set text color for contrast
        lv_obj_set_style_text_color(msg_text, lvgl_theme->text_color(), 0);

        // Set custom attribute to mark bubble type
        lv_obj_set_user_data(msg_bubble, (void*)"user");

        // Set appropriate width for content
        lv_obj_set_width(msg_bubble, LV_SIZE_CONTENT);
        lv_obj_set_height(msg_bubble, LV_SIZE_CONTENT);

        // Don't grow
        lv_obj_set_style_flex_grow(msg_bubble, 0, 0);
    } else if (strcmp(role, "assistant") == 0) {
        // Assistant messages are left-aligned with white background
        lv_obj_set_style_bg_color(msg_bubble, lvgl_theme->assistant_bubble_color(), 0);
        lv_obj_set_style_bg_opa(msg_bubble, LV_OPA_70, 0);
        // Set text color for contrast
        lv_obj_set_style_text_color(msg_text, lvgl_theme->text_color(), 0);

        // Set custom attribute to mark bubble type
        lv_obj_set_user_data(msg_bubble, (void*)"assistant");

        // Set appropriate width for content
        lv_obj_set_width(msg_bubble, LV_SIZE_CONTENT);
        lv_obj_set_height(msg_bubble, LV_SIZE_CONTENT);

        // Don't grow
        lv_obj_set_style_flex_grow(msg_bubble, 0, 0);
    } else if (strcmp(role, "system") == 0) {
        // System messages are center-aligned with light gray background
        lv_obj_set_style_bg_color(msg_bubble, lvgl_theme->system_bubble_color(), 0);
        lv_obj_set_style_bg_opa(msg_bubble, LV_OPA_70, 0);
        // Set text color for contrast
        lv_obj_set_style_text_color(msg_text, lvgl_theme->system_text_color(), 0);

        // Set custom attribute to mark bubble type
        lv_obj_set_user_data(msg_bubble, (void*)"system");

        // Set appropriate width for content
        lv_obj_set_width(msg_bubble, LV_SIZE_CONTENT);
        lv_obj_set_height(msg_bubble, LV_SIZE_CONTENT);

        // Don't grow
        lv_obj_set_style_flex_grow(msg_bubble, 0, 0);
    }

    // Create a full-width container for user messages to ensure right alignment
    if (strcmp(role, "user") == 0) {
        // Create a full-width container
        lv_obj_t* container = lv_obj_create(content_);
        lv_obj_set_width(container, GetLayoutWidth());
        lv_obj_set_height(container, LV_SIZE_CONTENT);

        // Make container transparent and borderless
        lv_obj_set_style_bg_opa(container, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(container, 0, 0);
        lv_obj_set_style_pad_all(container, 0, 0);

        // Move the message bubble into this container
        lv_obj_set_parent(msg_bubble, container);

        // Right align the bubble in the container
        lv_obj_align(msg_bubble, LV_ALIGN_RIGHT_MID, -25, 0);

        // Auto-scroll to this container
        lv_obj_scroll_to_view_recursive(container, LV_ANIM_ON);
    } else if (strcmp(role, "system") == 0) {
        // Create full-width container for system messages to ensure center alignment
        lv_obj_t* container = lv_obj_create(content_);
        lv_obj_set_width(container, GetLayoutWidth());
        lv_obj_set_height(container, LV_SIZE_CONTENT);

        lv_obj_set_style_bg_opa(container, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(container, 0, 0);
        lv_obj_set_style_pad_all(container, 0, 0);

        lv_obj_set_parent(msg_bubble, container);
        lv_obj_align(msg_bubble, LV_ALIGN_CENTER, 0, 0);
        lv_obj_scroll_to_view_recursive(container, LV_ANIM_ON);
    } else {
        // For assistant messages
        // Left align assistant messages
        lv_obj_align(msg_bubble, LV_ALIGN_LEFT_MID, 0, 0);

        // Auto-scroll to the message bubble
        lv_obj_scroll_to_view_recursive(msg_bubble, LV_ANIM_ON);
    }

    // Store reference to the latest message label
    chat_message_label_ = msg_text;
}

void LcdDisplay::SetPreviewImage(std::unique_ptr<LvglImage> image) {
    DisplayLockGuard lock(this);
    if (content_ == nullptr) {
        return;
    }

    if (image == nullptr) {
        return;
    }

    auto lvgl_theme = static_cast<LvglTheme*>(current_theme_);
    // Create a message bubble for image preview
    lv_obj_t* img_bubble = lv_obj_create(content_);
    lv_obj_set_style_radius(img_bubble, 8, 0);
    lv_obj_set_scrollbar_mode(img_bubble, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_border_width(img_bubble, 0, 0);
    lv_obj_set_style_pad_all(img_bubble, lvgl_theme->spacing(4), 0);

    // Set image bubble background color (similar to system message)
    lv_obj_set_style_bg_color(img_bubble, lvgl_theme->assistant_bubble_color(), 0);
    lv_obj_set_style_bg_opa(img_bubble, LV_OPA_70, 0);

    // Set custom attribute to mark bubble type
    lv_obj_set_user_data(img_bubble, (void*)"image");

    // Create the image object inside the bubble
    lv_obj_t* preview_image = lv_image_create(img_bubble);

    // Calculate appropriate size for the image
    lv_coord_t max_width = GetLayoutWidth() * 70 / 100;   // 70% of screen width
    lv_coord_t max_height = GetLayoutHeight() * 50 / 100;  // 50% of screen height

    // Calculate zoom factor to fit within maximum dimensions
    auto img_dsc = image->image_dsc();
    lv_coord_t img_width = img_dsc->header.w;
    lv_coord_t img_height = img_dsc->header.h;
    if (img_width == 0 || img_height == 0) {
        img_width = max_width;
        img_height = max_height;
        ESP_LOGW(TAG, "Invalid image dimensions: %ld x %ld, using default dimensions: %ld x %ld",
                 img_width, img_height, max_width, max_height);
    }

    lv_coord_t zoom_w = (max_width * 256) / img_width;
    lv_coord_t zoom_h = (max_height * 256) / img_height;
    lv_coord_t zoom = (zoom_w < zoom_h) ? zoom_w : zoom_h;

    // Ensure zoom doesn't exceed 256 (100%)
    if (zoom > 256)
        zoom = 256;

    // Set image properties
    lv_image_set_src(preview_image, img_dsc);
    lv_image_set_scale(preview_image, zoom);

    // Add event handler to clean up LvglImage when image is deleted
    // We need to transfer ownership of the unique_ptr to the event callback
    LvglImage* raw_image = image.release();  // Release ownership of smart pointer
    lv_obj_add_event_cb(
        preview_image,
        [](lv_event_t* e) {
            LvglImage* img = (LvglImage*)lv_event_get_user_data(e);
            if (img != nullptr) {
                delete img;  // Properly release memory by deleting LvglImage object
            }
        },
        LV_EVENT_DELETE, (void*)raw_image);

    // Calculate actual scaled image dimensions
    lv_coord_t scaled_width = (img_width * zoom) / 256;
    lv_coord_t scaled_height = (img_height * zoom) / 256;

    // Set bubble size to be 16 pixels larger than the image (8 pixels on each side)
    lv_obj_set_width(img_bubble, scaled_width + 16);
    lv_obj_set_height(img_bubble, scaled_height + 16);

    // Don't grow in flex layout
    lv_obj_set_style_flex_grow(img_bubble, 0, 0);

    // Center the image within the bubble
    lv_obj_center(preview_image);

    // Left align the image bubble like assistant messages
    lv_obj_align(img_bubble, LV_ALIGN_LEFT_MID, 0, 0);

    // Auto-scroll to the image bubble
    lv_obj_scroll_to_view_recursive(img_bubble, LV_ANIM_ON);
}

void LcdDisplay::ClearChatMessages() {
    DisplayLockGuard lock(this);
    if (content_ == nullptr) {
        return;
    }

    // Use lv_obj_clean to delete all children of content_ (chat message bubbles)
    lv_obj_clean(content_);

    // Reset chat_message_label_ as it has been deleted
    chat_message_label_ = nullptr;

    // Show the centered AI logo (emoji_label_) again
    if (emoji_label_ != nullptr) {
        lv_obj_remove_flag(emoji_label_, LV_OBJ_FLAG_HIDDEN);
    }

    ESP_LOGI(TAG, "Chat messages cleared");
}
#else
void LcdDisplay::SetupUI() {
    // Prevent duplicate calls - if already called, return early
    if (setup_ui_called_) {
        ESP_LOGW(TAG, "SetupUI() called multiple times, skipping duplicate call");
        return;
    }

    Display::SetupUI();  // Mark SetupUI as called
    DisplayLockGuard lock(this);
    LvglTheme* lvgl_theme = static_cast<LvglTheme*>(current_theme_);
    auto text_font = lvgl_theme->text_font()->font();
    auto icon_font = lvgl_theme->icon_font()->font();
    auto large_icon_font = lvgl_theme->large_icon_font()->font();

    auto screen = lv_screen_active();
    lv_obj_set_style_text_font(screen, text_font, 0);
    lv_obj_set_style_text_color(screen, lvgl_theme->text_color(), 0);
    lv_obj_set_style_bg_color(screen, lvgl_theme->background_color(), 0);

    /* Container - used as background */
    container_ = lv_obj_create(screen);
    lv_obj_set_size(container_, GetLayoutWidth(), GetLayoutHeight());
    lv_obj_set_style_radius(container_, 0, 0);
    lv_obj_set_style_pad_all(container_, 0, 0);
    lv_obj_set_style_border_width(container_, 0, 0);
    lv_obj_set_style_bg_color(container_, lvgl_theme->background_color(), 0);
    lv_obj_set_style_border_color(container_, lvgl_theme->border_color(), 0);

    /* Bottom layer: emoji_box_ - centered display */
    emoji_box_ = lv_obj_create(screen);
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    lv_obj_set_size(emoji_box_, 240, 240);
#else
    lv_obj_set_size(emoji_box_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
#endif
    lv_obj_set_style_bg_opa(emoji_box_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(emoji_box_, 0, 0);
    lv_obj_set_style_border_width(emoji_box_, 0, 0);
    DisableScroll(emoji_box_);
    lv_obj_align(emoji_box_, LV_ALIGN_CENTER, 0, 0);

    emoji_label_ = lv_label_create(emoji_box_);
    lv_obj_set_style_text_font(emoji_label_, large_icon_font, 0);
    lv_obj_set_style_text_color(emoji_label_, lvgl_theme->text_color(), 0);
    lv_label_set_text(emoji_label_, MATERIAL_SYMBOLS_ROBOT_2);

    emoji_image_ = lv_img_create(emoji_box_);
    lv_obj_center(emoji_image_);
    lv_obj_add_flag(emoji_image_, LV_OBJ_FLAG_HIDDEN);

#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    {
        Settings avatar_settings("display");
        avatar_neon_ = avatar_settings.GetInt("avatar", 0) == 1;
        ESP_LOGI(TAG, "AVATAR selected=%s", avatar_neon_ ? "neon" : "anime");
    }
    /* The AI face: AnimeFace (embedded PNGs) or the neon eyes; only the chosen
       one is created. The neon picture is drawn at the face box size. */
    anime_face_root_ = emoji_box_;
    anime_face_.SetNeon(avatar_neon_);
    if (anime_face_.Initialize(anime_face_root_, width_, height_, PanelWidth(240))) {
        anime_face_root_ = anime_face_.Root();
        anime_face_timer_ = lv_timer_create([](lv_timer_t* t) {
            auto* self = static_cast<LcdDisplay*>(lv_timer_get_user_data(t));
            if (self) self->UpdateAnimeFaceAnimation();
        }, 33, this);
        lv_obj_add_flag(emoji_label_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(emoji_image_, LV_OBJ_FLAG_HIDDEN);
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
        if (!avatar_neon_) {
            // The anime artwork is a fixed 240 px composition. Scale its root
            // to the 160 px face box; the transform layer covers only the face.
            lv_obj_set_style_transform_pivot_x(anime_face_root_, 120, 0);
            lv_obj_set_style_transform_pivot_y(anime_face_root_, 120, 0);
            lv_obj_set_style_transform_scale(anime_face_root_, 171, 0);
        }
#endif
    }
#endif


    /* Middle layer: preview_image_ - centered display */
    preview_image_ = lv_image_create(screen);
    lv_obj_set_size(preview_image_, GetLayoutWidth() / 2, GetLayoutHeight() / 2);
    lv_obj_align(preview_image_, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(preview_image_, LV_OBJ_FLAG_HIDDEN);

    /* Layer 1: Top bar - for status icons & Quick Settings touch trigger */
    top_bar_ = lv_obj_create(screen);
    lv_obj_set_size(top_bar_, GetLayoutWidth(), 45);
    lv_obj_set_style_radius(top_bar_, 0, 0);
    lv_obj_set_style_bg_opa(top_bar_, LV_OPA_60, 0);  // 60% opacity background
    lv_obj_set_style_bg_color(top_bar_, lvgl_theme->background_color(), 0);
    lv_obj_set_style_border_width(top_bar_, 0, 0);
    lv_obj_set_style_pad_all(top_bar_, 0, 0);
    lv_obj_set_style_pad_top(top_bar_, lvgl_theme->spacing(2), 0);
    lv_obj_set_style_pad_bottom(top_bar_, lvgl_theme->spacing(2), 0);
    lv_obj_set_style_pad_left(top_bar_, lvgl_theme->spacing(4), 0);
    lv_obj_set_style_pad_right(top_bar_, lvgl_theme->spacing(4), 0);
    lv_obj_set_flex_flow(top_bar_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top_bar_, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scrollbar_mode(top_bar_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(top_bar_, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_ELASTIC | LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_SCROLL_CHAIN_HOR | LV_OBJ_FLAG_SCROLL_CHAIN_VER));
    lv_obj_add_flag(top_bar_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_foreground(top_bar_);
    lv_obj_align(top_bar_, LV_ALIGN_TOP_MID, 0, 0);

    // Left icon
    network_label_ = lv_label_create(top_bar_);
    lv_label_set_text(network_label_, MATERIAL_SYMBOLS_WIFI);
    lv_obj_set_style_text_font(network_label_, icon_font, 0);
    lv_obj_set_style_text_color(network_label_, lvgl_theme->text_color(), 0);

    // Right icons container
    lv_obj_t* right_icons = lv_obj_create(top_bar_);
    lv_obj_set_size(right_icons, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(right_icons, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(right_icons, 0, 0);
    lv_obj_set_style_pad_all(right_icons, 0, 0);
    lv_obj_set_flex_flow(right_icons, LV_FLEX_FLOW_ROW);
    lv_obj_set_width(right_icons, 160);
    lv_obj_set_height(right_icons, 24);
    lv_obj_remove_flag(right_icons, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_ELASTIC | LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_SCROLL_CHAIN_HOR | LV_OBJ_FLAG_SCROLL_CHAIN_VER));
    lv_obj_set_scrollbar_mode(right_icons, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_align(right_icons, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    mute_label_ = lv_label_create(right_icons);
    auto initial_codec = Board::GetInstance().GetAudioCodec();
    lv_label_set_text(mute_label_, MATERIAL_SYMBOLS_VOLUME_UP);
    lv_obj_set_style_text_font(mute_label_, icon_font, 0);
    lv_obj_set_style_text_color(mute_label_, lvgl_theme->text_color(), 0);

    battery_label_ = lv_label_create(right_icons);
    lv_label_set_text(battery_label_, "");
    lv_obj_set_style_text_font(battery_label_, icon_font, 0);
    lv_obj_set_style_text_color(battery_label_, lvgl_theme->text_color(), 0);
    lv_obj_set_style_margin_left(battery_label_, lvgl_theme->spacing(2), 0);

    /* Layer 2: Status bar - for center text labels */
    status_bar_ = lv_obj_create(screen);
    lv_obj_set_size(status_bar_, GetLayoutWidth(), LV_SIZE_CONTENT);
    lv_obj_set_style_radius(status_bar_, 0, 0);
    lv_obj_set_style_bg_opa(status_bar_, LV_OPA_TRANSP, 0);  // Transparent background
    lv_obj_set_style_border_width(status_bar_, 0, 0);
    lv_obj_set_style_pad_all(status_bar_, 0, 0);
    lv_obj_set_style_pad_top(status_bar_, lvgl_theme->spacing(2), 0);
    lv_obj_set_style_pad_bottom(status_bar_, lvgl_theme->spacing(2), 0);
    lv_obj_set_scrollbar_mode(status_bar_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_layout(status_bar_, LV_LAYOUT_NONE, 0);  // Use absolute positioning
    lv_obj_align(status_bar_, LV_ALIGN_TOP_MID, 0, 0);        // Overlap with top_bar_

    notification_label_ = lv_label_create(status_bar_);
    lv_obj_set_width(notification_label_, GetLayoutWidth() * 0.75);
    lv_obj_set_style_text_align(notification_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(notification_label_, lvgl_theme->text_color(), 0);
    lv_label_set_text(notification_label_, "");
    lv_obj_align(notification_label_, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(notification_label_, LV_OBJ_FLAG_HIDDEN);

    status_label_ = lv_label_create(status_bar_);
    lv_obj_set_width(status_label_, GetLayoutWidth() * 0.75);
    lv_label_set_long_mode(status_label_, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(status_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(status_label_, lvgl_theme->text_color(), 0);
    lv_label_set_text(status_label_, Lang::Strings::INITIALIZING);
    lv_obj_align(status_label_, LV_ALIGN_CENTER, 0, 0);

#if CONFIG_USE_MULTILINE_CHAT_MESSAGE
    /* Bottom bar - auto height, grows upward with wrapped text */
    bottom_bar_ = lv_obj_create(screen);
    lv_obj_set_width(bottom_bar_, GetLayoutWidth());
    lv_obj_set_height(bottom_bar_, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(bottom_bar_, 0, 0);
    lv_obj_set_style_bg_color(bottom_bar_, lvgl_theme->background_color(), 0);
    lv_obj_set_style_bg_opa(bottom_bar_, LV_OPA_50, 0);
    lv_obj_set_style_text_color(bottom_bar_, lvgl_theme->text_color(), 0);
    lv_obj_set_style_pad_all(bottom_bar_, lvgl_theme->spacing(4), 0);
    lv_obj_set_style_border_width(bottom_bar_, 0, 0);
    lv_obj_set_scrollbar_mode(bottom_bar_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_align(bottom_bar_, LV_ALIGN_BOTTOM_MID, 0, 0);

    /* chat_message_label_ placed in bottom_bar_, multiline wrapped display */
    chat_message_label_ = lv_label_create(bottom_bar_);
    lv_label_set_text(chat_message_label_, "");
    lv_obj_set_width(chat_message_label_, GetLayoutWidth() - lvgl_theme->spacing(8));
    lv_label_set_long_mode(chat_message_label_, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(chat_message_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(chat_message_label_, lvgl_theme->text_color(), 0);
    lv_obj_align(chat_message_label_, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(bottom_bar_, LV_OBJ_FLAG_HIDDEN);  // Hide until there is content
#else
    /* Top layer: Bottom bar - fixed height at bottom */
    bottom_bar_ = lv_obj_create(screen);
    lv_obj_set_size(bottom_bar_, GetLayoutWidth(), text_font->line_height + lvgl_theme->spacing(8));
    lv_obj_set_style_radius(bottom_bar_, 0, 0);
    lv_obj_set_style_bg_color(bottom_bar_, lvgl_theme->background_color(), 0);
    lv_obj_set_style_text_color(bottom_bar_, lvgl_theme->text_color(), 0);
    lv_obj_set_style_pad_all(bottom_bar_, 0, 0);
    lv_obj_set_style_pad_left(bottom_bar_, lvgl_theme->spacing(4), 0);
    lv_obj_set_style_pad_right(bottom_bar_, lvgl_theme->spacing(4), 0);
    lv_obj_set_style_border_width(bottom_bar_, 0, 0);
    lv_obj_set_scrollbar_mode(bottom_bar_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_align(bottom_bar_, LV_ALIGN_BOTTOM_MID, 0, 0);

    /* chat_message_label_ placed in bottom_bar_, single-line horizontal scroll */
    chat_message_label_ = lv_label_create(bottom_bar_);
    lv_label_set_text(chat_message_label_, "");
    lv_obj_set_width(chat_message_label_, GetLayoutWidth() - lvgl_theme->spacing(8));
    lv_label_set_long_mode(chat_message_label_, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(chat_message_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(chat_message_label_, lvgl_theme->text_color(), 0);
    lv_obj_align(chat_message_label_, LV_ALIGN_CENTER, 0, 0);

    // Start scrolling after a delay (short text won't scroll)
    static lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_delay(&a, 1000);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_obj_set_style_anim(chat_message_label_, &a, LV_PART_MAIN);
    lv_obj_set_style_anim_duration(chat_message_label_, lv_anim_speed_clamped(60, 300, 60000),
                                   LV_PART_MAIN);
    lv_obj_add_flag(bottom_bar_, LV_OBJ_FLAG_HIDDEN);  // Hide until there is content
#endif

#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    // AnimeFace uses a compact opaque subtitle strip over the lower face.
    lv_obj_set_size(bottom_bar_, 248, 34);
    lv_obj_set_style_bg_color(bottom_bar_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(bottom_bar_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(bottom_bar_, 1, 0);
    lv_obj_set_style_border_color(bottom_bar_, lv_color_black(), 0);
    lv_obj_set_style_radius(bottom_bar_, 0, 0);
    lv_obj_set_style_pad_all(bottom_bar_, 4, 0);
    lv_obj_set_width(chat_message_label_, 238);
    lv_obj_set_height(chat_message_label_, 26);
    lv_label_set_long_mode(chat_message_label_, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(chat_message_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(chat_message_label_, lv_color_white(), 0);
    lv_obj_align(chat_message_label_, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(bottom_bar_, LV_OBJ_FLAG_HIDDEN);
#endif

    low_battery_popup_ = lv_obj_create(screen);
    lv_obj_set_scrollbar_mode(low_battery_popup_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_size(low_battery_popup_, GetLayoutWidth() * 0.9, text_font->line_height * 2);
    lv_obj_align(low_battery_popup_, LV_ALIGN_BOTTOM_MID, 0, -lvgl_theme->spacing(4));
    lv_obj_set_style_bg_color(low_battery_popup_, lvgl_theme->low_battery_color(), 0);
    lv_obj_set_style_radius(low_battery_popup_, lvgl_theme->spacing(4), 0);

    low_battery_label_ = lv_label_create(low_battery_popup_);
    lv_label_set_text(low_battery_label_, Lang::Strings::BATTERY_NEED_CHARGE);
    lv_obj_set_style_text_color(low_battery_label_, lv_color_white(), 0);
    lv_obj_center(low_battery_label_);
    lv_obj_add_flag(low_battery_popup_, LV_OBJ_FLAG_HIDDEN);

    LogUiMemory("UI_MEM_AFTER_COMMON_SHELL");
    LogUiMemory("UI_MEM_BEFORE_QUICK_SETTINGS");
    panel_ai_ = emoji_box_;
    SetupQuickSettingsOverlay(screen);
    LogUiMemory("UI_MEM_AFTER_QUICK_SETTINGS");

    // Fixed landscape shell. View selection is independent of service state.
    DisableScroll(screen);
    DisableScroll(container_);
    lv_obj_set_style_bg_color(container_, kBg, 0);
    lv_obj_add_flag(status_bar_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_size(top_bar_, GetLayoutWidth(), 34);
    lv_obj_set_style_bg_color(top_bar_, kTop, 0);
    lv_obj_set_style_bg_opa(top_bar_, LV_OPA_COVER, 0);
    DisableScroll(top_bar_);
    if (!top_volume_value_label_) {
        auto icons = lv_obj_get_parent(battery_label_);
        top_volume_value_label_ = lv_label_create(icons);
        lv_label_set_text(top_volume_value_label_, "0%");
        lv_obj_set_style_text_font(top_volume_value_label_, LV_FONT_DEFAULT, 0);
        lv_obj_set_style_text_color(top_volume_value_label_, kText, 0);
        lv_obj_set_style_margin_left(top_volume_value_label_, 3, 0);
    }
    if (!top_battery_value_label_) {
        auto icons = lv_obj_get_parent(battery_label_);
        top_battery_value_label_ = lv_label_create(icons);
        lv_label_set_text(top_battery_value_label_, "--%");
        lv_obj_set_style_text_font(top_battery_value_label_, LV_FONT_DEFAULT, 0);
        lv_obj_set_style_text_color(top_battery_value_label_, kText, 0);
        lv_obj_set_style_margin_left(top_battery_value_label_, 3, 0);
    }
    auto label = [](lv_obj_t* parent, const char* text, int x, int y, int w,
                    lv_color_t color) {
        auto obj = lv_label_create(parent);
        lv_label_set_text(obj, text);
        lv_obj_set_pos(obj, x, y);
        lv_obj_set_width(obj, w);
        lv_label_set_long_mode(obj, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(obj, LV_FONT_DEFAULT, 0);
        lv_obj_set_style_text_color(obj, color, 0);
        lv_obj_set_style_text_opa(obj, LV_OPA_COVER, 0);
        return obj;
    };
    auto panel = [](lv_obj_t* parent, int x, int y, int w, int h, lv_color_t color) {
        auto obj = MakePanel(parent, w, h);
        lv_obj_set_pos(obj, x, y);
        lv_obj_set_style_pad_all(obj, 0, 0);
        lv_obj_set_style_border_width(obj, 0, 0);
        lv_obj_set_style_bg_color(obj, color, 0);
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
        return obj;
    };
    auto button = [&](lv_obj_t* parent, const char* text, int x, int y, int w, int h,
                      bool primary = false) {
        auto obj = MakeButton(parent, text, w, h, primary ? kAccent : kCard);
        lv_obj_set_pos(obj, x, y);
        lv_obj_set_style_pad_all(obj, 0, 0);
        lv_obj_set_style_shadow_width(obj, 0, 0);
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
        auto caption = lv_obj_get_child(obj, 0);
        lv_obj_set_style_text_font(caption, LV_FONT_DEFAULT, 0);
        lv_obj_set_style_text_color(caption, primary ? kOnAccent : kText, 0);
        return obj;
    };

    lv_obj_set_flex_flow(top_bar_, LV_FLEX_FLOW_ROW);
    auto fnk_top_bar_cb = [](lv_event_t* e) {
        if (lv_event_get_code(e) == LV_EVENT_CLICKED) {
            auto* display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
            if (display) display->ToggleQuickSettings();
        }
    };
    top_time_label_ = label(top_bar_, "--:--", 200, 8, 80, kText);
    lv_obj_set_style_text_align(top_time_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_layout(top_bar_, LV_LAYOUT_NONE);
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    lv_obj_set_pos(network_label_, 12, 7);
    network_ip_label_ = lv_label_create(top_bar_);
    lv_label_set_text(network_ip_label_, "--.--.--.--");
    lv_obj_set_width(network_ip_label_, 120);
    lv_label_set_long_mode(network_ip_label_, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(network_ip_label_, LV_FONT_DEFAULT, 0);
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    lv_obj_set_style_text_font(network_ip_label_, FNK_B_SMALL_FONT, 0);
#endif
    lv_obj_set_style_text_color(network_ip_label_, kText, 0);
    lv_obj_set_pos(network_ip_label_, 40, 8);
    // The IP address is shown on the Network settings page.
    lv_obj_add_flag(network_ip_label_, LV_OBJ_FLAG_HIDDEN);
    ha_status_label_ = label(top_bar_, "", 40, 8, 28, kAccent);
    lv_obj_set_style_text_align(ha_status_label_, LV_TEXT_ALIGN_LEFT, 0);
    // Anchored to the Wi-Fi icon, well left of the centred time and date.
    lv_obj_set_width(ha_status_label_, LV_SIZE_CONTENT);
    lv_obj_update_layout(top_bar_);
    lv_obj_align_to(ha_status_label_, network_label_, LV_ALIGN_OUT_RIGHT_MID, 6, 0);
#endif
    // Time and date centred between the Wi-Fi icon (ends ~32) and the
    // volume icon (starts at 318).
    // Both are sized to their text and placed by LayoutTopClock(), so the
    // gap stays the same on both panels (fixed widths clipped the minutes or
    // joined the two on FNK0104B).
    lv_obj_set_pos(top_time_label_, 112, 7);
    lv_obj_set_width(top_time_label_, LV_SIZE_CONTENT);
    lv_obj_set_style_text_align(top_time_label_, LV_TEXT_ALIGN_LEFT, 0);
    top_date_label_ = label(top_bar_, "", 162, 7, 92, kText);
    lv_obj_set_width(top_date_label_, LV_SIZE_CONTENT);
    auto top_status_group = lv_obj_get_parent(battery_label_);
    lv_obj_set_size(top_status_group, 160, 34);
    lv_obj_set_style_pad_all(top_status_group, 0, 0);
    lv_obj_set_layout(top_status_group, LV_LAYOUT_NONE);
    lv_obj_set_pos(top_status_group, 318, 5);
    lv_obj_set_style_pad_all(top_status_group, 0, 0);
    lv_obj_remove_flag(top_status_group, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_ELASTIC | LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_SCROLL_CHAIN_HOR | LV_OBJ_FLAG_SCROLL_CHAIN_VER));
    lv_obj_set_scrollbar_mode(top_status_group, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_min_width(mute_label_, 24, 0);
    lv_obj_set_style_min_width(top_volume_value_label_, 32, 0);
    lv_obj_set_style_min_width(battery_label_, 24, 0);
    lv_obj_set_style_min_width(top_battery_value_label_, 32, 0);
    lv_obj_set_style_text_align(mute_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_align(battery_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_align(top_volume_value_label_, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_style_text_align(top_battery_value_label_, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_pos(mute_label_, 0, 0);
    lv_obj_set_pos(top_volume_value_label_, 28, 0);
    lv_obj_set_pos(battery_label_, 78, 0);
    lv_obj_set_pos(top_battery_value_label_, 106, 0);
    lv_obj_set_style_margin_left(top_volume_value_label_, 0, 0);
    lv_obj_set_style_margin_left(battery_label_, 20, 0);
    lv_obj_set_style_margin_left(top_battery_value_label_, 10, 0);
    // A tap on the speaker icon or the volume value (318..378) opens the
    // volume popup; the rest of the status bar does nothing.
    volume_hit_ = lv_obj_create(top_bar_);
    lv_obj_set_pos(volume_hit_, 306, 0);
    lv_obj_set_size(volume_hit_, 84, 34);
    lv_obj_set_style_bg_opa(volume_hit_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(volume_hit_, 0, 0);
    lv_obj_set_style_pad_all(volume_hit_, 0, 0);
    lv_obj_set_style_radius(volume_hit_, 0, 0);
    DisableScroll(volume_hit_);
    lv_obj_add_flag(volume_hit_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(volume_hit_, fnk_top_bar_cb, LV_EVENT_ALL, this);
    auto nav = panel(screen, 0, 38, 64, 276, kNav);
    LogUiMemory("UI_MEM_AFTER_COMMON_SHELL");
    const char* names[] = {"AI", "", "", ""};
    constexpr int nav_button_height = 56;
    constexpr int nav_button_spacing = 4;
    // Without the GEN tab the other three share the same column height
    // (4..240): 76 px each instead of 56.
    gen_tab_enabled_ = Settings("display").GetBool("gen_tab", false);
    const int nav_count = gen_tab_enabled_ ? 4 : 3;
    const int nav_height = (4 * nav_button_height + 3 * nav_button_spacing - (nav_count - 1) * nav_button_spacing) / nav_count;
    for (int i = 0; i < nav_count; ++i) {
        auto obj = button(nav, names[i], 4, 4 + i * (nav_height + nav_button_spacing), 56, nav_height);
        nav_buttons_[i] = obj;
        // Code-native icons avoid depending on missing font glyphs.
        // Radio and music icons are centred in the button (drawn for 56x56).
        const int icon_dx = i == 2 ? 5 : 0;
        const int icon_dy = ((i == 1 || i == 2) ? 9 : 0) + (nav_height - nav_button_height) / 2;
        // Drawn icons start grey; UpdateServiceIndicators() turns them green
        // while their source plays.
        auto stroke = [&](int x, int y, int w, int h, int radius = 0) {
            auto part = panel(obj, x + icon_dx, y + icon_dy, w, h, kMuted);
            lv_obj_set_style_radius(part, radius, 0);
            lv_obj_remove_flag(part, LV_OBJ_FLAG_CLICKABLE);
            if (i == 1 || i == 2) nav_icon_parts_[i - 1].push_back(part);
        };
        if (i == 2) { // Double musical note.
            stroke(17, 7, 3, 19);
            stroke(33, 7, 3, 19);
            stroke(17, 7, 19, 4);
            stroke(10, 23, 10, 7, 4);
            stroke(26, 23, 10, 7, 4);
        } else if (i == 1) { // Radio receiver and aerial.
            auto receiver = panel(obj, 12, 14 + icon_dy, 32, 19, kCard);
            lv_obj_set_style_border_width(receiver, 2, 0);
            lv_obj_set_style_border_color(receiver, kMuted, 0);
            lv_obj_set_style_radius(receiver, 4, 0);
            lv_obj_remove_flag(receiver, LV_OBJ_FLAG_CLICKABLE);
            nav_radio_receiver_ = receiver;
            stroke(17, 5, 3, 9);
            stroke(17, 19, 8, 9, 4);
            stroke(29, 19, 10, 2);
            stroke(29, 25, 10, 2);
        }

        lv_obj_align(lv_obj_get_child(obj, 0), LV_ALIGN_CENTER, 0, 0);
        auto make_icon = [&](const lv_image_dsc_t* source) {
            auto image = lv_image_create(obj);
            lv_image_set_src(image, source);
            lv_obj_set_style_image_recolor(image, kMuted, 0);
            lv_obj_set_style_image_recolor_opa(image, LV_OPA_COVER, 0);
            lv_obj_align(image, LV_ALIGN_CENTER, 0, 0);
            lv_obj_remove_flag(image, LV_OBJ_FLAG_CLICKABLE);
            return image;
        };
        if (i == 0) {
            // "AI" when idle; the ear / voice icon replaces it while listening
            // or speaking.
            nav_ai_icon_ = make_icon(&kNavIcon_robot_2);
            lv_obj_set_style_image_recolor(nav_ai_icon_, kText, 0);
            lv_obj_add_flag(lv_obj_get_child(obj, 0), LV_OBJ_FLAG_HIDDEN);
        } else if (i == 3) {
            nav_gen_icon_ = make_icon(&kNavIcon_audio_file);
        }
        lv_obj_set_user_data(obj, reinterpret_cast<void*>(static_cast<intptr_t>(i)));
        lv_obj_add_event_cb(obj, [](lv_event_t* e) {
            auto self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
            auto target = static_cast<lv_obj_t*>(lv_event_get_target(e));
            int index = static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(target)));
            self->SwitchTab(index == 0 ? 0 : index == 1 ? 2 : index == 2 ? 1 : 3);
        }, LV_EVENT_CLICKED, this);
        lv_obj_set_style_border_width(obj, 1, 0);
        lv_obj_set_style_border_color(obj, i == 0 ? kAccent : kBorder, 0);
    }
    // Settings entry in the former firmware-version slot, below the four
    // navigation buttons (which end at y=240).
    settings_button_ = button(nav, MATERIAL_SYMBOLS_SETTINGS, 4, 244, 56, 28);
    lv_obj_set_style_text_font(lv_obj_get_child(settings_button_, 0), &BUILTIN_ICON_FONT, 0);
    lv_obj_set_style_border_width(settings_button_, 1, 0);
    lv_obj_set_style_border_color(settings_button_, ui_theme::Active().edge, 0);
    lv_obj_set_style_bg_color(settings_button_, ui_theme::Active().inset, 0);
    lv_obj_add_event_cb(settings_button_, [](lv_event_t* e) {
        auto self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
        if (self) self->ShowSettings(true);
    }, LV_EVENT_CLICKED, this);

    // Settings menu: covers the navigation column and the page area; the top
    // status bar stays visible above it.
    settings_root_ = panel(screen, 0, 38, 480, 276, kBg);
    auto settings_nav = panel(settings_root_, 0, 0, 64, 276, kNav);
    static const char* const kSettingsIcons[4] = {MATERIAL_SYMBOLS_WIFI, MATERIAL_SYMBOLS_BRIGHTNESS_6,
                                                  MATERIAL_SYMBOLS_VOLUME_UP, MATERIAL_SYMBOLS_MEMORY};
    for (int i = 0; i < 4; ++i) {
        auto obj = button(settings_nav, kSettingsIcons[i], 4,
                          4 + i * (nav_button_height + nav_button_spacing), 56, nav_button_height);
        auto icon = lv_obj_get_child(obj, 0);
        lv_obj_set_style_text_font(icon, &BUILTIN_ICON_FONT, 0);
        lv_obj_set_style_border_width(obj, 1, 0);
        lv_obj_center(icon);
        lv_obj_set_user_data(obj, reinterpret_cast<void*>(static_cast<intptr_t>(i)));
        lv_obj_add_event_cb(obj, [](lv_event_t* e) {
            auto self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
            auto target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
            if (self) self->SelectSettingsSection(static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(target))));
        }, LV_EVENT_CLICKED, this);
        settings_section_buttons_[i] = obj;
    }
    auto settings_back = button(settings_nav, MATERIAL_SYMBOLS_ARROW_BACK, 4, 244, 56, 28);
    lv_obj_set_style_text_font(lv_obj_get_child(settings_back, 0), &BUILTIN_ICON_FONT, 0);
    lv_obj_set_style_border_width(settings_back, 1, 0);
    lv_obj_set_style_border_color(settings_back, ui_theme::Active().edge, 0);
    lv_obj_set_style_bg_color(settings_back, ui_theme::Active().inset, 0);
    lv_obj_add_event_cb(settings_back, [](lv_event_t* e) {
        auto self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
        if (self) self->ShowSettings(false);
    }, LV_EVENT_CLICKED, this);

    // ---- Page frame: section header (accent bar, title, hint) and a page
    // area holding rounded cards. All coordinates are in the S 480x320 canvas.
    auto settings_content = panel(settings_root_, 66, 0, 408, 276, kPanel);
    auto title_bar = panel(settings_content, 12, 14, 4, 24, kAccent);
    lv_obj_set_style_radius(title_bar, 2, 0);
    settings_title_label_ = label(settings_content, "", 26, 16, 370, kAccent);
    lv_obj_set_style_text_font(settings_title_label_, &font_noto_sans_radio_16_4, 0);
    auto divider = panel(settings_content, 12, 50, 384, 1, kBorder);
    (void)divider;
    for (int i = 0; i < 4; ++i) {
        settings_pages_[i] = panel(settings_content, 0, 56, 408, 220, kPanel);
        lv_obj_add_flag(settings_pages_[i], LV_OBJ_FLAG_HIDDEN);
        // A thin accent scrollbar, shown whenever the page is longer than the screen.
        lv_obj_set_style_width(settings_pages_[i], 4, LV_PART_SCROLLBAR);
        lv_obj_set_style_radius(settings_pages_[i], 2, LV_PART_SCROLLBAR);
        lv_obj_set_style_bg_color(settings_pages_[i], kAccent, LV_PART_SCROLLBAR);
        lv_obj_set_style_bg_opa(settings_pages_[i], LV_OPA_70, LV_PART_SCROLLBAR);
    }

    auto big = [](lv_obj_t* obj) { lv_obj_set_style_text_font(obj, &font_noto_sans_radio_16_4, 0); };
    // Cards: a rounded group with its name in the top-left corner.
    auto card = [&](lv_obj_t* page, int y, int h, const char* name) {
        auto obj = panel(page, 10, y, 388, h, kCard);
        lv_obj_set_style_radius(obj, 10, 0);
        lv_obj_set_style_border_width(obj, 0, 0);
        auto title = label(obj, name, 12, 8, 220, kText);
        big(title);
        return obj;
    };
    // Moves a control built by SetupQuickSettingsOverlay() into a card.
    auto place = [](lv_obj_t* obj, lv_obj_t* parent, lv_align_t align, int x, int y) {
        if (!obj) return;
        lv_obj_set_parent(obj, parent);
        lv_obj_align(obj, align, x, y);
    };
    auto style_control = [](lv_obj_t* obj, int w, int h) {
        if (!obj) return;
        lv_obj_set_size(obj, w, h);
        lv_obj_set_style_radius(obj, 8, 0);
        lv_obj_set_style_shadow_width(obj, 0, 0);
    };
    // "Name ......... value" line inside a card.
    auto info_row = [&](lv_obj_t* parent, int y, const char* name) {
        auto key = label(parent, name, 12, y, 100, kMuted);
        big(key);
        auto value = label(parent, "--", 112, y, 264, kText);
        big(value);
        return value;
    };

    // ---- Network.
    {
        auto wifi = card(settings_pages_[0], 0, 106, "Wi-Fi");
        settings_wifi_status_label_ = label(wifi, "", 150, 8, 226, kMuted);
        big(settings_wifi_status_label_);
        lv_obj_set_style_text_align(settings_wifi_status_label_, LV_TEXT_ALIGN_RIGHT, 0);
        settings_wifi_ssid_label_ = info_row(wifi, 34, Lang::Strings::UI_NETWORK);
        settings_wifi_signal_label_ = info_row(wifi, 58, Lang::Strings::UI_SIGNAL);
        lv_obj_set_width(settings_wifi_signal_label_, 200);
        settings_wifi_ip_label_ = info_row(wifi, 82, Lang::Strings::UI_IP_ADDRESS);
        for (int i = 0; i < 4; ++i) {
            // Signal bars, filled by UpdateSettingsInfo().
            const int h = 6 + i * 4;
            settings_signal_bars_[i] = panel(wifi, 330 + i * 10, 76 - h, 6, h, kBorder);
            lv_obj_set_style_radius(settings_signal_bars_[i], 1, 0);
        }
        auto ha = card(settings_pages_[0], 112, 46, "Home Assistant");
        lv_obj_align(lv_obj_get_child(ha, 0), LV_ALIGN_LEFT_MID, 12, 0);
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
        style_control(ha_settings_button_, 124, 34);
        place(ha_settings_button_, ha, LV_ALIGN_RIGHT_MID, -12, 0);
        if (ha_settings_button_) big(lv_obj_get_child(ha_settings_button_, 0));

        // Weather source, chosen by hand; the line below credits the source
        // of the data on screen (CC BY 4.0 of both services).
        auto weather = card(settings_pages_[0], 164, 56, Lang::Strings::UI_WEATHER);
        static const char* const kWeatherSources[2] = {"Open-Meteo", "MET Norway"};
        for (int i = 0; i < 2; ++i) {
            auto choice = button(weather, kWeatherSources[i], 0, 0, 110, 28);
            lv_obj_align(choice, LV_ALIGN_TOP_RIGHT, i == 0 ? -130 : -12, 5);
            lv_obj_set_style_radius(choice, 8, 0);
            big(lv_obj_get_child(choice, 0));
            lv_obj_add_event_cb(choice, [](lv_event_t* e) {
                auto self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
                auto target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
                if (!self) return;
                WeatherService::GetInstance().SelectProvider(target == self->settings_weather_buttons_[1] ? 1 : 0);
                self->UpdateSettingsInfo();
            }, LV_EVENT_CLICKED, this);
            settings_weather_buttons_[i] = choice;
        }
        settings_weather_credit_ = label(weather, "", 12, 34, 364, kMuted);
        lv_obj_set_style_text_font(settings_weather_credit_, &font_noto_sans_radio_14_4, 0);
#endif
    }

    // ---- Screen.
    {
        auto bright = card(settings_pages_[1], 0, 64, Lang::Strings::UI_BRIGHTNESS);
        style_control(brightness_val_label_, 60, 20);
        place(brightness_val_label_, bright, LV_ALIGN_TOP_RIGHT, -12, 8);
        if (brightness_val_label_) lv_obj_set_style_text_align(brightness_val_label_, LV_TEXT_ALIGN_RIGHT, 0);
        if (brightness_slider_) lv_obj_set_size(brightness_slider_, 356, 12);
        place(brightness_slider_, bright, LV_ALIGN_TOP_LEFT, 16, 42);

        auto dim = card(settings_pages_[1], 72, 92, Lang::Strings::UI_SCREENSAVER);
        lv_obj_t* timeout_prev = nullptr;
        lv_obj_t* timeout_next = nullptr;
        if (qs_auto_row_) {
            // Creation order in SetupQuickSettingsOverlay(): toggle, timeout
            // label, previous, next, "0%".
            timeout_prev = lv_obj_get_child(qs_auto_row_, 2);
            timeout_next = lv_obj_get_child(qs_auto_row_, 3);
        }
        style_control(auto_brightness_button_, 72, 30);
        place(auto_brightness_button_, dim, LV_ALIGN_TOP_RIGHT, -12, 8);
        auto after = label(dim, Lang::Strings::UI_AFTER, 12, 58, 60, kMuted);
        big(after);
        style_control(timeout_prev, 34, 32);
        place(timeout_prev, dim, LV_ALIGN_TOP_LEFT, 64, 52);
        style_control(auto_brightness_timeout_label_, 70, 20);
        place(auto_brightness_timeout_label_, dim, LV_ALIGN_TOP_LEFT, 100, 58);
        style_control(timeout_next, 34, 32);
        place(timeout_next, dim, LV_ALIGN_TOP_LEFT, 172, 52);
        style_control(auto_brightness_zero_button_, 150, 32);
        place(auto_brightness_zero_button_, dim, LV_ALIGN_TOP_RIGHT, -12, 52);
        if (auto_brightness_zero_button_) {
            auto zero_caption = lv_obj_get_child(auto_brightness_zero_button_, 0);
            lv_label_set_text(zero_caption, Lang::Strings::UI_SCREEN_OFF);
            big(zero_caption);
        }

#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
        auto avatar = card(settings_pages_[1], 172, 48, Lang::Strings::UI_AVATAR);
        lv_obj_align(lv_obj_get_child(avatar, 0), LV_ALIGN_LEFT_MID, 12, 0);
        static const char* const kAvatarNames[2] = {Lang::Strings::UI_AVATAR_ANIME, Lang::Strings::UI_AVATAR_NEON};
        for (int i = 0; i < 2; ++i) {
            auto choice = button(avatar, kAvatarNames[i], 0, 0, 96, 34);
            lv_obj_align(choice, LV_ALIGN_RIGHT_MID, i == 0 ? -116 : -12, 0);
            lv_obj_set_style_radius(choice, 8, 0);
            big(lv_obj_get_child(choice, 0));
            const bool selected = (i == 1) == avatar_neon_;
            lv_obj_set_style_bg_color(choice, selected ? kAccent : kCardHi, 0);
            lv_obj_set_style_text_color(lv_obj_get_child(choice, 0), selected ? kOnAccent : kText, 0);
            lv_obj_set_user_data(choice, reinterpret_cast<void*>(static_cast<intptr_t>(i)));
            lv_obj_add_event_cb(choice, [](lv_event_t* e) {
                auto self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
                auto target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
                const int index = static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(target)));
                if (self) self->SelectAvatar(index == 1);
            }, LV_EVENT_CLICKED, this);
            avatar_buttons_[i] = choice;
        }

        // Generated music on / off: the GEN tab and the Music Bridge voice
        // commands (a restart applies it). The page scrolls for it.
        lv_obj_add_flag(settings_pages_[1], LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(settings_pages_[1], LV_DIR_VER);
        lv_obj_set_scrollbar_mode(settings_pages_[1], LV_SCROLLBAR_MODE_AUTO);
        auto gen = card(settings_pages_[1], 228, 48, Lang::Strings::UI_MUSIC_GENERATION);
        lv_obj_align(lv_obj_get_child(gen, 0), LV_ALIGN_LEFT_MID, 12, 0);
        settings_gen_button_ = lv_btn_create(gen);
        style_control(settings_gen_button_, 72, 30);
        lv_obj_set_style_border_width(settings_gen_button_, 0, 0);
        lv_obj_align(settings_gen_button_, LV_ALIGN_RIGHT_MID, -12, 0);
        auto gen_caption = lv_label_create(settings_gen_button_);
        lv_obj_set_style_text_font(gen_caption, &font_noto_sans_radio_16_4, 0);
        lv_label_set_text(gen_caption, gen_tab_enabled_ ? Lang::Strings::UI_ON : Lang::Strings::UI_OFF);
        lv_obj_set_style_text_color(gen_caption, gen_tab_enabled_ ? kOnAccent : kText, 0);
        lv_obj_set_style_bg_color(settings_gen_button_, gen_tab_enabled_ ? kAccent : kCardHi, 0);
        lv_obj_center(gen_caption);
        lv_obj_add_event_cb(settings_gen_button_, [](lv_event_t* e) {
            auto self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
            if (!self) return;
            self->ShowRestartDialog(self->gen_tab_enabled_
                                        ? Lang::Strings::UI_GEN_OFF_CONFIRM
                                        : Lang::Strings::UI_GEN_ON_CONFIRM,
                                    &LcdDisplay::ApplyGenTab, nullptr);
        }, LV_EVENT_CLICKED, this);

        // Colour theme: a restart applies it.
        auto themes = card(settings_pages_[1], 284, 118, Lang::Strings::UI_THEME);
        for (int i = 0; i < ui_theme::kCount; ++i) {
            auto choice = button(themes, ui_theme::kThemes[i].name, 0, 0, 176, 34);
            lv_obj_align(choice, LV_ALIGN_TOP_LEFT, 12 + (i % 2) * 188, 36 + (i / 2) * 40);
            lv_obj_set_style_radius(choice, 8, 0);
            big(lv_obj_get_child(choice, 0));
            const bool selected = i == ui_theme::ActiveIndex();
            lv_obj_set_style_bg_color(choice, selected ? kAccent : kCardHi, 0);
            lv_obj_set_style_text_color(lv_obj_get_child(choice, 0), selected ? kOnAccent : kText, 0);
            lv_obj_set_user_data(choice, reinterpret_cast<void*>(static_cast<intptr_t>(i)));
            lv_obj_add_event_cb(choice, [](lv_event_t* e) {
                auto self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
                auto target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
                const int index = static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(target)));
                if (self) self->SelectTheme(index);
            }, LV_EVENT_CLICKED, this);
        }
#endif
    }

    // ---- Sound.
    {
        auto volume = card(settings_pages_[2], 0, 56, Lang::Strings::UI_VOLUME);
        settings_volume_slider_ = lv_slider_create(volume);
        lv_obj_set_size(settings_volume_slider_, 356, 12);
        lv_obj_set_pos(settings_volume_slider_, 16, 38);
        lv_slider_set_range(settings_volume_slider_, 0, 100);
        auto codec = Board::GetInstance().GetAudioCodec();
        lv_slider_set_value(settings_volume_slider_, codec ? codec->output_volume() : 0, LV_ANIM_OFF);
        lv_obj_set_style_bg_color(settings_volume_slider_, ui_theme::Active().track, LV_PART_MAIN);
        lv_obj_set_style_bg_color(settings_volume_slider_, ui_theme::Active().accent2, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(settings_volume_slider_, ui_theme::Active().knob, LV_PART_KNOB);
        settings_volume_label_ = label(volume, "", 316, 8, 60, kText);
        big(settings_volume_label_);
        lv_obj_set_style_text_align(settings_volume_label_, LV_TEXT_ALIGN_RIGHT, 0);
        lv_label_set_text_fmt(settings_volume_label_, "%d%%", codec ? codec->output_volume() : 0);
        lv_obj_add_event_cb(settings_volume_slider_, [](lv_event_t* e) {
            auto self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
            const int value = lv_slider_get_value(static_cast<lv_obj_t*>(lv_event_get_target(e)));
            auto c = Board::GetInstance().GetAudioCodec();
            if (c) c->SetOutputVolume(value);
            if (self && self->settings_volume_label_)
                lv_label_set_text_fmt(self->settings_volume_label_, "%d%%", value);
        }, LV_EVENT_VALUE_CHANGED, this);
        lv_obj_add_event_cb(settings_volume_slider_, [](lv_event_t*) {
            auto c = Board::GetInstance().GetAudioCodec();
            if (c) c->PersistOutputVolume();
        }, LV_EVENT_RELEASED, nullptr);

        // Microphone activity: raw input level, refreshed by UpdateSettingsInfo().
        auto mic = card(settings_pages_[2], 62, 56, Lang::Strings::UI_MICROPHONE);
        settings_mic_label_ = label(mic, "--", 236, 8, 140, kMuted);
        big(settings_mic_label_);
        lv_obj_set_style_text_align(settings_mic_label_, LV_TEXT_ALIGN_RIGHT, 0);
        settings_mic_bar_ = lv_bar_create(mic);
        lv_obj_set_size(settings_mic_bar_, 356, 12);
        lv_obj_set_pos(settings_mic_bar_, 16, 38);
        lv_bar_set_range(settings_mic_bar_, 0, 100);
        lv_bar_set_value(settings_mic_bar_, 0, LV_ANIM_OFF);
        lv_obj_set_style_bg_color(settings_mic_bar_, ui_theme::Active().track, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(settings_mic_bar_, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_color(settings_mic_bar_, kAccent, LV_PART_INDICATOR);
        lv_obj_set_style_radius(settings_mic_bar_, 6, LV_PART_MAIN);
        lv_obj_set_style_radius(settings_mic_bar_, 6, LV_PART_INDICATOR);

#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
        // Play at start: restore the station or track that played before a
        // power cycle (MediaResume).
        // One card, two rows: play at start, wake word.
        auto autoplay = card(settings_pages_[2], 124, 92, Lang::Strings::UI_PLAY_AT_START);
        settings_autoplay_button_ = lv_btn_create(autoplay);
        style_control(settings_autoplay_button_, 72, 30);
        lv_obj_set_style_border_width(settings_autoplay_button_, 0, 0);
        lv_obj_align(settings_autoplay_button_, LV_ALIGN_TOP_RIGHT, -12, 6);
        auto autoplay_caption = lv_label_create(settings_autoplay_button_);
        lv_obj_set_style_text_font(autoplay_caption, &font_noto_sans_radio_16_4, 0);
        lv_obj_center(autoplay_caption);
        auto show_autoplay = [](lv_obj_t* button) {
            const bool on = MediaResume::GetInstance().IsEnabled();
            lv_obj_set_style_bg_color(button, on ? kAccent : kCardHi, 0);
            auto caption = lv_obj_get_child(button, 0);
            lv_label_set_text(caption, on ? Lang::Strings::UI_ON : Lang::Strings::UI_OFF);
            lv_obj_set_style_text_color(caption, on ? kOnAccent : kText, 0);
        };
        show_autoplay(settings_autoplay_button_);
        lv_obj_add_event_cb(settings_autoplay_button_, [](lv_event_t* e) {
            auto button = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
            MediaResume::GetInstance().SetEnabled(!MediaResume::GetInstance().IsEnabled());
            const bool on = MediaResume::GetInstance().IsEnabled();
            lv_obj_set_style_bg_color(button, on ? kAccent : kCardHi, 0);
            auto caption = lv_obj_get_child(button, 0);
            lv_label_set_text(caption, on ? Lang::Strings::UI_ON : Lang::Strings::UI_OFF);
            lv_obj_set_style_text_color(caption, on ? kOnAccent : kText, 0);
        }, LV_EVENT_CLICKED, nullptr);

        // Wake word: a restart applies it; the list is filled on opening the page.
        auto wake_title = label(autoplay, Lang::Strings::UI_WAKE_WORD, 12, 56, 200, kText);
        big(wake_title);
        settings_wake_dropdown_ = lv_dropdown_create(autoplay);
        lv_obj_set_size(settings_wake_dropdown_, 150, 32);
        lv_obj_align(settings_wake_dropdown_, LV_ALIGN_TOP_RIGHT, -12, 50);
        lv_obj_set_style_bg_color(settings_wake_dropdown_, kCardHi, 0);
        lv_obj_set_style_border_width(settings_wake_dropdown_, 0, 0);
        lv_obj_set_style_radius(settings_wake_dropdown_, 8, 0);
        lv_obj_set_style_text_color(settings_wake_dropdown_, kText, 0);
        lv_obj_set_style_text_font(settings_wake_dropdown_, &font_noto_sans_radio_16_4, 0);
        lv_obj_set_style_pad_ver(settings_wake_dropdown_, 4, 0);
        lv_dropdown_set_dir(settings_wake_dropdown_, LV_DIR_TOP);  // the last row: the list opens upwards
        lv_dropdown_set_symbol(settings_wake_dropdown_, nullptr);
        if (lv_obj_t* list = lv_dropdown_get_list(settings_wake_dropdown_)) {
            lv_obj_set_style_bg_color(list, kCard, 0);
            lv_obj_set_style_border_color(list, kAccent, 0);
            lv_obj_set_style_text_color(list, kText, 0);
            lv_obj_set_style_text_font(list, &font_noto_sans_radio_16_4, 0);
            lv_obj_set_style_bg_color(list, kAccent, static_cast<lv_style_selector_t>(LV_PART_SELECTED) | LV_STATE_CHECKED);
        }
        lv_obj_add_event_cb(settings_wake_dropdown_, [](lv_event_t* e) {
            auto self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
            if (!self) return;
            const int option = static_cast<int>(lv_dropdown_get_selected(self->settings_wake_dropdown_));
            if (option < 0 || option >= self->settings_wake_option_count_) return;
            const int index = self->settings_wake_options_[option];
            if (index == wake_choice::ActiveIndex()) return;
            self->wake_pending_index_ = index;
            char text[160];
            snprintf(text, sizeof(text),
                     Lang::Strings::UI_WAKE_WORD_CONFIRM,
                     wake_choice::kNames[index]);
            self->ShowRestartDialog(text, &LcdDisplay::ApplyWakeWord, &LcdDisplay::CancelWakeWord);
        }, LV_EVENT_VALUE_CHANGED, this);
        RefreshWakeWordChoice();

        // Speaker amplifier: built-in or external (a restart applies it).
        lv_obj_add_flag(settings_pages_[2], LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(settings_pages_[2], LV_DIR_VER);
        lv_obj_set_scrollbar_mode(settings_pages_[2], LV_SCROLLBAR_MODE_AUTO);
        auto amp = card(settings_pages_[2], 224, 48, Lang::Strings::UI_AMPLIFIER);
        lv_obj_align(lv_obj_get_child(amp, 0), LV_ALIGN_LEFT_MID, 12, 0);
        static const char* const kAmpNames[2] = {Lang::Strings::UI_AMP_INTERNAL, Lang::Strings::UI_AMP_EXTERNAL};
        for (int i = 0; i < 2; ++i) {
            auto choice = button(amp, kAmpNames[i], 0, 0, 110, 34);
            lv_obj_align(choice, LV_ALIGN_RIGHT_MID, i == 0 ? -130 : -12, 0);
            lv_obj_set_style_radius(choice, 8, 0);
            big(lv_obj_get_child(choice, 0));
            const bool selected = (i == 1) == FnkExternalAmpSelected();
            lv_obj_set_style_bg_color(choice, selected ? kAccent : kCardHi, 0);
            lv_obj_set_style_text_color(lv_obj_get_child(choice, 0), selected ? kOnAccent : kText, 0);
            lv_obj_set_user_data(choice, reinterpret_cast<void*>(static_cast<intptr_t>(i)));
            lv_obj_add_event_cb(choice, [](lv_event_t* e) {
                auto self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
                auto target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
                const int index = static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(target)));
                if (self) self->SelectAmplifier(index == 1);
            }, LV_EVENT_CLICKED, this);
            settings_amp_buttons_[i] = choice;
        }

        // Microphone: built-in or external I2S (a restart applies it).
        auto mic_input = card(settings_pages_[2], 276, 48, Lang::Strings::UI_MIC_INPUT);
        lv_obj_align(lv_obj_get_child(mic_input, 0), LV_ALIGN_LEFT_MID, 12, 0);
        for (int i = 0; i < 2; ++i) {
            auto choice = button(mic_input, kAmpNames[i], 0, 0, 110, 34);
            lv_obj_align(choice, LV_ALIGN_RIGHT_MID, i == 0 ? -130 : -12, 0);
            lv_obj_set_style_radius(choice, 8, 0);
            big(lv_obj_get_child(choice, 0));
            const bool selected = (i == 1) == FnkExternalMicSelected();
            lv_obj_set_style_bg_color(choice, selected ? kAccent : kCardHi, 0);
            lv_obj_set_style_text_color(lv_obj_get_child(choice, 0), selected ? kOnAccent : kText, 0);
            lv_obj_set_user_data(choice, reinterpret_cast<void*>(static_cast<intptr_t>(i)));
            lv_obj_add_event_cb(choice, [](lv_event_t* e) {
                auto self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
                auto target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
                const int index = static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(target)));
                if (self) self->SelectMicInput(index == 1);
            }, LV_EVENT_CLICKED, this);
            settings_mic_input_buttons_[i] = choice;
        }

        // Gain of the microphone in use: - / + in 3 dB steps, applied at once.
        auto mic_gain = card(settings_pages_[2], 328, 48, Lang::Strings::UI_MIC_GAIN);
        lv_obj_align(lv_obj_get_child(mic_gain, 0), LV_ALIGN_LEFT_MID, 12, 0);
        auto gain_minus = button(mic_gain, "-", 0, 0, 44, 34);
        lv_obj_align(gain_minus, LV_ALIGN_RIGHT_MID, -140, 0);
        auto gain_plus = button(mic_gain, "+", 0, 0, 44, 34);
        lv_obj_align(gain_plus, LV_ALIGN_RIGHT_MID, -12, 0);
        for (auto step : {gain_minus, gain_plus}) {
            lv_obj_set_style_radius(step, 8, 0);
            lv_obj_set_style_bg_color(step, kCardHi, 0);
            big(lv_obj_get_child(step, 0));
        }
        settings_mic_gain_label_ = label(mic_gain, "", 0, 0, 80, kText);
        big(settings_mic_gain_label_);
        lv_obj_set_style_text_align(settings_mic_gain_label_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(settings_mic_gain_label_, LV_ALIGN_RIGHT_MID, -58, 0);
        lv_label_set_text_fmt(settings_mic_gain_label_, Lang::Strings::UI_DB_FORMAT, FnkMicGainDb());
        lv_obj_add_event_cb(gain_minus, [](lv_event_t* e) {
            auto self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
            if (self) self->StepMicGain(-1);
        }, LV_EVENT_CLICKED, this);
        lv_obj_add_event_cb(gain_plus, [](lv_event_t* e) {
            auto self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
            if (self) self->StepMicGain(1);
        }, LV_EVENT_CLICKED, this);
#endif
    }

    // ---- System.
    {
        // Card name is the board; two info rows below it.
        // "ES3C40P · built-in amplifier": the board and the amplifier in use.
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
        static constexpr const char* kBoardModel = "ES3C28P";
#else
        static constexpr const char* kBoardModel = "ES3C40P";
#endif
        char device_title[64];
        snprintf(device_title, sizeof(device_title), "%s · %s", kBoardModel,
                 FnkExternalAmpSelected() ? Lang::Strings::UI_AMP_EXTERNAL_FULL : Lang::Strings::UI_AMP_INTERNAL_FULL);
        auto device = card(settings_pages_[3], 0, 76, device_title);
        lv_obj_set_width(lv_obj_get_child(device, 0), 364);
        firmware_version_label_ = info_row(device, 32, Lang::Strings::UI_FIRMWARE);
        lv_label_set_text(firmware_version_label_, esp_app_get_description()->version);
        settings_memory_label_ = info_row(device, 52, Lang::Strings::UI_MEMORY);

        auto clock = card(settings_pages_[3], 80, 44, Lang::Strings::UI_CLOCK_CORRECTION);
        lv_obj_align(lv_obj_get_child(clock, 0), LV_ALIGN_LEFT_MID, 12, 0);
        lv_obj_t* minus = qs_time_row_ ? lv_obj_get_child(qs_time_row_, 0) : nullptr;
        lv_obj_t* plus = qs_time_row_ ? lv_obj_get_child(qs_time_row_, 2) : nullptr;
        style_control(minus, 34, 32);
        place(minus, clock, LV_ALIGN_RIGHT_MID, -128, 0);
        style_control(time_offset_label_, 76, 20);
        place(time_offset_label_, clock, LV_ALIGN_RIGHT_MID, -50, 0);
        style_control(plus, 34, 32);
        place(plus, clock, LV_ALIGN_RIGHT_MID, -12, 0);

        auto slot = card(settings_pages_[3], 128, 52, Lang::Strings::UI_FIRMWARE_SLOT);
        lv_obj_align(lv_obj_get_child(slot, 0), LV_ALIGN_LEFT_MID, 12, 0);
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
        style_control(ota0_partition_button_, 80, 42);
        place(ota0_partition_button_, slot, LV_ALIGN_RIGHT_MID, -100, 0);
        style_control(ota1_partition_button_, 80, 42);
        place(ota1_partition_button_, slot, LV_ALIGN_RIGHT_MID, -12, 0);
#endif
        auto update = card(settings_pages_[3], 188, 44, Lang::Strings::UI_UPDATE_TITLE);
        lv_obj_add_flag(lv_obj_get_child(update, 0), LV_OBJ_FLAG_HIDDEN);
        // The update status takes the card-name place.
        style_control(ota_update_version_label_, 162, 20);
        place(ota_update_version_label_, update, LV_ALIGN_LEFT_MID, 12, 0);
        if (ota_update_version_label_) {
            big(ota_update_version_label_);
            lv_obj_set_style_text_color(ota_update_version_label_, kMuted, 0);
        }
        style_control(ota_check_button_, 96, 32);
        place(ota_check_button_, update, LV_ALIGN_RIGHT_MID, -116, 0);
        if (ota_check_button_label_) big(ota_check_button_label_);
        style_control(ota_update_button_, 96, 32);
        place(ota_update_button_, update, LV_ALIGN_RIGHT_MID, -12, 0);
        if (ota_update_button_label_) big(ota_update_button_label_);

        // Interface language: another language is another build.
        lv_obj_add_flag(settings_pages_[3], LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(settings_pages_[3], LV_DIR_VER);
        lv_obj_set_scrollbar_mode(settings_pages_[3], LV_SCROLLBAR_MODE_AUTO);
        auto language = card(settings_pages_[3], 240, 76, Lang::Strings::UI_LANGUAGE);
        for (int i = 0; i < 2; ++i) {
            auto choice = button(language, i == 0 ? Lang::Strings::UI_LANGUAGE_NAME_RU : Lang::Strings::UI_LANGUAGE_NAME_EN,
                                 0, 0, 110, 34);
            lv_obj_align(choice, LV_ALIGN_TOP_RIGHT, i == 0 ? -130 : -12, 4);
            lv_obj_set_style_radius(choice, 8, 0);
            big(lv_obj_get_child(choice, 0));
            lv_obj_set_user_data(choice, reinterpret_cast<void*>(static_cast<intptr_t>(i)));
            lv_obj_add_event_cb(choice, [](lv_event_t* e) {
                auto self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
                auto target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
                const int index = static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(target)));
                if (self) self->SelectLanguage(index);
            }, LV_EVENT_CLICKED, this);
            settings_language_buttons_[i] = choice;
        }
        settings_language_status_ = label(language, "", 12, 46, 364, kMuted);
        big(settings_language_status_);
        lv_label_set_long_mode(settings_language_status_, LV_LABEL_LONG_DOT);
        RefreshLanguageChoice();
    }
    // The emptied Quick Settings rows are no longer needed.
    for (lv_obj_t** row : {&qs_bright_row_, &qs_auto_row_, &qs_time_row_, &qs_ha_row_, &ota_update_row_}) {
        if (*row && *row != ota_update_row_) {
            lv_obj_delete(*row);
            *row = nullptr;
        }
    }
    if (ota_update_row_) lv_obj_add_flag(ota_update_row_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(settings_root_, LV_OBJ_FLAG_HIDDEN);
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    CreateScreensaver();
#endif
    ai_view_ = panel(screen, 66, 38, 408, 276, kBg);
    lv_obj_set_style_border_width(ai_view_, 0, 0);
    auto ai_center = panel(ai_view_, 0, 0, 258, 276, lv_color_black());
    lv_obj_set_style_border_width(ai_center, 2, 0);
    lv_obj_set_style_border_color(ai_center, kPanel2, 0);
    lv_obj_set_parent(emoji_box_, ai_center);
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    lv_obj_set_size(emoji_box_, 240, 240);
#else
    lv_obj_set_size(emoji_box_, 240, 120);
#endif
    lv_obj_center(emoji_box_);
    DisableScroll(emoji_box_);
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    // Use a dedicated transparent hit layer above the face. Child image
    // objects are not clickable, and parent bubbling is unreliable after the
    // avatar is reparented into ai_center.
    if (anime_face_.IsInitialized()) {
        anime_face_touch_ = lv_obj_create(ai_center);
        lv_obj_set_size(anime_face_touch_, 240, 240);
        lv_obj_center(anime_face_touch_);
        lv_obj_set_style_bg_opa(anime_face_touch_, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(anime_face_touch_, 0, 0);
        lv_obj_set_style_pad_all(anime_face_touch_, 0, 0);
        DisableScroll(anime_face_touch_);
        lv_obj_add_flag(anime_face_touch_, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(anime_face_touch_, [](lv_event_t* e) {
            if (lv_event_get_code(e) != LV_EVENT_RELEASED) return;
            auto* display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
            if (display) {
                display->PlayReaction(FaceReaction::WakeAttention, FaceReactionSource::Touch);
            }
            ESP_LOGI(TAG, "ANIME_FACE_TAP target=%p", lv_event_get_current_target(e));
            Application::GetInstance().ToggleChatState(true);
        }, LV_EVENT_RELEASED, this);
    }
#endif
    lv_obj_set_parent(bottom_bar_, ai_center);
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    lv_obj_set_size(bottom_bar_, 248, 34);
#else
    lv_obj_set_size(bottom_bar_, 248, 64);
#endif
    lv_obj_align(bottom_bar_, LV_ALIGN_BOTTOM_LEFT, 0, -4);
    lv_obj_set_style_pad_all(bottom_bar_, 4, 0);
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    lv_obj_set_style_bg_color(bottom_bar_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(bottom_bar_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(bottom_bar_, 1, 0);
    lv_obj_set_style_border_color(bottom_bar_, lv_color_black(), 0);
#else
    lv_obj_set_style_bg_opa(bottom_bar_, LV_OPA_TRANSP, 0);
#endif
    DisableScroll(bottom_bar_);
    lv_obj_set_width(chat_message_label_, 238);
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    lv_obj_set_height(chat_message_label_, 26);
    lv_label_set_long_mode(chat_message_label_, LV_LABEL_LONG_SCROLL_CIRCULAR);
#else
    lv_label_set_long_mode(chat_message_label_, LV_LABEL_LONG_WRAP);
#endif
    lv_obj_set_style_text_font(chat_message_label_, &font_noto_sans_radio_16_4, 0);
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    lv_obj_set_style_text_color(chat_message_label_, lv_color_white(), 0);
#else
    lv_obj_set_style_text_color(chat_message_label_, kText, 0);
#endif
    auto weather = panel(ai_view_, 264, 0, 144, 276, kPanel2);
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    auto weather_label = [&](const char* text, int x, int y, int w, lv_color_t color) {
        auto object = label(weather, text, x, y, w, color);
        lv_obj_set_style_text_font(object, &font_noto_sans_radio_16_4, 0);
        return object;
    };
    const auto weather_location = WeatherService::GetInstance().GetLocation();
    weather_city_label_ = weather_label(weather_location.name.c_str(), 8, 5, 128, kText);
    // The date is shown in the status bar; the widget keeps only the city.
    weather_date_label_ = weather_label("--.--.----", 8, 25, 128, kMuted);
    lv_obj_add_flag(weather_date_label_, LV_OBJ_FLAG_HIDDEN);
    weather_icon_ = lv_obj_create(weather);
    lv_obj_set_pos(weather_icon_, 6, 26);
    lv_obj_set_size(weather_icon_, 58, 58);
    lv_obj_set_style_bg_opa(weather_icon_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(weather_icon_, 0, 0);
    lv_obj_set_style_pad_all(weather_icon_, 0, 0);
    DisableScroll(weather_icon_);
    weather_temperature_label_ = weather_label("--°", 66, 35, 72, kText);
    lv_obj_set_style_text_font(weather_temperature_label_, &font_noto_sans_basic_30_4, 0);
    weather_description_label_ = weather_label(Lang::Strings::UI_WEATHER_LOADING, 8, 84, 128, kText);
    lv_label_set_long_mode(weather_description_label_, LV_LABEL_LONG_SCROLL_CIRCULAR);
    weather_wind_label_ = weather_label("", 8, 104, 100, kMuted);
    // "Server unavailable" is longer than the line: it scrolls, and the forecast below stays clear.
    lv_label_set_long_mode(weather_wind_label_, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_width(weather_wind_label_, LV_SIZE_CONTENT);
    // Wind arrow (where the wind blows to), rotated to the direction.
    weather_wind_arrow_ = lv_label_create(weather);
    lv_label_set_text(weather_wind_arrow_, MATERIAL_SYMBOLS_ARROW_UPWARD);
    lv_obj_set_style_text_font(weather_wind_arrow_, &BUILTIN_ICON_FONT, 0);
    lv_obj_set_style_text_color(weather_wind_arrow_, kMuted, 0);
    lv_obj_set_style_transform_pivot_x(weather_wind_arrow_, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(weather_wind_arrow_, lv_pct(50), 0);
    lv_obj_add_flag(weather_wind_arrow_, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < 2; ++i) {
        const int x = 5 + i * 68;
        auto card = panel(weather, x, 126, 65, 108, kCard);
        weather_forecast_day_labels_[i] = weather_label("", x + 2, 129, 61, kMuted);
        lv_obj_set_style_text_align(weather_forecast_day_labels_[i], LV_TEXT_ALIGN_CENTER, 0);
        weather_forecast_icons_[i] = lv_obj_create(weather);
        lv_obj_set_pos(weather_forecast_icons_[i], x + 18, 152);
        lv_obj_set_size(weather_forecast_icons_[i], 30, 30);
        lv_obj_set_style_bg_opa(weather_forecast_icons_[i], LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(weather_forecast_icons_[i], 0, 0);
        lv_obj_set_style_pad_all(weather_forecast_icons_[i], 0, 0);
        DisableScroll(weather_forecast_icons_[i]);
        weather_forecast_temp_labels_[i] = weather_label("-- / --", x + 2, 188, 61, kText);
        lv_obj_set_style_text_font(weather_forecast_temp_labels_[i], LV_FONT_DEFAULT, 0);
        lv_label_set_long_mode(weather_forecast_temp_labels_[i], LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(weather_forecast_temp_labels_[i], LV_TEXT_ALIGN_CENTER, 0);
        weather_forecast_rain_labels_[i] = weather_label("--%", x + 2, 211, 61, kMuted);
        // Cyrillic face: "мм" (the default Montserrat has Latin only).
        lv_obj_set_style_text_font(weather_forecast_rain_labels_[i], &font_noto_sans_radio_16_4, 0);
        lv_label_set_long_mode(weather_forecast_rain_labels_[i], LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(weather_forecast_rain_labels_[i], LV_TEXT_ALIGN_CENTER, 0);
        (void)card;
    }
    weather_updated_label_ = weather_label("No weather data", 6, 250, 101, kMuted);
    lv_obj_align(weather_updated_label_, LV_ALIGN_BOTTOM_LEFT, 6, -2);  // a second line goes upwards
    weather_refresh_button_ = button(weather, MATERIAL_SYMBOLS_REFRESH, 108, 238, 32, 32);
    lv_obj_set_style_text_font(lv_obj_get_child(weather_refresh_button_, 0), &BUILTIN_ICON_FONT, 0);
    lv_obj_add_event_cb(weather_refresh_button_, [](lv_event_t* event) {
        auto self = static_cast<LcdDisplay*>(lv_event_get_user_data(event));
        if (WeatherService::GetInstance().Refresh("manual")) self->UpdateWeatherUI();
    }, LV_EVENT_CLICKED, this);
    WeatherService::GetInstance().Initialize();
    WeatherService::GetInstance().SetLocationChangedCallback([this]() {
        // The callback may run on the application/worker task. LVGL objects
        // must only be touched from the LVGL task, so defer the update.
        weather_location_update_pending_.store(true, std::memory_order_release);
    });
    const auto initialized_weather_location = WeatherService::GetInstance().GetLocation();
    lv_label_set_text(weather_city_label_, initialized_weather_location.name.c_str());
    UpdateWeatherUI();
#else
    label(weather, "Weather", 10, 12, 124, kText);
    label(weather, "--", 10, 68, 124, kText);
    label(weather, "No weather data", 10, 104, 124, kMuted);
#endif
    LogUiMemory("UI_MEM_AFTER_AI_VIEW");

    LogUiMemory("UI_MEM_BEFORE_MEDIA_PAGE");
    auto media_root = panel(screen, 66, 38, 408, 276, kBg);
    lv_obj_set_style_border_width(media_root, 0, 0);
    lv_obj_set_style_bg_opa(media_root, LV_OPA_TRANSP, 0);  // no common backing: two separate panels
    panel_player_ = media_root;
    radio_view_ = media_root;
    // Player 218 px, list 184 px: the list rows carry two text lines.
    auto media_center = panel(media_root, 0, 0, 218, 276, kPanel);
    auto media_right = panel(media_root, 220, 0, 188, 276, kPanel2);
    // Square for the cover art or the spectrum; a tap switches the two.
    media_art_ = panel(media_center, 8, 8, 88, 88, kCard);
    lv_obj_set_style_radius(media_art_, 10, 0);
    lv_obj_add_flag(media_art_, LV_OBJ_FLAG_CLICKABLE);
    media_art_placeholder_ = lv_label_create(media_art_);
    lv_label_set_text(media_art_placeholder_, MATERIAL_SYMBOLS_MUSIC_NOTE);
    lv_obj_set_style_text_font(media_art_placeholder_, &font_material_symbols_30_4, 0);
    lv_obj_set_style_text_color(media_art_placeholder_, kMuted, 0);
    lv_obj_center(media_art_placeholder_);
    media_cover_image_ = lv_image_create(media_art_);
    lv_obj_set_size(media_cover_image_, 88, 88);
    lv_obj_center(media_cover_image_);
    lv_obj_add_flag(media_cover_image_, LV_OBJ_FLAG_HIDDEN);
    // The equalizer: an RGB565 picture inside the square, inset so the
    // rounded corners of the card need no clipping.
    eq_side_ = PanelWidth(76);
    eq_buf_ = static_cast<uint16_t*>(
        heap_caps_malloc(static_cast<size_t>(eq_side_) * eq_side_ * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    eq_dsc_.header.magic = LV_IMAGE_HEADER_MAGIC;
    eq_dsc_.header.cf = LV_COLOR_FORMAT_RGB565;
    eq_dsc_.header.w = eq_side_;
    eq_dsc_.header.h = eq_side_;
    eq_dsc_.header.stride = eq_side_ * 2;
    eq_dsc_.data_size = static_cast<uint32_t>(eq_side_) * eq_side_ * 2;
    eq_dsc_.data = reinterpret_cast<const uint8_t*>(eq_buf_);
    media_eq_ = lv_image_create(media_art_);
    if (eq_buf_) {
        DrawEqualizer();
        lv_image_set_src(media_eq_, &eq_dsc_);
    }
    lv_obj_center(media_eq_);
    lv_obj_remove_flag(media_eq_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(media_eq_, LV_OBJ_FLAG_HIDDEN);
    media_eq_timer_ = lv_timer_create([](lv_timer_t* t) {
        static_cast<LcdDisplay*>(lv_timer_get_user_data(t))->TickEqualizer();
    }, 40, this);
    lv_timer_pause(media_eq_timer_);
    media_art_mode_ = static_cast<uint8_t>(std::clamp<int>(Settings("display").GetInt("media_art", 1), 0, 1));
    lv_obj_add_event_cb(media_art_, [](lv_event_t* e) {
        auto* d = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
        // Music and songs online only: a radio station always shows the equalizer.
        if (!d) return;
        const bool song = d->active_media_source_ == ActiveMediaSource::Player ||
                          (d->active_media_source_ == ActiveMediaSource::Radio &&
                           InternetRadioPlayer::GetInstance().GetCurrentStation().online_track);
        if (!song) return;
        d->media_art_mode_ = d->media_art_mode_ == 0 ? 1 : 0;
        Settings("display", true).SetInt("media_art", d->media_art_mode_);
        d->UpdateMediaArt();
    }, LV_EVENT_CLICKED, this);
    // Progress row: elapsed | bar | length (or the radio buffer).
    media_time_left_ = label(media_center, "", 8, 107, 44, kMuted);
    media_time_right_ = label(media_center, "", 166, 107, 44, kMuted);
    lv_obj_set_style_text_align(media_time_right_, LV_TEXT_ALIGN_RIGHT, 0);
    media_seek_ = lv_slider_create(media_center);
    lv_obj_set_pos(media_seek_, 56, 112);
    lv_obj_set_size(media_seek_, 106, 8);
    lv_slider_set_range(media_seek_, 0, 1000);
    lv_obj_set_style_bg_color(media_seek_, kBorder, LV_PART_MAIN);
    lv_obj_set_style_bg_color(media_seek_, kAccent, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(media_seek_, kText, LV_PART_KNOB);
    lv_obj_set_style_pad_all(media_seek_, 3, LV_PART_KNOB);
    lv_obj_set_ext_click_area(media_seek_, 12);
    lv_obj_add_event_cb(media_seek_, [](lv_event_t* e) {
        auto* d = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
        if (!d) return;
        lv_event_stop_bubbling(e);
        auto& sd = SdMusicPlayer::GetInstance();
        const auto code = lv_event_get_code(e);
        const uint32_t duration = sd.GetDurationMs();
        const int value = lv_slider_get_value(d->media_seek_);
        const uint32_t target = static_cast<uint32_t>(static_cast<uint64_t>(duration) * value / 1000);
        if (code == LV_EVENT_PRESSED) {
            d->media_seek_dragging_ = sd.CanSeek() && duration > 0;
        } else if (code == LV_EVENT_VALUE_CHANGED && d->media_seek_dragging_) {
            char text[12];
            std::snprintf(text, sizeof(text), "%lu:%02lu", static_cast<unsigned long>(target / 60000),
                          static_cast<unsigned long>(target / 1000 % 60));
            lv_label_set_text(d->media_time_left_, text);
        } else if ((code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) && d->media_seek_dragging_) {
            d->media_seek_dragging_ = false;
            if (sd.SeekToMs(target)) d->media_seek_hold_until_ = lv_tick_get() + 1000;
        }
    }, LV_EVENT_ALL, this);
    lv_obj_add_flag(media_seek_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(media_time_left_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(media_time_right_, LV_OBJ_FLAG_HIDDEN);
    // The source line starts level with the top of the square (the glyph
    // box has ~4 px above the capitals); the name gets three lines below.
    media_header_label_ = label(media_center, Lang::Strings::UI_MUSIC, 104, 4, 106, kMuted);
    // Cyrillic: the station font (the default Montserrat has Latin only).
    lv_obj_set_style_text_font(media_header_label_, &font_noto_sans_radio_14_4, 0);
    lv_obj_set_style_text_align(media_header_label_, LV_TEXT_ALIGN_LEFT, 0);
    media_title_label_ = label(media_center, "No track", 104, 26, 106, kText);
    lv_obj_set_style_text_font(media_title_label_, &font_noto_sans_radio_14_4, 0);
    lv_obj_set_height(media_title_label_, 66);
    lv_obj_set_style_text_align(media_title_label_, LV_TEXT_ALIGN_LEFT, 0);
    lv_label_set_long_mode(media_title_label_, LV_LABEL_LONG_WRAP);
    lv_obj_remove_flag(media_title_label_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(media_title_label_, LV_SCROLLBAR_MODE_OFF);

    media_shuffle_button_ = button(media_center, kProjectShuffleIcon, 20, 214, 40, 40);
    lv_obj_add_event_cb(media_shuffle_button_, [](lv_event_t* e) {
        auto* d = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
        if (!d) return;
#if CONFIG_FNK_AUDIUS_MUSIC
        if (d->audius_center_) { AudiusMusic::GetInstance().ToggleShuffle(); d->UpdateServiceIndicators(); return; }
#endif
        auto& sd = SdMusicPlayer::GetInstance();
        sd.SetShuffleEnabled(!sd.IsShuffleEnabled());
        d->UpdateServiceIndicators();
    }, LV_EVENT_CLICKED, this);
    media_favorite_button_ = button(media_center, "★", 80, 214, 40, 40);
    lv_obj_set_style_text_font(lv_obj_get_child(media_favorite_button_, 0), &font_noto_sans_symbols_star_20_4, 0);
    lv_obj_add_flag(media_favorite_button_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(media_favorite_button_, [](lv_event_t* e) {
        auto* display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
        auto& radio = InternetRadioPlayer::GetInstance();
        auto& browser = RadioBrowser::GetInstance();
        std::string uuid;
        if (radio.IsActive()) {
            uuid = radio.GetCurrentStation().stationuuid;
        } else {
            RadioStationInfo voice_station;
            RadioStationInfo manual_station;
            if (MediaPlayer::GetInstance().GetRadioStationPausedForVoice(voice_station))
                uuid = voice_station.stationuuid;
            else if (MediaPlayer::GetInstance().GetRadioStationPausedByUser(manual_station))
                uuid = manual_station.stationuuid;
            else
                uuid = browser.GetSelectedStationUuid();
        }
        if (!uuid.empty()) {
            const bool was_favorite = display ? display->IsStationFavorite(uuid)
                                              : RadioStorage::GetInstance().ContainsFavoriteUuid(uuid);
            const std::string result = was_favorite ? RadioStorage::GetInstance().RemoveFavoriteUuid(uuid)
                                                    : browser.AddFavoriteStation(uuid);
            if (display && (result == "Station removed from favorites" ||
                            result == "Station added to favorites")) {
                display->SetStationFavoriteCache(uuid, !was_favorite);
                // FAT mtime has 2 s resolution: do not rely on the stamp alone.
                display->radio_visible_valid_ = false;
            }
        }
        if (display) {
            display->UpdateServiceIndicators();
            display->RefreshRadioCatalogPage();
        }
    }, LV_EVENT_CLICKED, this);
    media_stop_button_ = button(media_center, MATERIAL_SYMBOLS_STOP, 140, 214, 40, 40);
    lv_obj_add_event_cb(media_stop_button_, [](lv_event_t*) { MediaPlayer::GetInstance().Stop(); }, LV_EVENT_CLICKED, nullptr);
    media_repeat_button_ = button(media_center, MATERIAL_SYMBOLS_REPEAT, 200, 214, 40, 40);
    lv_obj_add_event_cb(media_repeat_button_, [](lv_event_t* e) {
        auto* d = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
        if (!d) return;
#if CONFIG_FNK_AUDIUS_MUSIC
        if (d->audius_center_) { AudiusMusic::GetInstance().ToggleRepeat(); d->UpdateServiceIndicators(); return; }
#endif
        SdMusicPlayer::GetInstance().ToggleRepeat();
        d->UpdateServiceIndicators();
    }, LV_EVENT_CLICKED, this);

    auto media_prev = button(media_center, MATERIAL_SYMBOLS_SKIP_PREVIOUS, 18, 152, 48, 40);
    media_play_button_ = button(media_center, MATERIAL_SYMBOLS_PLAY_ARROW, 82, 146, 54, 52, true);
    auto media_play = media_play_button_;
    auto media_next = button(media_center, MATERIAL_SYMBOLS_SKIP_NEXT, 152, 152, 48, 40);
    media_prev_button_ = media_prev;
    media_next_button_ = media_next;
    lv_obj_add_event_cb(media_prev, [](lv_event_t* e) {
        auto* d = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
#if CONFIG_FNK_AUDIUS_MUSIC
        // Audius while its track is paused, or with its list on the screen and nothing playing.
        if (d && d->active_media_source_ == ActiveMediaSource::None && d->audius_center_) {
            RadioStationInfo parked;
            auto& media = MediaPlayer::GetInstance();
            if (media.GetRadioStationPausedForVoice(parked) || media.GetRadioStationPausedByUser(parked)) media.Prev();
            else AudiusMusic::GetInstance().Skip(-1);
            return;
        }
#endif
        if (d && d->active_media_source_ == ActiveMediaSource::Radio) MediaPlayer::GetInstance().Prev();
        else if (d && d->active_media_source_ == ActiveMediaSource::None && d->media_browser_mode_ == MediaBrowserMode::Radio) RadioBrowser::GetInstance().MoveSelectedStation(-1);
        else if (d && d->active_media_source_ == ActiveMediaSource::None && d->media_browser_mode_ == MediaBrowserMode::Player) { SdMusicPlayer::GetInstance().NavigatePrev(); if (d) d->UpdateServiceIndicators(); }
        else MediaPlayer::GetInstance().Prev();
    }, LV_EVENT_CLICKED, this);
    lv_obj_add_event_cb(media_play, [](lv_event_t* e) {
        auto* display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
        auto& radio = InternetRadioPlayer::GetInstance();
        auto& sd = SdMusicPlayer::GetInstance();
        if (display && display->media_browser_mode_ == MediaBrowserMode::Radio) {
            RadioStationInfo voice_station;
            if (MediaPlayer::GetInstance().HasRadioPausedByUser() ||
                MediaPlayer::GetInstance().GetRadioStationPausedForVoice(voice_station)) {
                MediaPlayer::GetInstance().TogglePlayPause();
                return;
            }
        }
#if CONFIG_FNK_AUDIUS_MUSIC
        if (!radio.IsPlaying() && !radio.IsPaused() && !sd.IsPlaying() && !sd.IsPaused() &&
            display && display->media_browser_mode_ != MediaBrowserMode::Radio) {
            RadioStationInfo parked;
            auto& media = MediaPlayer::GetInstance();
            if ((media.GetRadioStationPausedForVoice(parked) || media.GetRadioStationPausedByUser(parked)) &&
                AudiusMusic::IsAudiusTrack(parked)) {
                media.TogglePlayPause();  // not the card: the paused Audius track goes on
                return;
            }
            if (display->audius_center_) {
                AudiusMusic::GetInstance().PlayCurrent();
                return;
            }
        }
#endif
        if (!radio.IsPlaying() && !radio.IsPaused() && !sd.IsPlaying() && !sd.IsPaused() &&
            display && display->media_browser_mode_ == MediaBrowserMode::Radio) {
            auto& browser = RadioBrowser::GetInstance();
            auto uuid = browser.GetSelectedStationUuid();
            if (uuid.empty()) {
                RadioStationInfo first_station;
                if (browser.GetFirstCatalogStation(first_station)) {
                    uuid = first_station.stationuuid;
                    browser.SetSelectedStationUuid(uuid);
                }
            }
            if (!uuid.empty()) MediaPlayer::GetInstance().RunOnMediaTask([uuid]() { RadioBrowser::GetInstance().PlayStation("", "", uuid); });
            return;
        }
        if (!radio.IsPlaying() && !radio.IsPaused() && !sd.IsPlaying() && !sd.IsPaused() &&
            display && display->media_browser_mode_ == MediaBrowserMode::Player) {
            const int track_count = static_cast<int>(sd.GetPlaylistSize());
            int index = sd.GetSelectedTrackIndex();
            if (index < 0 || index >= track_count) index = track_count == 0 ? -1 : 0;
            if (index >= 0) {
                sd.SetSelectedTrackIndex(index);
                MediaPlayer::GetInstance().PlaySd(index);
            }
            return;
        }
        MediaPlayer::GetInstance().TogglePlayPause();
    }, LV_EVENT_CLICKED, this);
    lv_obj_add_event_cb(media_next, [](lv_event_t* e) {
        auto* d = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
#if CONFIG_FNK_AUDIUS_MUSIC
        // Audius while its track is paused, or with its list on the screen and nothing playing.
        if (d && d->active_media_source_ == ActiveMediaSource::None && d->audius_center_) {
            RadioStationInfo parked;
            auto& media = MediaPlayer::GetInstance();
            if (media.GetRadioStationPausedForVoice(parked) || media.GetRadioStationPausedByUser(parked)) media.Next();
            else AudiusMusic::GetInstance().Skip(1);
            return;
        }
#endif
        if (d && d->active_media_source_ == ActiveMediaSource::Radio) MediaPlayer::GetInstance().Next();
        else if (d && d->active_media_source_ == ActiveMediaSource::None && d->media_browser_mode_ == MediaBrowserMode::Radio) RadioBrowser::GetInstance().MoveSelectedStation(1);
        else if (d && d->active_media_source_ == ActiveMediaSource::None && d->media_browser_mode_ == MediaBrowserMode::Player) { SdMusicPlayer::GetInstance().NavigateNext(); if (d) d->UpdateServiceIndicators(); }
        else MediaPlayer::GetInstance().Next();
    }, LV_EVENT_CLICKED, this);

    for (auto control : {media_prev, media_play, media_next, media_shuffle_button_, media_repeat_button_, media_stop_button_}) {
        lv_obj_set_style_text_font(lv_obj_get_child(control, 0), &BUILTIN_ICON_FONT, 0);
    }
    // The main transport controls get larger icons (20 px on B).
    for (auto control : {media_prev, media_play, media_next}) {
        lv_obj_set_style_text_font(lv_obj_get_child(control, 0), &font_material_symbols_30_4, 0);
    }
    lv_obj_set_style_text_font(lv_obj_get_child(media_shuffle_button_, 0), &font_material_symbols_shuffle_20_4, 0);
    media_list_title_label_ = label(media_right, Lang::Strings::UI_RADIO, 10, 12, 130, kText);
    lv_obj_set_style_text_font(media_list_title_label_, &font_noto_sans_radio_16_4, 0);
    // Radio list filter: all stations / favorites only.
    radio_favorites_button_ = button(media_right, "☆", 148, 6, 34, 30);
    lv_obj_set_style_text_font(lv_obj_get_child(radio_favorites_button_, 0), &font_noto_sans_symbols_star_20_4, 0);
    lv_obj_set_style_radius(radio_favorites_button_, 8, 0);
    lv_obj_add_event_cb(radio_favorites_button_, [](lv_event_t* e) {
        auto* d = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
        if (!d) return;
        d->radio_favorites_only_ = !d->radio_favorites_only_;
        d->radio_page_ = 0;
        d->RefreshRadioCatalogPage();
    }, LV_EVENT_CLICKED, this);
    radio_list_panel_ = lv_obj_create(media_right);
    lv_obj_set_size(radio_list_panel_, 178, 190);
    lv_obj_set_pos(radio_list_panel_, 6, 40);
    lv_obj_set_style_bg_opa(radio_list_panel_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(radio_list_panel_, 0, 0);
    lv_obj_set_style_pad_all(radio_list_panel_, 0, 0);
    // Up to 10 rows, 4 of them in sight: the rest is reached by scrolling.
    lv_obj_set_scroll_dir(radio_list_panel_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(radio_list_panel_, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_width(radio_list_panel_, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(radio_list_panel_, kAccent, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(radio_list_panel_, LV_OPA_70, LV_PART_SCROLLBAR);
    media_list_side_ = media_right;
    radio_page_label_ = label(media_right, "1 / 1", 62, 246, 64, kText);
    lv_obj_set_style_text_align(radio_page_label_, LV_TEXT_ALIGN_CENTER, 0);
    auto prev_page = button(media_right, "<", 6, 238, 32, 32);
    auto next_page = button(media_right, ">", 150, 238, 32, 32);
    lv_obj_add_event_cb(prev_page, [](lv_event_t* e) { auto* d = static_cast<LcdDisplay*>(lv_event_get_user_data(e)); if (d) { int& page = d->media_browser_mode_ == MediaBrowserMode::Radio ? d->radio_page_ : d->player_page_; if (page > 0) --page; d->RefreshRadioCatalogPage(); } }, LV_EVENT_CLICKED, this);
    lv_obj_add_event_cb(next_page, [](lv_event_t* e) { auto* d = static_cast<LcdDisplay*>(lv_event_get_user_data(e)); if (d) { if (d->media_browser_mode_ == MediaBrowserMode::Radio) ++d->radio_page_; else ++d->player_page_; d->RefreshRadioCatalogPage(); } }, LV_EVENT_CLICKED, this);
    media_prev_page_button_ = prev_page;
    media_next_page_button_ = next_page;
#if CONFIG_FNK_AUDIUS_MUSIC
    CreateAudiusControls();
#endif
    lv_obj_add_flag(media_root, LV_OBJ_FLAG_HIDDEN);
    LogUiMemory("UI_MEM_AFTER_MEDIA_PAGE");
    LogUiMemory("UI_MEM_BEFORE_SERVICE_TIMER");
    service_timer_ = lv_timer_create([](lv_timer_t* timer) {
        auto self = static_cast<LcdDisplay*>(lv_timer_get_user_data(timer));
        self->UpdateServiceIndicators();
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
        self->UpdateAnimeFaceRuntimeState();
#endif
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
        const auto state = Application::GetInstance().GetDeviceState();
        const bool location_update_pending =
            self->weather_location_update_pending_.load(std::memory_order_acquire);
        if (location_update_pending && state != kDeviceStateIdle) {
            return;
        }
        if (location_update_pending) {
            self->weather_location_update_pending_.store(false, std::memory_order_release);
            self->weather_generation_ = UINT32_MAX;
            ESP_LOGI(TAG, "WEATHER_UI_LOCATION_APPLY state=idle");
        }
        WeatherService::GetInstance().Tick();
        self->UpdateWeatherUI();
#endif
    }, 250, this);
    LogUiMemory("UI_MEM_AFTER_SERVICE_TIMER");
    UpdateServiceIndicators();
    RefreshRadioCatalogPage();
    LogUiMemory("UI_MEM_AFTER_ACTIVE_PAGE");
    LogUiMemory("UI_MEM_AFTER_SETUP_COMPLETE");
    lv_obj_move_foreground(top_bar_);

#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    StartBootAnimation();
#endif

}

#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
void LcdDisplay::NotifyBootContentChanged() {
    DisplayLockGuard lock(this);
    if (boot_overlay_ == nullptr) {
        return;
    }

    // SetupUI may already have produced a frame before the initial assets,
    // theme, and system message are installed. Make the boot overlay wait for
    // the next complete render/flush pair so that the first exposed frame is
    // the final initial UI instead of an intermediate one.
    boot_frame_rendered_ = false;
    boot_frame_flushed_ = false;
    lv_obj_invalidate(lv_screen_active());
    ESP_LOGI(TAG, "BOOT_ANIM_CONTENT_INVALIDATED");
}
void LcdDisplay::OnBootDisplayEvent(lv_event_t* event) {
    auto* self = static_cast<LcdDisplay*>(lv_event_get_user_data(event));
    if (self == nullptr || self->boot_overlay_ == nullptr) {
        return;
    }

    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_REFR_READY) {
        if (!self->boot_frame_rendered_) {
            self->boot_frame_rendered_ = true;
            ESP_LOGI(TAG, "BOOT_ANIM_FRAME_RENDERED elapsed_ms=%lu",
                     static_cast<unsigned long>(lv_tick_get() - self->boot_animation_started_ms_));
        }
    } else if (code == LV_EVENT_FLUSH_WAIT_FINISH && self->boot_frame_rendered_) {
        if (!self->boot_frame_flushed_) {
            self->boot_frame_flushed_ = true;
            ESP_LOGI(TAG, "BOOT_ANIM_FRAME_FLUSHED elapsed_ms=%lu",
                     static_cast<unsigned long>(lv_tick_get() - self->boot_animation_started_ms_));
        }
    }
}

void LcdDisplay::UpdateWeatherUI() {
    if (!weather_city_label_) return;
    auto& weather_service = WeatherService::GetInstance();
    const auto location = weather_service.GetLocation();
    lv_label_set_text(weather_city_label_, location.name.c_str());
    const auto data = weather_service.GetSnapshot();
    const time_t now = time(nullptr);
    const bool time_valid = now >= 1704067200;
    // Also refresh when the local day changes, so the date follows midnight
    // without waiting for the next weather update (at most once a day).
    struct tm local_now{};
    TimeOffset::ToLocalTime(now, &local_now);
    const int day_key = local_now.tm_year * 366 + local_now.tm_yday;
    if (data.generation == weather_generation_ && time_valid == weather_time_valid_ &&
        day_key == weather_date_day_key_) {
        return;
    }
    weather_generation_ = data.generation;
    weather_time_valid_ = time_valid;
    weather_date_day_key_ = day_key;
    if (weather_refresh_button_) {
        if (data.request_active)
            lv_obj_add_state(weather_refresh_button_, LV_STATE_DISABLED);
        else
            lv_obj_remove_state(weather_refresh_button_, LV_STATE_DISABLED);
    }
    if (!data.valid) {
        lv_label_set_text(weather_temperature_label_, "--°");
        lv_label_set_text(weather_description_label_,
                          data.request_active ? Lang::Strings::UI_WEATHER_LOADING : Lang::Strings::UI_NO_DATA);
        lv_label_set_text(weather_wind_label_,
                          data.last_request_failed ? Lang::Strings::UI_SERVER_UNAVAILABLE : "");
        lv_label_set_text(weather_updated_label_,
                          data.request_active ? Lang::Strings::UI_UPDATING : Lang::Strings::UI_NOT_UPDATED);
        ESP_LOGI(TAG, "WEATHER_UI_UPDATE valid=0 stale=0");
        return;
    }
    char text[48];
    WeatherService::FormatDate(time_valid ? now : data.last_successful_update, text, sizeof(text));
    lv_label_set_text(weather_date_label_, text);
    // Whole degrees as an integer: "%.0f" would write -0.4 as "-0".
    snprintf(text, sizeof(text), "%ld°", std::lround(data.current.temperature));
    lv_label_set_text(weather_temperature_label_, text);
    // Every weather provider failed on the last refresh: keep the cached values
    // but say so instead of the condition text.
    const bool servers_unavailable = !data.refresh_deferred && data.last_request_failed;
    lv_label_set_text(weather_description_label_,
                      servers_unavailable ? Lang::Strings::UI_SERVER_UNAVAILABLE
                                          : WeatherService::DescriptionForCode(data.current.weather_code,
                                                                               data.current.is_day));
    snprintf(text, sizeof(text), Lang::Strings::UI_WIND_SPEED_FORMAT, data.current.wind_speed);
    lv_label_set_text(weather_wind_label_, text);
    if (weather_wind_arrow_) {
        // wind_direction is where the wind comes from; the arrow shows where
        // it blows to.
        lv_obj_update_layout(weather_wind_label_);
        lv_obj_align_to(weather_wind_arrow_, weather_wind_label_, LV_ALIGN_OUT_RIGHT_MID, 4, 0);
        lv_obj_set_style_transform_rotation(weather_wind_arrow_,
                                            ((data.current.wind_direction + 180) % 360) * 10, 0);
        lv_obj_remove_flag(weather_wind_arrow_, LV_OBJ_FLAG_HIDDEN);
    }
    DrawWeatherIcon(weather_icon_, WeatherService::IconForCode(data.current.weather_code), true,
                    !data.current.is_day);
    for (int i = 0; i < 2; ++i) {
        const auto& day = data.days[i + 1];
        DrawWeatherIcon(weather_forecast_icons_[i], WeatherService::IconForCode(day.weather_code),
                        false);
        // The first format that fits the column: "-3° / -8°", "-3°/-8°",
        // "-12/-18"; on FNK0104B a smaller font as the last step.
        {
            const int low = static_cast<int>(std::lround(day.temp_min));
            const int high = static_cast<int>(std::lround(day.temp_max));
            const int32_t column = PanelWidth(61);
            const lv_font_t* font = LV_FONT_DEFAULT;
            static constexpr const char* kFormats[] = {"%d° / %d°", "%d°/%d°", "%d/%d"};
            for (const char* format : kFormats) {
                snprintf(text, sizeof(text), format, low, high);
                if (TextWidth(text, font) <= column) break;
            }
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
            if (TextWidth(text, font) > column) font = FNK_B_SMALL_FONT;
#endif
            lv_obj_set_style_text_font(weather_forecast_temp_labels_[i], font, 0);
        }
        lv_label_set_text(weather_forecast_temp_labels_[i], text);
        if (day.precipitation_probability <= 100) {
            snprintf(text, sizeof(text), "%u%%", day.precipitation_probability);
        } else if (day.has_precipitation) {
            // Provider without a probability (met.no): show the expected amount.
            // Short enough for the 40 px B column: no space, no decimals from 10.
            if (day.precipitation_mm < 10.0f) snprintf(text, sizeof(text), Lang::Strings::UI_RAIN_MM_1, day.precipitation_mm);
            else snprintf(text, sizeof(text), Lang::Strings::UI_RAIN_MM_0, day.precipitation_mm);
        } else {
            snprintf(text, sizeof(text), "--");
        }
        lv_label_set_text(weather_forecast_rain_labels_[i], text);
        if (weather_forecast_day_labels_[i]) {
            static const char* const kDays[] = {Lang::Strings::UI_DAY_SHORT_SUN, Lang::Strings::UI_DAY_SHORT_MON, Lang::Strings::UI_DAY_SHORT_TUE, Lang::Strings::UI_DAY_SHORT_WED, Lang::Strings::UI_DAY_SHORT_THU, Lang::Strings::UI_DAY_SHORT_FRI, Lang::Strings::UI_DAY_SHORT_SAT};
            struct tm local_day{};
            TimeOffset::ToLocalTime(now, &local_day);
            lv_label_set_text(weather_forecast_day_labels_[i],
                              time_valid ? kDays[(local_day.tm_wday + i + 1) % 7] : "");
        }
    }
    struct tm updated{};
    TimeOffset::ToLocalTime(data.last_successful_update, &updated);
    snprintf(text, sizeof(text), Lang::Strings::UI_WEATHER_UPDATED_AT,
             !data.refresh_deferred && (data.last_request_failed || data.stale) ? "! " : "",
             updated.tm_hour, updated.tm_min);
    lv_label_set_text(weather_updated_label_, text);
    ESP_LOGI(TAG, "WEATHER_UI_UPDATE valid=1 stale=%d", data.stale || data.last_request_failed);
}
#endif

#if !(CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B)
void LcdDisplay::NotifyBootContentChanged() {
    // FNK0104B has no S-specific boot overlay, but the common display
    // interface still requires this notification hook to be defined.
}
#endif

void LcdDisplay::OnServerConnected() {
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    boot_server_connected_.store(true, std::memory_order_release);
    ESP_LOGI(TAG, "AI_READY_FOR_BOOT timestamp_ms=%lld", esp_timer_get_time() / 1000);
#endif
}

#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
void LcdDisplay::StartBootAnimation() {
    auto screen = lv_screen_active();
    boot_overlay_ = lv_obj_create(screen);
    lv_obj_set_size(boot_overlay_, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_pos(boot_overlay_, 0, 0);
    lv_obj_set_style_radius(boot_overlay_, 0, 0);
    lv_obj_set_style_border_width(boot_overlay_, 0, 0);
    lv_obj_set_style_pad_all(boot_overlay_, 0, 0);
    lv_obj_set_style_bg_color(boot_overlay_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(boot_overlay_, LV_OPA_COVER, 0);
    lv_obj_add_flag(boot_overlay_, LV_OBJ_FLAG_CLICKABLE);
    DisableScroll(boot_overlay_);

    boot_ring_ = lv_obj_create(boot_overlay_);
    lv_obj_set_size(boot_ring_, 8, 8);
    lv_obj_set_style_radius(boot_ring_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(boot_ring_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(boot_ring_, 2, 0);
    lv_obj_set_style_border_color(boot_ring_, ui_theme::Active().accent, 0);
    lv_obj_set_style_border_opa(boot_ring_, LV_OPA_TRANSP, 0);
    lv_obj_center(boot_ring_);

    boot_dot_ = lv_obj_create(boot_overlay_);
    lv_obj_set_size(boot_dot_, 8, 8);
    lv_obj_set_style_radius(boot_dot_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(boot_dot_, 0, 0);
    lv_obj_set_style_bg_color(boot_dot_, ui_theme::Active().glow1, 0);
    lv_obj_set_style_bg_opa(boot_dot_, LV_OPA_TRANSP, 0);
    lv_obj_center(boot_dot_);

    for (int i = 0; i < kBootBarCount; ++i) {
        boot_bars_[i] = lv_obj_create(boot_overlay_);
        lv_obj_set_size(boot_bars_[i], 4, 4);
        lv_obj_set_style_radius(boot_bars_[i], 2, 0);
        lv_obj_set_style_border_width(boot_bars_[i], 0, 0);
        lv_obj_set_style_bg_color(boot_bars_[i], ui_theme::Active().glow2, 0);
        lv_obj_set_style_bg_opa(boot_bars_[i], LV_OPA_TRANSP, 0);
        lv_obj_align(boot_bars_[i], LV_ALIGN_CENTER, kBootBarXOffsets[i], 0);
    }

    boot_server_connected_.store(false, std::memory_order_relaxed);
    boot_animation_started_ms_ = lv_tick_get();
    boot_exit_started_ms_ = 0;
    boot_min_wait_logged_ = false;
    boot_intro_logged_ = false;
    boot_exiting_ = false;
    boot_frame_rendered_ = false;
    boot_frame_flushed_ = false;
    lv_obj_invalidate(screen);
    boot_animation_timer_ = lv_timer_create(
        [](lv_timer_t* timer) {
            auto display = static_cast<LcdDisplay*>(lv_timer_get_user_data(timer));
            if (display) {
                display->UpdateBootAnimation();
            }
        },
        kBootTimerPeriodMs, this);
    lv_obj_move_foreground(boot_overlay_);
    ESP_LOGI(TAG, "BOOT_ANIM_START");
}

void LcdDisplay::UpdateBootAnimation() {
    if (!boot_overlay_) {
        return;
    }
    const uint32_t now = lv_tick_get();
    const uint32_t elapsed = now - boot_animation_started_ms_;
    const bool connected = boot_server_connected_.load(std::memory_order_acquire);

    if (!boot_intro_logged_ && elapsed >= kBootIntroDurationMs) {
        boot_intro_logged_ = true;
        ESP_LOGI(TAG, "BOOT_ANIM_INTRO_COMPLETE elapsed_ms=%lu",
                 static_cast<unsigned long>(elapsed));
    }

    if (connected && !boot_min_wait_logged_) {
        ESP_LOGI(TAG, "BOOT_ANIM_AI_CONNECTED elapsed_ms=%lu", static_cast<unsigned long>(elapsed));
        if (elapsed < kBootMinimumDisplayMs) {
            ESP_LOGI(TAG, "BOOT_ANIM_MIN_WAIT");
        }
        boot_min_wait_logged_ = true;
    }

    const bool local_frame_ready = boot_frame_rendered_ && boot_frame_flushed_;
    if (!boot_exiting_ &&
        ((local_frame_ready && elapsed >= kBootMinimumDisplayMs) ||
         elapsed >= kBootMaximumDisplayMs)) {
        boot_exiting_ = true;
        boot_exit_started_ms_ = now;
        for (int i = 0; i < kBootBarCount; ++i) {
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
            boot_exit_bar_heights_[i] =
                fnk_b_layout::PanelToLogicalHeight(lv_obj_get_height(boot_bars_[i]));
#else
            boot_exit_bar_heights_[i] = lv_obj_get_height(boot_bars_[i]);
#endif
        }
        const char* exit_reason = local_frame_ready ? "local_frame_ready" : "timeout";
        ESP_LOGI(TAG, "BOOT_ANIM_EXIT reason=%s elapsed_ms=%lu", exit_reason,
                 static_cast<unsigned long>(elapsed));
    }

    if (boot_exiting_) {
        const uint32_t exit_elapsed = now - boot_exit_started_ms_;
        if (exit_elapsed >= kBootExitDurationMs) {
            DestroyBootAnimation();
            return;
        }
        const int progress = exit_elapsed * 255 / kBootExitDurationMs;
        const int ring_size = 120 + exit_elapsed * 40 / kBootExitDurationMs;
        // Keep the black backdrop opaque until the overlay is deleted. Fading
        // the parent exposed the underlying UI through a translucent layer,
        // which looked like a dim first render followed by a sharp redraw.
        const int child_opa = 255 - progress;
        lv_obj_set_style_opa(boot_ring_, child_opa, 0);
        lv_obj_set_style_opa(boot_dot_, child_opa, 0);
        lv_obj_set_size(boot_ring_, ring_size, ring_size);
        lv_obj_center(boot_ring_);
        for (int i = 0; i < kBootBarCount; ++i) {
            lv_obj_set_style_opa(boot_bars_[i], child_opa, 0);
            lv_obj_set_height(boot_bars_[i],
                              std::max(4, boot_exit_bar_heights_[i] * (255 - progress) / 255));
            lv_obj_align(boot_bars_[i], LV_ALIGN_CENTER, kBootBarXOffsets[i], 0);
        }
        return;
    }

    int dot_opa = elapsed <= 100 ? 0 : elapsed >= 250 ? 255 : (elapsed - 100) * 255 / 150;
    if (elapsed >= 900) {
        dot_opa = elapsed >= kBootIntroDurationMs
                      ? 0
                      : 255 - (elapsed - 900) * 255 / (kBootIntroDurationMs - 900);
    }
    lv_obj_set_style_bg_opa(boot_dot_, dot_opa, 0);

    if (elapsed >= 250) {
        const uint32_t reveal =
            std::min<uint32_t>(elapsed - 250, kBootIntroDurationMs - 250);
        const int progress = reveal * 1024 / (kBootIntroDurationMs - 250);
        const int remaining = 1024 - progress;
        const int eased = 1024 - remaining * remaining / 1024;
        int ring_size = 8 + eased * 112 / 1024;
        if (elapsed >= kBootIntroDurationMs) {
            const uint32_t cycle = (elapsed - kBootIntroDurationMs) % 4000;
            const int triangle = cycle <= 2000 ? cycle : 4000 - cycle;
            ring_size = 120 + triangle * 3 / 2000;
        }
        lv_obj_set_size(boot_ring_, ring_size, ring_size);
        lv_obj_center(boot_ring_);
        lv_obj_set_style_border_opa(boot_ring_, eased * 210 / 1024, 0);
    }

    if (elapsed >= 700) {
        const uint32_t reveal =
            std::min<uint32_t>(elapsed - 700, kBootIntroDurationMs - 700);
        const int intro_progress = reveal * 1024 / (kBootIntroDurationMs - 700);
        const int intro_remaining = 1024 - intro_progress;
        const int eased = 1024 - intro_remaining * intro_remaining / 1024;
        uint32_t triangle = 1200;
        if (elapsed >= kBootIntroDurationMs) {
            const uint32_t phase = (elapsed - kBootIntroDurationMs + 1200) % 2400;
            triangle = phase <= 1200 ? phase : 2400 - phase;
        }
        for (int i = 0; i < kBootBarCount; ++i) {
            const int loop_height = 8 + kBootBarAmplitudes[i] * triangle / 1200;
            const int height = elapsed < kBootIntroDurationMs
                                   ? 4 + (loop_height - 4) * eased / 1024
                                   : loop_height;
            lv_obj_set_size(boot_bars_[i], 4, height);
            lv_obj_align(boot_bars_[i], LV_ALIGN_CENTER, kBootBarXOffsets[i], 0);
            lv_obj_set_style_bg_opa(boot_bars_[i], eased * LV_OPA_80 / 1024, 0);
        }
    }
}

void LcdDisplay::DestroyBootAnimation() {
    if (boot_animation_timer_) {
        lv_timer_delete(boot_animation_timer_);
        boot_animation_timer_ = nullptr;
    }
    if (boot_overlay_) {
        lv_obj_delete(boot_overlay_);
        boot_overlay_ = nullptr;
    }
    boot_ring_ = nullptr;
    boot_dot_ = nullptr;
    for (auto& bar : boot_bars_) {
        bar = nullptr;
    }
    if (boot_animation_started_ms_ != 0) {
        ESP_LOGI(TAG, "BOOT_ANIM_DESTROYED");
        boot_animation_started_ms_ = 0;
    }
}
#endif

void LcdDisplay::RefreshRadioCatalogPage(bool reload_radio_catalog) {
    if (!radio_list_panel_) return;
    if (radio_favorites_button_) {
        if (media_browser_mode_ == MediaBrowserMode::Radio) lv_obj_remove_flag(radio_favorites_button_, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(radio_favorites_button_, LV_OBJ_FLAG_HIDDEN);
        auto* star = lv_obj_get_child(radio_favorites_button_, 0);
        lv_label_set_text(star, radio_favorites_only_ ? "★" : "☆");
        lv_obj_set_style_text_color(star, radio_favorites_only_ ? kAccent : kMuted, 0);
    }
    if (media_list_title_label_)
        lv_label_set_text(media_list_title_label_, media_browser_mode_ == MediaBrowserMode::Radio
                                                     ? Lang::Strings::UI_RADIO
                                                     : media_browser_mode_ == MediaBrowserMode::Generated
                                                         ? Lang::Strings::UI_GENERATED_TITLE
                                                         : Lang::Strings::UI_PLAYER_TITLE);
#if CONFIG_FNK_AUDIUS_MUSIC
    ApplyAudiusLayout();
    if (AudiusListShown()) {
        RefreshAudiusList();
        return;
    }
#endif
    const int32_t scroll = lv_obj_get_scroll_y(radio_list_panel_);
    if (media_browser_mode_ == MediaBrowserMode::Player ||
        media_browser_mode_ == MediaBrowserMode::Generated) {
        auto& sd_player = SdMusicPlayer::GetInstance();
        // The track of this list that is playing or paused, highlighted below.
        const std::string active_path = sd_player.GetActiveTrackPath();
        constexpr int rows_per_page = 10;
        const int track_count = static_cast<int>(sd_player.GetPlaylistSize());
        const int pages = std::max(1, (track_count + rows_per_page - 1) / rows_per_page);
        player_page_ = std::clamp(player_page_, 0, pages - 1);
        // Only the rows of this page are copied, not the whole library.
        const int first = player_page_ * rows_per_page;
        const auto page_tracks = sd_player.GetPlaylistPage(first, rows_per_page);
        lv_obj_clean(radio_list_panel_);
        if (page_tracks.empty()) {
            auto l = lv_label_create(radio_list_panel_); lv_label_set_text(l, Lang::Strings::UI_NO_TRACKS); lv_obj_set_style_text_font(l, &font_noto_sans_radio_16_4, 0); lv_obj_set_style_text_color(l, kMuted, 0);
            if (radio_page_label_) lv_label_set_text(radio_page_label_, "1 / 1");
            FinishMediaList("empty", "", nullptr, 0);
            return;
        }
        lv_obj_t* active_row = nullptr;
        int row_y = 0;
        for (int row = 0; row < rows_per_page; ++row) {
            const int index = player_page_ * rows_per_page + row;
            if (row >= static_cast<int>(page_tracks.size())) break;
            const std::string& track = page_tracks[row];
            const std::string display = TrackTwoLines(track, &font_noto_sans_radio_14_4, PanelWidth(156));
            const int row_h = RowHeight(display);
            auto card = lv_btn_create(radio_list_panel_); lv_obj_set_size(card, 168, row_h); lv_obj_set_pos(card, 0, row_y); row_y += row_h + 3;
            lv_obj_set_style_bg_color(card, kCard, 0); lv_obj_set_style_border_width(card, 0, 0); lv_obj_set_style_shadow_width(card, 0, 0); DisableScroll(card);
            lv_obj_set_style_pad_all(card, 0, 0);
            // Artist over title, each line cut to the row.
            auto name = lv_label_create(card);
            lv_label_set_text(name, display.c_str()); lv_obj_set_style_text_font(name, &font_noto_sans_radio_14_4, 0);
            lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_LEFT, 0);
            if (!active_path.empty() && track == active_path) {
                lv_obj_set_style_bg_color(card, kCardHi, 0);
                lv_obj_set_style_border_width(card, 2, 0);
                lv_obj_set_style_border_color(card, kAccent, 0);
                active_row = card;
            }
            lv_obj_set_width(name, 158); lv_label_set_long_mode(name, LV_LABEL_LONG_CLIP);
            lv_obj_align(name, LV_ALIGN_LEFT_MID, 4, 0);
            auto* item = new TrackItemData{this, index};
            lv_obj_add_event_cb(card, [](lv_event_t* e) {
                auto* item = static_cast<TrackItemData*>(lv_event_get_user_data(e));
                if (!item) return;
                if (lv_event_get_code(e) == LV_EVENT_DELETE) { if (item->timer) lv_timer_delete(item->timer); delete item; return; }
                if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
                    item->suppress_click = false;
                    if (!item->timer) { item->timer = lv_timer_create(TrackLongPressTimer, 2000, item); lv_timer_set_repeat_count(item->timer, 1); }
                } else if (lv_event_get_code(e) == LV_EVENT_PRESSING) {
                    // a finger that scrolls the list does not ask to delete the track
                    if (item->timer && lv_indev_get_scroll_obj(lv_indev_active())) { lv_timer_delete(item->timer); item->timer = nullptr; }
                } else if (lv_event_get_code(e) == LV_EVENT_RELEASED || lv_event_get_code(e) == LV_EVENT_PRESS_LOST) {
                    if (item->timer) { lv_timer_delete(item->timer); item->timer = nullptr; }
                } else if (lv_event_get_code(e) == LV_EVENT_CLICKED) {
                    if (item->suppress_click) {
                        item->suppress_click = false;
                        return;
                    }
                    const std::string path = SdMusicPlayer::GetInstance().GetPlaylistTrack(item->index);
                    if (path.empty()) return;
                    auto& sd = SdMusicPlayer::GetInstance(); sd.SetSelectedTrackIndex(item->index);
                    if (item->display && item->display->media_browser_mode_ == MediaBrowserMode::Generated) {
                        std::string error;
                        if (!MediaPlayer::GetInstance().PlayGenerated(path, error)) ESP_LOGW(TAG, "Generated playback rejected: %s", error.c_str());
                    } else MediaPlayer::GetInstance().PlaySd(item->index);
                }
            }, LV_EVENT_ALL, item);
        }
        if (radio_page_label_) lv_label_set_text_fmt(radio_page_label_, "%d / %d", player_page_ + 1, pages);
        FinishMediaList((media_browser_mode_ == MediaBrowserMode::Generated ? "gen" : "sd") + std::to_string(player_page_),
                        active_path, active_row, scroll);
        return;
    }
    const uint32_t catalog_generation = RadioStorage::GetInstance().GetCatalogGeneration();
    const bool reload_catalog = reload_radio_catalog || !radio_catalog_cache_loaded_ ||
                                catalog_generation != radio_catalog_cache_generation_;
    if (reload_catalog) {
        std::vector<RadioStationInfo> stations;
        if (RadioStorage::GetInstance().GetCatalog(stations)) {
            radio_catalog_cache_.clear();
            radio_catalog_cache_.reserve(stations.size());
            for (auto& station : stations) {
                radio_catalog_cache_.push_back({std::move(station.stationuuid),
                                                std::move(station.name)});
            }
            radio_catalog_cache_loaded_ = true;
            radio_catalog_cache_generation_ = catalog_generation;
            ESP_LOGI(TAG, "RADIO_UI_CATALOG_CACHE_REFRESH count=%d generation=%lu",
                     static_cast<int>(radio_catalog_cache_.size()),
                     static_cast<unsigned long>(catalog_generation));
        } else {
            // Keep the last good snapshot during transient SD/DMA failures.
            // On the first failed open, render an empty list but do not retry
            // for every page click; opening the tab again forces a retry.
            if (!radio_catalog_cache_loaded_) radio_catalog_cache_.clear();
            radio_catalog_cache_loaded_ = true;
            radio_catalog_cache_generation_ = catalog_generation;
            ESP_LOGW(TAG, "RADIO_UI_CATALOG_CACHE_READ_FAILED keeping_count=%d generation=%lu",
                     static_cast<int>(radio_catalog_cache_.size()),
                     static_cast<unsigned long>(catalog_generation));
        }
    }
    const auto& stations = radio_catalog_cache_;
    // Rows to show: every station, or only the favorites. The favorites file
    // is read once into a set (also used for the row stars), and the filtered
    // list is rebuilt only when the catalog, the favorites or the mode change.
    const uint64_t favorites_stamp = RadioStorage::GetInstance().GetFavoritesStamp();
    if (reload_catalog || !radio_visible_valid_ || favorites_stamp != radio_visible_favorites_stamp_ ||
        radio_catalog_cache_generation_ != radio_visible_generation_ ||
        radio_favorites_only_ != radio_visible_favorites_only_) {
        if (!radio_visible_valid_ || favorites_stamp != radio_visible_favorites_stamp_) {
            std::vector<RadioStationInfo> favorites;
            RadioStorage::GetInstance().GetFavorites(favorites);
            radio_favorite_uuids_.clear();
            radio_favorite_uuids_.reserve(favorites.size());
            for (auto& favorite : favorites) radio_favorite_uuids_.insert(std::move(favorite.stationuuid));
        }
        radio_visible_.clear();
        for (int i = 0; i < static_cast<int>(stations.size()); ++i) {
            if (!radio_favorites_only_ || radio_favorite_uuids_.count(stations[i].stationuuid))
                radio_visible_.push_back(i);
        }
        radio_visible_favorites_stamp_ = favorites_stamp;
        radio_visible_generation_ = radio_catalog_cache_generation_;
        radio_visible_favorites_only_ = radio_favorites_only_;
        radio_visible_valid_ = true;
    }
    const auto& visible = radio_visible_;
    // The station that is playing or paused, highlighted below.
    std::string playing_uuid;
    {
        RadioStationInfo parked;
        if (InternetRadioPlayer::GetInstance().IsActive())
            playing_uuid = InternetRadioPlayer::GetInstance().GetCurrentStation().stationuuid;
        else if (MediaPlayer::GetInstance().GetRadioStationPausedForVoice(parked) ||
                 MediaPlayer::GetInstance().GetRadioStationPausedByUser(parked))
            playing_uuid = parked.stationuuid;
    }
    constexpr int rows_per_page = 10;
    const int pages = std::max(1, (static_cast<int>(visible.size()) + rows_per_page - 1) / rows_per_page);
    radio_page_ = std::clamp(radio_page_, 0, pages - 1);
    lv_obj_clean(radio_list_panel_);
    if (visible.empty()) {
        auto l = lv_label_create(radio_list_panel_);
        lv_obj_set_style_text_font(l, &font_noto_sans_radio_16_4, 0);
        lv_label_set_text(l, radio_favorites_only_ ? Lang::Strings::UI_NO_FAVORITES : Lang::Strings::UI_NO_STATIONS);
        if (radio_page_label_) lv_label_set_text(radio_page_label_, "1 / 1");
        FinishMediaList("empty", "", nullptr, 0);
        return;
    }
    lv_obj_t* playing_row = nullptr;
    int row_y = 0;
    for (int row = 0; row < rows_per_page; ++row) {
        const int slot = radio_page_ * rows_per_page + row; if (slot >= static_cast<int>(visible.size())) break;
        const int i = visible[slot];
        const std::string display = SplitTwoLines(stations[i].name, &font_noto_sans_radio_14_4, PanelWidth(138));
        const int row_h = RowHeight(display);
        auto card = lv_btn_create(radio_list_panel_); lv_obj_set_size(card, 168, row_h); lv_obj_set_pos(card, 0, row_y); row_y += row_h + 3;
        lv_obj_set_style_bg_color(card, kCard, 0); lv_obj_set_style_border_width(card, 0, 0); lv_obj_set_style_shadow_width(card, 0, 0); DisableScroll(card);
        lv_obj_set_style_pad_all(card, 0, 0);
        const bool favorite = radio_favorite_uuids_.count(stations[i].stationuuid) != 0;
        auto star = lv_label_create(card);
        lv_label_set_text(star, "★");
        lv_obj_set_style_text_font(star, &font_noto_sans_symbols_star_20_4, 0);
        lv_obj_set_width(star, 16);
        lv_obj_set_style_text_align(star, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(star, LV_ALIGN_LEFT_MID, 1, 0);
        if (!favorite) lv_obj_add_flag(star, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(star, LV_OBJ_FLAG_CLICKABLE);
        // Long names go on two lines, broken at a separator or a word.
        auto name = lv_label_create(card);
        lv_label_set_text(name, display.c_str());
        lv_obj_set_style_text_font(name, &font_noto_sans_radio_14_4, 0);
        lv_obj_set_width(name, 140);
        lv_label_set_long_mode(name, LV_LABEL_LONG_CLIP);
        lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_align(name, LV_ALIGN_LEFT_MID, 20, 0);
        if (!playing_uuid.empty() && stations[i].stationuuid == playing_uuid) {
            lv_obj_set_style_bg_color(card, kCardHi, 0);
            lv_obj_set_style_border_width(card, 2, 0);
            lv_obj_set_style_border_color(card, kAccent, 0);
            playing_row = card;
        }
        auto* uuid = new std::string(stations[i].stationuuid); lv_obj_add_event_cb(card, [](lv_event_t* e) { auto* u = static_cast<std::string*>(lv_event_get_user_data(e)); if (lv_event_get_code(e) == LV_EVENT_DELETE) delete u; else if (lv_event_get_code(e) == LV_EVENT_CLICKED) { RadioBrowser::GetInstance().SetSelectedStationUuid(*u); const std::string station_uuid = *u; MediaPlayer::GetInstance().RunOnMediaTask([station_uuid]() { RadioBrowser::GetInstance().PlayStation("", "", station_uuid); }); } }, LV_EVENT_ALL, uuid);
    }
    if (radio_page_label_) lv_label_set_text_fmt(radio_page_label_, "%d / %d", radio_page_ + 1, pages);
    FinishMediaList((radio_favorites_only_ ? "favorites" : "radio") + std::to_string(radio_page_), playing_uuid,
                    playing_row, scroll);
}

void LcdDisplay::FinishMediaList(const std::string& key, const std::string& playing, lv_obj_t* playing_row,
                                 int32_t scroll) {
    const bool same = key == media_list_key_;
    lv_obj_update_layout(radio_list_panel_);
    lv_obj_scroll_to_y(radio_list_panel_, same ? scroll : 0, LV_ANIM_OFF);
    if (playing_row && (!same || playing != media_list_playing_)) lv_obj_scroll_to_view(playing_row, LV_ANIM_OFF);
    media_list_key_ = key;
    media_list_playing_ = playing;
}

#if CONFIG_FNK_AUDIUS_MUSIC
namespace {

// What a mood or a genre is called on the screen; the names not listed are shown as Audius writes them.
const char* AudiusShownName(const char* audius) {
    struct Name {
        const char* audius;
        const char* shown;
    };
    static const Name names[] = {
        {"Peaceful", Lang::Strings::UI_MOOD_PEACEFUL}, {"Easygoing", Lang::Strings::UI_MOOD_EASYGOING},
        {"Tender", Lang::Strings::UI_MOOD_TENDER}, {"Romantic", Lang::Strings::UI_MOOD_ROMANTIC},
        {"Sensual", Lang::Strings::UI_MOOD_SENSUAL}, {"Sentimental", Lang::Strings::UI_MOOD_SENTIMENTAL},
        {"Yearning", Lang::Strings::UI_MOOD_YEARNING}, {"Melancholy", Lang::Strings::UI_MOOD_MELANCHOLY},
        {"Brooding", Lang::Strings::UI_MOOD_BROODING}, {"Serious", Lang::Strings::UI_MOOD_SERIOUS},
        {"Sophisticated", Lang::Strings::UI_MOOD_SOPHISTICATED}, {"Cool", Lang::Strings::UI_MOOD_COOL},
        {"Upbeat", Lang::Strings::UI_MOOD_UPBEAT}, {"Excited", Lang::Strings::UI_MOOD_EXCITED},
        {"Energizing", Lang::Strings::UI_MOOD_ENERGIZING}, {"Empowering", Lang::Strings::UI_MOOD_EMPOWERING},
        {"Stirring", Lang::Strings::UI_MOOD_STIRRING}, {"Fiery", Lang::Strings::UI_MOOD_FIERY},
        {"Defiant", Lang::Strings::UI_MOOD_DEFIANT}, {"Gritty", Lang::Strings::UI_MOOD_GRITTY},
        {"Rowdy", Lang::Strings::UI_MOOD_ROWDY}, {"Aggressive", Lang::Strings::UI_MOOD_AGGRESSIVE},
        {"Pop", Lang::Strings::UI_GENRE_POP}, {"Rock", Lang::Strings::UI_GENRE_ROCK},
        {"Alternative", Lang::Strings::UI_GENRE_ALTERNATIVE}, {"Metal", Lang::Strings::UI_GENRE_METAL},
        {"Punk", Lang::Strings::UI_GENRE_PUNK}, {"Funk", Lang::Strings::UI_GENRE_FUNK},
        {"Jazz", Lang::Strings::UI_GENRE_JAZZ}, {"Blues", Lang::Strings::UI_GENRE_BLUES},
        {"Classical", Lang::Strings::UI_GENRE_CLASSICAL}, {"Acoustic", Lang::Strings::UI_GENRE_ACOUSTIC},
        {"Folk", Lang::Strings::UI_GENRE_FOLK}, {"Country", Lang::Strings::UI_GENRE_COUNTRY},
        {"Reggae", Lang::Strings::UI_GENRE_REGGAE}, {"Latin", Lang::Strings::UI_GENRE_LATIN},
        {"World", Lang::Strings::UI_GENRE_WORLD}, {"Soundtrack", Lang::Strings::UI_GENRE_SOUNDTRACK},
        {"Ambient", Lang::Strings::UI_GENRE_AMBIENT}, {"Devotional", Lang::Strings::UI_GENRE_DEVOTIONAL},
        {"Experimental", Lang::Strings::UI_GENRE_EXPERIMENTAL}, {"Kids", Lang::Strings::UI_GENRE_KIDS},
        {"Comedy", Lang::Strings::UI_GENRE_COMEDY}, {"Spoken Word", Lang::Strings::UI_GENRE_SPOKEN},
        {"Audiobooks", Lang::Strings::UI_GENRE_AUDIOBOOKS}, {"Podcasts", Lang::Strings::UI_GENRE_PODCASTS},
        {"Electronic", Lang::Strings::UI_GENRE_ELECTRONIC}, {"Techno", Lang::Strings::UI_GENRE_TECHNO},
        {"Trance", Lang::Strings::UI_GENRE_TRANCE}, {"Disco", Lang::Strings::UI_GENRE_DISCO}};
    for (const auto& name : names) {
        if (std::strcmp(name.audius, audius) == 0) return name.shown;
    }
    return audius;
}

// A button of the Audius controls: one line of Cyrillic text, cut when it does not fit.
lv_obj_t* AudiusButton(lv_obj_t* parent, const char* text, int x, int y, int w, int h) {
    auto* button = MakeButton(parent, text, w, h, kCard);
    lv_obj_set_pos(button, x, y);
    lv_obj_set_style_pad_all(button, 0, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_set_style_radius(button, 8, 0);
    auto* caption = lv_obj_get_child(button, 0);
    lv_obj_set_style_text_font(caption, &font_noto_sans_radio_14_4, 0);
    int32_t line = lv_font_get_line_height(&font_noto_sans_radio_14_4);
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    line = fnk_b_layout::PanelToLogicalHeight(line);  // the font is in panel pixels, the size below on the canvas
#endif
    lv_obj_set_width(caption, w - 2);
    lv_obj_set_height(caption, line);
    lv_label_set_long_mode(caption, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(caption, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(caption);
    return button;
}

#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
constexpr int kAudiusListTop = 103;
#else
constexpr int kAudiusListTop = 74;
#endif

void SetShown(lv_obj_t* object, bool shown) {
    if (shown) lv_obj_remove_flag(object, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
}

void SetChosen(lv_obj_t* button, bool chosen) {
    lv_obj_set_style_bg_color(button, chosen ? kAccent : kCard, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(button, 0), chosen ? kOnAccent : kText, 0);
}

}  // namespace

void LcdDisplay::CreateAudiusControls() {
    AudiusMusic::GetInstance().Start();
    audius_source_ = Settings("audius").GetBool("source", false);
    auto* side = media_list_side_;
    source_sd_button_ = AudiusButton(side, "SD", 6, 6, 50, 30);
    lv_obj_add_event_cb(source_sd_button_, [](lv_event_t* e) {
        static_cast<LcdDisplay*>(lv_event_get_user_data(e))->SelectPlayerSource(false);
    }, LV_EVENT_CLICKED, this);
    source_audius_button_ = AudiusButton(side, "Audius", 60, 6, 84, 30);
    lv_obj_add_event_cb(source_audius_button_, [](lv_event_t* e) {
        static_cast<LcdDisplay*>(lv_event_get_user_data(e))->SelectPlayerSource(true);
    }, LV_EVENT_CLICKED, this);
    audius_refresh_button_ = AudiusButton(side, MATERIAL_SYMBOLS_REFRESH, 148, 6, 34, 30);
    lv_obj_set_style_text_font(lv_obj_get_child(audius_refresh_button_, 0), &BUILTIN_ICON_FONT, 0);
    lv_obj_add_event_cb(audius_refresh_button_, [](lv_event_t* e) {
        AudiusMusic::GetInstance().Refresh();
        static_cast<LcdDisplay*>(lv_event_get_user_data(e))->RefreshRadioCatalogPage();
    }, LV_EVENT_CLICKED, this);
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    audius_mood_button_ = AudiusButton(side, Lang::Strings::UI_AUDIUS_MOOD, 6, 40, 176, 28);
#else
    audius_mood_button_ = AudiusButton(side, Lang::Strings::UI_AUDIUS_MOOD, 4, 40, 89, 30);
#endif
    lv_obj_add_event_cb(audius_mood_button_, [](lv_event_t* e) {
        static_cast<LcdDisplay*>(lv_event_get_user_data(e))->OpenAudiusPicker(true);
    }, LV_EVENT_CLICKED, this);
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    audius_genre_button_ = AudiusButton(side, Lang::Strings::UI_AUDIUS_GENRE, 6, 71, 176, 28);
#else
    audius_genre_button_ = AudiusButton(side, Lang::Strings::UI_AUDIUS_GENRE, 95, 40, 89, 30);
#endif
    lv_obj_add_event_cb(audius_genre_button_, [](lv_event_t* e) {
        static_cast<LcdDisplay*>(lv_event_get_user_data(e))->OpenAudiusPicker(false);
    }, LV_EVENT_CLICKED, this);
    for (auto* object : {source_sd_button_, source_audius_button_, audius_refresh_button_, audius_mood_button_,
                         audius_genre_button_}) {
        lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
    }
    // A swipe to the side turns the Audius list to the 10 tracks before or after.
    lv_obj_remove_flag(radio_list_panel_, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(radio_list_panel_, [](lv_event_t* e) {
        auto* display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
        auto* input = lv_indev_active();
        if (!display->AudiusListShown() || !input) return;
        const lv_dir_t direction = lv_indev_get_gesture_dir(input);
        if (direction != LV_DIR_LEFT && direction != LV_DIR_RIGHT) return;
        lv_indev_wait_release(input);  // the swipe does not play the row under the finger
        // The list is rebuilt by the service timer: not from inside the touch of one of its rows.
        AudiusMusic::GetInstance().ChangePage(direction == LV_DIR_LEFT ? 1 : -1);
    }, LV_EVENT_GESTURE, this);
}

// The head of the right panel: the title, or the SD | Audius switch of the player with the Audius buttons under it.
void LcdDisplay::ApplyAudiusLayout() {
    if (!source_sd_button_) return;
    const bool player = media_browser_mode_ == MediaBrowserMode::Player;
    const bool audius = AudiusListShown();
    SetShown(media_list_title_label_, !player);
    SetShown(source_sd_button_, player);
    SetShown(source_audius_button_, player);
    SetChosen(source_sd_button_, !audius_source_);
    SetChosen(source_audius_button_, audius_source_);
    for (auto* object : {audius_refresh_button_, audius_mood_button_, audius_genre_button_}) SetShown(object, audius);
    for (auto* object : {radio_page_label_, media_prev_page_button_, media_next_page_button_}) SetShown(object, !audius);
    if (audius != audius_layout_) {  // the Audius list reaches the bottom, below its buttons
        audius_layout_ = audius;
        lv_obj_set_pos(radio_list_panel_, 6, audius ? kAudiusListTop : 40);
        lv_obj_set_size(radio_list_panel_, 178, audius ? 270 - kAudiusListTop : 190);
    }
    if (!audius) CloseAudiusPicker();
}

void LcdDisplay::RefreshAudiusList() {
    auto& audius = AudiusMusic::GetInstance();
    const auto snapshot = audius.GetSnapshot();
    audius_shown_revision_ = snapshot.revision;
    lv_label_set_text(lv_obj_get_child(audius_mood_button_, 0),
                      snapshot.mood.empty() ? Lang::Strings::UI_AUDIUS_MOOD : AudiusShownName(snapshot.mood.c_str()));
    lv_label_set_text(lv_obj_get_child(audius_genre_button_, 0),
                      snapshot.genre.empty() ? Lang::Strings::UI_AUDIUS_GENRE : AudiusShownName(snapshot.genre.c_str()));
    SetChosen(audius_refresh_button_, snapshot.loading);

    // The Audius track that is playing or paused, framed below.
    std::string playing;
    RadioStationInfo station;
    auto& radio = InternetRadioPlayer::GetInstance();
    auto& media = MediaPlayer::GetInstance();
    if (radio.IsActive()) station = radio.GetCurrentStation();
    else if (!media.GetRadioStationPausedForVoice(station)) media.GetRadioStationPausedByUser(station);
    if (AudiusMusic::IsAudiusTrack(station)) playing = station.url_resolved;

    const int32_t scroll = lv_obj_get_scroll_y(radio_list_panel_);
    lv_obj_clean(radio_list_panel_);
    audius_ids_.clear();
    std::string key = "audius";
    lv_obj_t* playing_row = nullptr;
    int row_y = 0;
    if (snapshot.unavailable) {
        // Three tracks in a row did not play (the stream server did not answer).
        // Stays until the next try: a track started by hand or voice, or a tap here.
        key += "|unavailable";
        auto* note = lv_label_create(radio_list_panel_);
        lv_obj_set_width(note, 164);
        lv_obj_set_pos(note, 2, row_y);
        lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_font(note, &font_noto_sans_radio_14_4, 0);
        lv_obj_set_style_text_color(note, lv_color_hex(0xF87171), 0);
        lv_label_set_text(note, Lang::Strings::UI_AUDIUS_UNAVAILABLE);
        lv_obj_add_flag(note, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(note, [](lv_event_t*) { AudiusMusic::GetInstance().PlayCurrent(); }, LV_EVENT_CLICKED,
                            nullptr);
        lv_obj_update_layout(note);
        row_y += lv_obj_get_height(note) + 6;
    }
    for (const auto& track : snapshot.tracks) {
        const int row = static_cast<int>(audius_ids_.size());
        audius_ids_.push_back(track.id);
        key += '|' + track.id;
        std::string text = FitLine(track.title, &font_noto_sans_radio_14_4, PanelWidth(156));
        if (!track.artist.empty())
            text = FitLine(track.artist, &font_noto_sans_radio_14_4, PanelWidth(156)) + "\n" + text;
        const int row_h = RowHeight(text);
        auto* card = lv_btn_create(radio_list_panel_);
        lv_obj_set_size(card, 168, row_h);
        lv_obj_set_pos(card, 0, row_y);
        row_y += row_h + 3;
        lv_obj_set_style_bg_color(card, kCard, 0);
        lv_obj_set_style_shadow_width(card, 0, 0);
        lv_obj_set_style_border_width(card, 0, 0);
        DisableScroll(card);
        lv_obj_set_style_pad_all(card, 0, 0);
        auto* name = lv_label_create(card);
        lv_label_set_text(name, text.c_str());
        lv_obj_set_style_text_font(name, &font_noto_sans_radio_14_4, 0);
        lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_width(name, 158);
        lv_label_set_long_mode(name, LV_LABEL_LONG_CLIP);
        lv_obj_align(name, LV_ALIGN_LEFT_MID, 4, 0);
        if (!playing.empty() && AudiusMusic::StreamUrl(track.id) == playing) {
            lv_obj_set_style_bg_color(card, kCardHi, 0);
            lv_obj_set_style_border_width(card, 2, 0);
            lv_obj_set_style_border_color(card, kAccent, 0);
            playing_row = card;
        }
        lv_obj_set_user_data(card, reinterpret_cast<void*>(static_cast<intptr_t>(row)));
        lv_obj_add_event_cb(card, [](lv_event_t* e) {
            auto* display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
            const auto index = reinterpret_cast<intptr_t>(lv_obj_get_user_data(lv_event_get_current_target_obj(e)));
            if (index >= 0 && index < static_cast<intptr_t>(display->audius_ids_.size()))
                AudiusMusic::GetInstance().PlayId(display->audius_ids_[index]);
        }, LV_EVENT_CLICKED, this);
    }
    if (snapshot.tracks.empty()) {
        auto* note = lv_label_create(radio_list_panel_);
        lv_obj_set_width(note, 160);
        lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_font(note, &font_noto_sans_radio_14_4, 0);
        lv_obj_set_style_text_color(note, kMuted, 0);
        lv_label_set_text(note, snapshot.loading  ? Lang::Strings::UI_AUDIUS_LOADING
                                : snapshot.failed ? Lang::Strings::UI_AUDIUS_FAILED
                                                  : Lang::Strings::UI_AUDIUS_EMPTY);
        if (snapshot.failed) {
            lv_obj_add_flag(note, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(note, [](lv_event_t*) { AudiusMusic::GetInstance().Refresh(); }, LV_EVENT_CLICKED, nullptr);
        }
    }
    FinishMediaList(key, playing, playing_row, scroll);
}

void LcdDisplay::SelectPlayerSource(bool audius) {
    if (audius == audius_source_) return;
    audius_source_ = audius;
    Settings("audius", true).SetBool("source", audius);
    if (audius) {
        AudiusMusic::GetInstance().EnsureLoaded();
    } else {
        std::string error;
        if (!MediaPlayer::GetInstance().PrepareSdPlaylist(error))
            ESP_LOGW(TAG, "SD browser rejected: %s", error.c_str());
    }
    RefreshRadioCatalogPage();
    UpdateServiceIndicators();
}

void LcdDisplay::OpenAudiusPicker(bool moods) {
    CloseAudiusPicker();
    audius_picking_mood_ = moods;
    const auto snapshot = AudiusMusic::GetInstance().GetSnapshot();
    audius_picker_ = lv_obj_create(media_list_side_);
    lv_obj_set_pos(audius_picker_, 0, 0);
    lv_obj_set_size(audius_picker_, 188, 276);
    lv_obj_set_style_bg_color(audius_picker_, kPanel2, 0);
    lv_obj_set_style_bg_opa(audius_picker_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(audius_picker_, 0, 0);
    lv_obj_set_style_pad_all(audius_picker_, 0, 0);
    DisableScroll(audius_picker_);

    auto* title = lv_label_create(audius_picker_);
    lv_label_set_text(title, moods ? Lang::Strings::UI_AUDIUS_MOOD : Lang::Strings::UI_AUDIUS_GENRE);
    lv_obj_set_style_text_font(title, &font_noto_sans_radio_14_4, 0);
    lv_obj_set_style_text_color(title, kText, 0);
    lv_obj_set_pos(title, 10, 12);
    auto* close = AudiusButton(audius_picker_, MATERIAL_SYMBOLS_CLOSE, 148, 6, 34, 30);
    lv_obj_set_style_text_font(lv_obj_get_child(close, 0), &BUILTIN_ICON_FONT, 0);
    lv_obj_add_event_cb(close, [](lv_event_t* e) {
        static_cast<LcdDisplay*>(lv_event_get_user_data(e))->CloseAudiusPicker();
    }, LV_EVENT_CLICKED, this);

    auto* list = lv_obj_create(audius_picker_);
    lv_obj_set_pos(list, 6, 42);
    lv_obj_set_size(list, 178, 228);
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(list, 0, 0);
    lv_obj_set_style_pad_all(list, 0, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_width(list, 3, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(list, kAccent, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(list, LV_OPA_70, LV_PART_SCROLLBAR);

    const auto& names = moods ? AudiusMusic::Moods() : AudiusMusic::Genres();
    const std::string& chosen = moods ? snapshot.mood : snapshot.genre;
    lv_obj_t* chosen_item = nullptr;
    const int count = static_cast<int>(names.size());
    for (int index = 0; index <= count; ++index) {  // 0: any
        const char* shown = index > 0 ? AudiusShownName(names[index - 1])
                            : moods   ? Lang::Strings::UI_AUDIUS_ANY_MOOD
                                      : Lang::Strings::UI_AUDIUS_ANY_GENRE;
        auto* item = AudiusButton(list, shown, 0, index * 38, 168, 34);
        if (index == 0 ? chosen.empty() : chosen == names[index - 1]) {
            SetChosen(item, true);
            chosen_item = item;
        }
        lv_obj_set_user_data(item, reinterpret_cast<void*>(static_cast<intptr_t>(index)));
        lv_obj_add_event_cb(item, [](lv_event_t* e) {
            auto* display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
            const auto picked = reinterpret_cast<intptr_t>(lv_obj_get_user_data(lv_event_get_current_target_obj(e)));
            auto& audius = AudiusMusic::GetInstance();
            const auto current = audius.GetSnapshot();
            const bool mood = display->audius_picking_mood_;
            const auto& list_of_names = mood ? AudiusMusic::Moods() : AudiusMusic::Genres();
            if (picked >= 0 && picked <= static_cast<intptr_t>(list_of_names.size())) {
                const std::string name = picked == 0 ? "" : list_of_names[picked - 1];
                audius.SetFilter(mood ? name : current.mood, mood ? current.genre : name);
            }
            display->CloseAudiusPicker();
            display->RefreshRadioCatalogPage();
        }, LV_EVENT_CLICKED, this);
    }
    // Whose music this is and under which terms: after the last choice.
    auto* terms = lv_label_create(list);
    lv_label_set_text(terms, "Audius terms:\naudius.co/legal/\napi-terms\naudius.co/legal/\nprivacy-policy");
    lv_obj_set_style_text_font(terms, &font_noto_sans_radio_14_4, 0);
    lv_obj_set_style_text_color(terms, kMuted, 0);
    lv_obj_set_style_text_align(terms, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(terms, 168);
    lv_obj_set_pos(terms, 0, (count + 1) * 38 + 6);
    if (chosen_item) {
        lv_obj_update_layout(list);
        lv_obj_scroll_to_view(chosen_item, LV_ANIM_OFF);
    }
}

void LcdDisplay::CloseAudiusPicker() {
    if (!audius_picker_) return;
    lv_obj_add_flag(audius_picker_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_delete_async(audius_picker_);  // it may be closed by one of its own buttons
    audius_picker_ = nullptr;
}
#endif  // CONFIG_FNK_AUDIUS_MUSIC

void LcdDisplay::SetPreviewImage(std::unique_ptr<LvglImage> image) {
    DisplayLockGuard lock(this);
    if (preview_image_ == nullptr) {
        ESP_LOGE(TAG, "Preview image is not initialized");
        return;
    }

    if (image == nullptr) {
        esp_timer_stop(preview_timer_);
        lv_obj_remove_flag(emoji_box_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(preview_image_, LV_OBJ_FLAG_HIDDEN);
        preview_image_cached_.reset();
        if (gif_controller_) {
            gif_controller_->Start();
        }
        return;
    }

    preview_image_cached_ = std::move(image);
    auto img_dsc = preview_image_cached_->image_dsc();
    lv_image_set_src(preview_image_, img_dsc);
    if (img_dsc->header.w > 0 && img_dsc->header.h > 0) {
        // zoom factor 0.5
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
        lv_image_set_scale(preview_image_, 128 * width_ / img_dsc->header.w);
#else
        lv_image_set_scale(preview_image_, 128 * GetLayoutWidth() / img_dsc->header.w);
#endif
    }

    // Hide emoji_box_
    if (gif_controller_) {
        gif_controller_->Stop();
    }
    lv_obj_add_flag(emoji_box_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(preview_image_, LV_OBJ_FLAG_HIDDEN);
    esp_timer_stop(preview_timer_);
    ESP_ERROR_CHECK(esp_timer_start_once(preview_timer_, PREVIEW_IMAGE_DURATION_MS * 1000));
}

void LcdDisplay::SetChatMessage(const char* role, const char* content) {
    if (!setup_ui_called_) {
        ESP_LOGW(TAG, "SetChatMessage('%s', '%s') called before SetupUI() - message will be lost!",
                 role, content);
    }
    DisplayLockGuard lock(this);
    if (chat_message_label_ == nullptr) {
        if (setup_ui_called_) {
            ESP_LOGW(TAG,
                     "SetChatMessage('%s', '%s') failed: chat_message_label_ is nullptr (SetupUI() "
                     "was called but label not created)",
                     role, content);
        }
        return;
    }
    lv_anim_delete(chat_message_label_, nullptr);
    lv_label_set_text(chat_message_label_, content);
    // Show bottom_bar_ only when there is content (and subtitle is not globally hidden)
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    if (bottom_bar_ != nullptr) {
        if (content == nullptr || content[0] == '\0' || hide_subtitle_) {
            lv_obj_add_flag(bottom_bar_, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(bottom_bar_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(bottom_bar_);
        }
    }
#else
    if (bottom_bar_ != nullptr) {
        if (content == nullptr || content[0] == '\0') {
            lv_obj_add_flag(bottom_bar_, LV_OBJ_FLAG_HIDDEN);
        } else if (!hide_subtitle_) {
            lv_obj_remove_flag(bottom_bar_, LV_OBJ_FLAG_HIDDEN);
        }
    }
#endif
#if CONFIG_USE_MULTILINE_CHAT_MESSAGE
    // Re-align bottom_bar_ after text change so it stays anchored to the bottom
    // as its height adapts to the wrapped content.
    if (bottom_bar_ != nullptr) {
        lv_obj_align(bottom_bar_, LV_ALIGN_BOTTOM_LEFT, 0, -4);
    }
#endif
}

void LcdDisplay::ClearChatMessages() {
    DisplayLockGuard lock(this);
    // In non-wechat mode, just clear the chat message label and hide the bar
    if (chat_message_label_ != nullptr) {
        lv_label_set_text(chat_message_label_, "");
    }
    if (bottom_bar_ != nullptr) {
        lv_obj_add_flag(bottom_bar_, LV_OBJ_FLAG_HIDDEN);
    }
}
#endif

void LcdDisplay::SetEmotion(const char* emotion) {
    if (!setup_ui_called_) {
        ESP_LOGW(TAG, "SetEmotion('%s') called before SetupUI() - emotion will not be displayed!",
                 emotion);
    }
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    if (anime_face_root_ != nullptr) {
        if (emotion == nullptr) {
            ESP_LOGI(TAG, "ANIME_EMOTION_EXTERNAL_IGNORED name=null");
            return;
        }
        DisplayLockGuard lock(this);
        if (std::strcmp(emotion, "winking") == 0 ||
            std::strcmp(emotion, "wink") == 0) {
            anime_face_.PlayWink(false, 500);
        } else if (std::strcmp(emotion, "neutral") == 0 ||
                   std::strcmp(emotion, "idle") == 0 ||
                   std::strcmp(emotion, "default") == 0 ||
                   std::strcmp(emotion, "normal") == 0 ||
                   std::strcmp(emotion, "robot_2") == 0) {
            anime_face_.SetEmotion(AnimeFace::FaceEmotion::Neutral);
        } else if (std::strcmp(emotion, "happy") == 0 ||
                   std::strcmp(emotion, "joyful") == 0 ||
                   std::strcmp(emotion, "delighted") == 0 ||
                   std::strcmp(emotion, "cheerful") == 0 ||
                   std::strcmp(emotion, "joy") == 0 ||
                   std::strcmp(emotion, "smile") == 0 ||
                   std::strcmp(emotion, "funny") == 0) {
            anime_face_.SetEmotion(AnimeFace::FaceEmotion::Happy);
        } else if (std::strcmp(emotion, "laughing") == 0 ||
                   std::strcmp(emotion, "laugh") == 0) {
            anime_face_.SetEmotion(AnimeFace::FaceEmotion::Laughing);
        } else if (std::strcmp(emotion, "love") == 0 ||
                   std::strcmp(emotion, "affectionate") == 0 ||
                   std::strcmp(emotion, "affection") == 0 ||
                   std::strcmp(emotion, "romantic") == 0) {
            anime_face_.SetEmotion(AnimeFace::FaceEmotion::Love);
        } else if (std::strcmp(emotion, "sad") == 0 ||
                   std::strcmp(emotion, "sorrowful") == 0 ||
                   std::strcmp(emotion, "unhappy") == 0) {
            anime_face_.SetEmotion(AnimeFace::FaceEmotion::Sad);
        } else if (std::strcmp(emotion, "crying") == 0 ||
                   std::strcmp(emotion, "cry") == 0 ||
                   std::strcmp(emotion, "sobbing") == 0 ||
                   std::strcmp(emotion, "teary") == 0 ||
                   std::strcmp(emotion, "tearful") == 0) {
            anime_face_.SetEmotion(AnimeFace::FaceEmotion::Crying);
        } else if (std::strcmp(emotion, "worried") == 0 ||
                   std::strcmp(emotion, "anxious") == 0 ||
                   std::strcmp(emotion, "concerned") == 0) {
            anime_face_.SetEmotion(AnimeFace::FaceEmotion::Worried);
        } else if (std::strcmp(emotion, "scared") == 0 ||
                   std::strcmp(emotion, "fear") == 0 ||
                   std::strcmp(emotion, "afraid") == 0 ||
                   std::strcmp(emotion, "fearful") == 0 ||
                   std::strcmp(emotion, "panicked") == 0) {
            anime_face_.SetEmotion(AnimeFace::FaceEmotion::Scared);
        } else if (std::strcmp(emotion, "nervous") == 0 ||
                   std::strcmp(emotion, "uneasy") == 0 ||
                   std::strcmp(emotion, "nervousness") == 0) {
            anime_face_.SetEmotion(AnimeFace::FaceEmotion::Nervous);
        } else if (std::strcmp(emotion, "focused") == 0 ||
                   std::strcmp(emotion, "serious") == 0 ||
                   std::strcmp(emotion, "concentrated") == 0 ||
                   std::strcmp(emotion, "concentration") == 0) {
            anime_face_.SetEmotion(AnimeFace::FaceEmotion::Focused);
        } else if (std::strcmp(emotion, "confused") == 0 ||
                   std::strcmp(emotion, "uncertain") == 0 ||
                   std::strcmp(emotion, "puzzled") == 0 ||
                   std::strcmp(emotion, "puzzlement") == 0) {
            anime_face_.SetEmotion(AnimeFace::FaceEmotion::Confused);
        } else if (std::strcmp(emotion, "shy") == 0 ||
                   std::strcmp(emotion, "embarrassed") == 0 ||
                   std::strcmp(emotion, "bashful") == 0) {
            anime_face_.SetEmotion(AnimeFace::FaceEmotion::Shy);
        } else if (std::strcmp(emotion, "exhausted") == 0 ||
                   std::strcmp(emotion, "weary") == 0) {
            anime_face_.SetEmotion(AnimeFace::FaceEmotion::Exhausted);
        } else if (std::strcmp(emotion, "playful") == 0 ||
                   std::strcmp(emotion, "teasing") == 0 ||
                   std::strcmp(emotion, "mischievous") == 0) {
            anime_face_.SetEmotion(AnimeFace::FaceEmotion::Playful);
        } else if (std::strcmp(emotion, "yawn") == 0 ||
                   std::strcmp(emotion, "yawning") == 0) {
            anime_face_.SetEmotion(AnimeFace::FaceEmotion::Yawn);
        } else if (std::strcmp(emotion, "angry") == 0 ||
                   std::strcmp(emotion, "annoyed") == 0 ||
                   std::strcmp(emotion, "frustrated") == 0 ||
                   std::strcmp(emotion, "mad") == 0 ||
                   std::strcmp(emotion, "rage") == 0 ||
                   std::strcmp(emotion, "irritated") == 0) {
            anime_face_.SetEmotion(AnimeFace::FaceEmotion::Angry);
        } else if (std::strcmp(emotion, "surprised") == 0 ||
                   std::strcmp(emotion, "surprise") == 0 ||
                   std::strcmp(emotion, "shocked") == 0 ||
                   std::strcmp(emotion, "astonished") == 0 ||
                   std::strcmp(emotion, "amazed") == 0) {
            anime_face_.SetEmotion(AnimeFace::FaceEmotion::Surprised);
        } else if (std::strcmp(emotion, "sleepy") == 0 ||
                   std::strcmp(emotion, "tired") == 0 ||
                   std::strcmp(emotion, "drowsy") == 0) {
            anime_face_.SetEmotion(AnimeFace::FaceEmotion::Sleepy);
        } else {
            ESP_LOGI(TAG, "ANIME_EMOTION_EXTERNAL_IGNORED name=%s", emotion);
        }
        return;
    }
#endif
    if (emoji_image_ == nullptr) {
        if (setup_ui_called_) {
            ESP_LOGW(TAG,
                     "SetEmotion('%s') failed: emoji_image_ is nullptr (SetupUI() was called but "
                     "emoji image not created)",
                     emotion);
        }
        return;
    }

    auto emoji_collection = static_cast<LvglTheme*>(current_theme_)->emoji_collection();
    auto image = emoji_collection != nullptr ? emoji_collection->GetEmojiImage(emotion) : nullptr;
    if (image == nullptr) {
        auto lvgl_theme = static_cast<LvglTheme*>(current_theme_);
        const char* utf8 = noto_emoji_get_utf8(emotion);
        const lv_font_t* emotion_font = lvgl_theme->emoji_font()->font();
        if (utf8 == nullptr) {
            utf8 = material_symbols_get_utf8(emotion);
            emotion_font = lvgl_theme->large_icon_font()->font();
        }
        if (utf8 != nullptr && emoji_label_ != nullptr) {
            DisplayLockGuard lock(this);
            if (gif_controller_) {
                gif_controller_->Stop();
                gif_controller_.reset();
            }
            lv_obj_set_style_text_font(emoji_label_, emotion_font, 0);
            lv_label_set_text(emoji_label_, utf8);
            lv_obj_add_flag(emoji_image_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(emoji_label_, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }

    DisplayLockGuard lock(this);
    // Stop any running GIF animation in the same lock scope as setting new image
    // to prevent LVGL from accessing freed image data between operations
    if (gif_controller_) {
        gif_controller_->Stop();
        gif_controller_.reset();
    }
    if (image->IsGif()) {
        // Create new GIF controller
        gif_controller_ = std::make_unique<LvglGif>(image->image_dsc());

        if (gif_controller_->IsLoaded()) {
            // Set up frame update callback
            gif_controller_->SetFrameCallback(
                [this]() { lv_image_set_src(emoji_image_, gif_controller_->image_dsc()); });

            // Set initial frame and start animation
            lv_image_set_src(emoji_image_, gif_controller_->image_dsc());
            gif_controller_->Start();

            // Show GIF, hide others
            lv_obj_add_flag(emoji_label_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(emoji_image_, LV_OBJ_FLAG_HIDDEN);
        } else {
            ESP_LOGE(TAG, "Failed to load GIF for emotion: %s", emotion);
            gif_controller_.reset();
        }
    } else {
        lv_image_set_src(emoji_image_, image->image_dsc());
        lv_obj_add_flag(emoji_label_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(emoji_image_, LV_OBJ_FLAG_HIDDEN);
    }

#if CONFIG_USE_WECHAT_MESSAGE_STYLE
    // In WeChat message style, if emotion is neutral, don't display it
    uint32_t child_count = lv_obj_get_child_cnt(content_);
    if (strcmp(emotion, "neutral") == 0 && child_count > 0) {
        // Stop GIF animation if running
        if (gif_controller_) {
            gif_controller_->Stop();
            gif_controller_.reset();
        }

        lv_obj_add_flag(emoji_image_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(emoji_label_, LV_OBJ_FLAG_HIDDEN);
    }
#endif
}

#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
void LcdDisplay::UpdateAnimeFaceAnimation() {
    if (!anime_face_.IsInitialized()) return;
    const uint32_t now_ms = lv_tick_get();
    const auto state = Application::GetInstance().GetDeviceState();
    AnimeFace::ApplicationState face_state = AnimeFace::ApplicationState::Idle;
    switch (state) {
    case kDeviceStateListening:
        face_state = AnimeFace::ApplicationState::Listening;
        break;
    case kDeviceStateConnecting:
    case kDeviceStateActivating:
        face_state = AnimeFace::ApplicationState::Thinking;
        break;
    case kDeviceStateSpeaking:
        face_state = AnimeFace::ApplicationState::Speaking;
        break;
    default:
        break;
    }
    // Keep state transitions on the 30 Hz animation cadence so a fresh PCM
    // frame can open the mouth without waiting for the slower service timer.
    anime_face_.SetApplicationState(face_state);
    const uint8_t speech_level = state == kDeviceStateSpeaking
                                     ? Application::GetInstance().GetAudioService().GetAiSpeechLevel()
                                     : 0;
    anime_face_.SetSpeechLevel(speech_level, now_ms);
    // Behaviour inputs: how long nobody touched the screen (it gets sleepy)
    // and whether music plays (a good mood, beats).
    anime_face_.SetIdleSeconds(lv_display_get_inactive_time(display_) / 1000U);
    if (now_ms - face_music_check_ms_ >= 300) {
        face_music_check_ms_ = now_ms;
        // Only music counts: a local track or a song online, not a radio
        // station (it may be the news), not a pause.
        auto& radio = InternetRadioPlayer::GetInstance();
        face_music_playing_ = SdMusicPlayer::GetInstance().IsPlaying() ||
                              (radio.IsPlaying() && radio.GetCurrentStation().online_track);
    }
    anime_face_.SetMusicPlaying(face_music_playing_);
    UpdateFaceMusicFeed(now_ms);
    // Hidden behind another tab or under the settings menu: nothing to
    // draw, keep the CPU for the rest.
    if (anime_face_.Root() != nullptr && !lv_obj_is_visible(anime_face_.Root())) return;
    if (settings_root_ != nullptr && !lv_obj_has_flag(settings_root_, LV_OBJ_FLAG_HIDDEN)) return;
    anime_face_.Update(now_ms);
}

// The spectrum runs for the face only while music plays and the face is on
// screen (not under the screensaver); a bass jump above its average is a beat.
void LcdDisplay::UpdateFaceMusicFeed(uint32_t now_ms) {
    const bool wanted = face_music_playing_ && !saver_active_ && anime_face_.Root() != nullptr &&
                        lv_obj_is_visible(anime_face_.Root());
    if (wanted != face_spectrum_on_) {
        face_spectrum_on_ = wanted;
        SpectrumAnalyzer::GetInstance().SetFaceEnabled(wanted);
        face_bass_average_ = face_bass_previous_ = 0.0f;
    }
    if (!wanted) return;
    std::array<float, SpectrumAnalyzer::kBands> bands{};
    if (!SpectrumAnalyzer::GetInstance().ReadBands(bands)) return;
    const float bass = (bands[0] + bands[1] + bands[2]) * (100.0f / 3.0f);  // ~60..250 Hz
    face_bass_average_ += (bass - face_bass_average_) * 0.05f;
    const bool beat = bass > std::max(22.0f, face_bass_average_ * 1.4f) && bass - face_bass_previous_ > 5.0f &&
                      now_ms - face_last_beat_ms_ > 240;
    face_bass_previous_ = bass;
    if (beat) {
        face_last_beat_ms_ = now_ms;
        anime_face_.OnMusicBeat(now_ms, static_cast<uint8_t>(std::min(100.0f, bass)));
    }
}

#endif

void LcdDisplay::PlayReaction(FaceReaction reaction, FaceReactionSource source) {
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    if (!anime_face_.IsInitialized()) return;
    anime_face_.PlayReaction(reaction, source);
    return;
#else
    (void)reaction;
    (void)source;
#endif
}

void LcdDisplay::SetTheme(Theme* theme) {
    DisplayLockGuard lock(this);

    auto lvgl_theme = static_cast<LvglTheme*>(theme);

    // Get the active screen
    lv_obj_t* screen = lv_screen_active();

    // Set font
    auto text_font = lvgl_theme->text_font()->font();
    auto icon_font = lvgl_theme->icon_font()->font();
    auto large_icon_font = lvgl_theme->large_icon_font()->font();


    if (text_font->line_height >= 40) {
        lv_obj_set_style_text_font(mute_label_, large_icon_font, 0);
        lv_obj_set_style_text_font(battery_label_, large_icon_font, 0);
        lv_obj_set_style_text_font(network_label_, large_icon_font, 0);
    } else {
        lv_obj_set_style_text_font(mute_label_, icon_font, 0);
        lv_obj_set_style_text_font(battery_label_, icon_font, 0);
        lv_obj_set_style_text_font(network_label_, icon_font, 0);
    }

    // Set parent text color
    lv_obj_set_style_text_font(screen, text_font, 0);
    lv_obj_set_style_text_color(screen, lvgl_theme->text_color(), 0);

    // Set background image
    if (lvgl_theme->background_image() != nullptr) {
        lv_obj_set_style_bg_image_src(container_, lvgl_theme->background_image()->image_dsc(), 0);
    } else {
        lv_obj_set_style_bg_image_src(container_, nullptr, 0);
        lv_obj_set_style_bg_color(container_, lvgl_theme->background_color(), 0);
    }

    // Update top bar background color with 50% opacity
    if (top_bar_ != nullptr) {
        lv_obj_set_style_bg_opa(top_bar_, LV_OPA_50, 0);
        lv_obj_set_style_bg_color(top_bar_, lvgl_theme->background_color(), 0);
    }

    // Update status bar elements
    lv_obj_set_style_text_color(network_label_, lvgl_theme->text_color(), 0);
    lv_obj_set_style_text_color(status_label_, lvgl_theme->text_color(), 0);
    lv_obj_set_style_text_color(notification_label_, lvgl_theme->text_color(), 0);
    lv_obj_set_style_text_color(mute_label_, lvgl_theme->text_color(), 0);
    lv_obj_set_style_text_color(battery_label_, lvgl_theme->text_color(), 0);
    lv_obj_set_style_text_color(emoji_label_, lvgl_theme->text_color(), 0);

    // If we have the chat message style, update all message bubbles
#if CONFIG_USE_WECHAT_MESSAGE_STYLE
    // Set content background opacity
    lv_obj_set_style_bg_opa(content_, LV_OPA_TRANSP, 0);

    // Iterate through all children of content (message containers or bubbles)
    uint32_t child_count = lv_obj_get_child_cnt(content_);
    for (uint32_t i = 0; i < child_count; i++) {
        lv_obj_t* obj = lv_obj_get_child(content_, i);
        if (obj == nullptr)
            continue;

        lv_obj_t* bubble = nullptr;

        // Check if this object is a container or bubble
        // If it's a container (user or system message), get its child as bubble
        // If it's a bubble (assistant message), use it directly
        if (lv_obj_get_child_cnt(obj) > 0) {
            // Might be a container, check if it's a user or system message container
            // User and system message containers are transparent
            lv_opa_t bg_opa = lv_obj_get_style_bg_opa(obj, LV_PART_MAIN);
            if (bg_opa == LV_OPA_TRANSP) {
                // This is a user or system message container
                bubble = lv_obj_get_child(obj, 0);
            } else {
                // This might be an assistant message bubble itself
                bubble = obj;
            }
        } else {
            // No child elements, might be other UI elements, skip
            continue;
        }

        if (bubble == nullptr)
            continue;

        // Use saved user data to identify bubble type
        void* bubble_type_ptr = lv_obj_get_user_data(bubble);
        if (bubble_type_ptr != nullptr) {
            const char* bubble_type = static_cast<const char*>(bubble_type_ptr);

            // Apply correct color based on bubble type
            if (strcmp(bubble_type, "user") == 0) {
                lv_obj_set_style_bg_color(bubble, lvgl_theme->user_bubble_color(), 0);
            } else if (strcmp(bubble_type, "assistant") == 0) {
                lv_obj_set_style_bg_color(bubble, lvgl_theme->assistant_bubble_color(), 0);
            } else if (strcmp(bubble_type, "system") == 0) {
                lv_obj_set_style_bg_color(bubble, lvgl_theme->system_bubble_color(), 0);
            } else if (strcmp(bubble_type, "image") == 0) {
                lv_obj_set_style_bg_color(bubble, lvgl_theme->system_bubble_color(), 0);
            }

            // Update border color
            lv_obj_set_style_border_color(bubble, lvgl_theme->border_color(), 0);

            // Update text color for the message
            if (lv_obj_get_child_cnt(bubble) > 0) {
                lv_obj_t* text = lv_obj_get_child(bubble, 0);
                if (text != nullptr) {
                    // Set text color based on bubble type
                    if (strcmp(bubble_type, "system") == 0) {
                        lv_obj_set_style_text_color(text, lvgl_theme->system_text_color(), 0);
                    } else {
                        lv_obj_set_style_text_color(text, lvgl_theme->text_color(), 0);
                    }
                }
            }
        } else {
            ESP_LOGW(TAG, "child[%lu] Bubble type is not found", i);
        }
    }
#else
    // Simple UI mode - just update the main chat message
    if (chat_message_label_ != nullptr) {
        lv_obj_set_style_text_color(chat_message_label_, lvgl_theme->text_color(), 0);
    }

    if (emoji_label_ != nullptr) {
        lv_obj_set_style_text_color(emoji_label_, lvgl_theme->text_color(), 0);
    }

#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    // Keep the AnimeFace subtitle strip opaque and black across theme changes.
    if (chat_message_label_ != nullptr) {
        lv_obj_set_style_text_color(chat_message_label_, lv_color_white(), 0);
    }
    if (bottom_bar_ != nullptr) {
        lv_obj_set_style_bg_opa(bottom_bar_, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(bottom_bar_, lv_color_black(), 0);
        lv_obj_set_style_border_width(bottom_bar_, 1, 0);
        lv_obj_set_style_border_color(bottom_bar_, lv_color_black(), 0);
    }
#else
    // Update bottom bar background color with 50% opacity
    if (bottom_bar_ != nullptr) {
        lv_obj_set_style_bg_opa(bottom_bar_, LV_OPA_50, 0);
        lv_obj_set_style_bg_color(bottom_bar_, lvgl_theme->background_color(), 0);
    }
#endif
#endif

    // Update low battery popup
    lv_obj_set_style_bg_color(low_battery_popup_, lvgl_theme->low_battery_color(), 0);

    // No errors occurred. Save theme to settings
    Display::SetTheme(lvgl_theme);
}

void LcdDisplay::SetHideSubtitle(bool hide) {
    DisplayLockGuard lock(this);
    hide_subtitle_ = hide;

    // Immediately update UI visibility based on the setting
    if (bottom_bar_ != nullptr) {
        if (hide) {
            lv_obj_add_flag(bottom_bar_, LV_OBJ_FLAG_HIDDEN);
        } else {
            // Only show if there is actual content to display
            const char* text =
                (chat_message_label_ != nullptr) ? lv_label_get_text(chat_message_label_) : nullptr;
            if (text != nullptr && text[0] != '\0') {
                lv_obj_remove_flag(bottom_bar_, LV_OBJ_FLAG_HIDDEN);
            }
        }
    }
}

void LcdDisplay::ToggleQuickSettings() {
    static std::atomic<int> toggle_nesting{0};
    const int nesting = toggle_nesting.fetch_add(1) + 1;
    ESP_LOGW(TAG, "TOGGLE_QS enter task=%s core=%u open_before=%d nesting=%d",
             pcTaskGetName(nullptr), static_cast<unsigned>(xPortGetCoreID()),
             quick_settings_open_, nesting);
    if (nesting > 1) ESP_LOGW(TAG, "TOGGLE_QS REENTRANT");
    DisplayLockGuard lock(this);
    if (!quick_settings_panel_) {
        ESP_LOGE(TAG, "ToggleQuickSettings: quick_settings_panel_ is null!");
        const int after = toggle_nesting.fetch_sub(1) - 1;
        ESP_LOGW(TAG, "TOGGLE_QS exit open_after=%d nesting=%d", quick_settings_open_, after);
        return;
    }
    quick_settings_open_ = !quick_settings_open_;
    ESP_LOGI(TAG, "ToggleQuickSettings: panel state is now %s", quick_settings_open_ ? "OPEN" : "CLOSED");
    if (quick_settings_open_) {
        SyncVolumePopup();
        lv_obj_remove_flag(quick_settings_panel_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(quick_settings_panel_);
        RestartVolumePopupTimer();
    } else {
        lv_obj_add_flag(quick_settings_panel_, LV_OBJ_FLAG_HIDDEN);
        if (volume_popup_timer_) {
            lv_timer_delete(volume_popup_timer_);
            volume_popup_timer_ = nullptr;
        }
    }
    const int after = toggle_nesting.fetch_sub(1) - 1;
    ESP_LOGW(TAG, "TOGGLE_QS exit open_after=%d nesting=%d", quick_settings_open_, after);
}

#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
// Cover art or equalizer in the square left of the player title.
void LcdDisplay::UpdateMediaArt() {
    if (!media_art_) return;
    // A music file, or a song online (its cover URL), follows the saved
    // choice; a radio station always shows the equalizer.
    bool song = false;
    std::string path;
    if (active_media_source_ == ActiveMediaSource::Player) {
        path = SdMusicPlayer::GetInstance().GetActiveTrackPath();
        song = !path.empty();
    } else if (active_media_source_ == ActiveMediaSource::Radio) {
        const auto station = InternetRadioPlayer::GetInstance().GetCurrentStation();
        song = station.online_track;
        if (song) path = station.cover_url;
    }
    const bool radio = active_media_source_ == ActiveMediaSource::Radio && !song;
    if (!path.empty() && media_art_mode_ == 0 && path != media_cover_path_) {
        media_cover_path_ = path;
        CoverArt::GetInstance().Request(path, PanelWidth(88));
    }
    if (auto result = CoverArt::GetInstance().Take()) {
        if (result->path == media_cover_path_) {
            // Detach the old picture before its pixels are freed.
            lv_image_set_src(media_cover_image_, nullptr);
            if (media_cover_) lv_image_cache_drop(&media_cover_dsc_);
            media_cover_.reset();
            if (result->pixels) {
                media_cover_ = std::move(result);
                media_cover_dsc_ = {};
                media_cover_dsc_.header.magic = LV_IMAGE_HEADER_MAGIC;
                media_cover_dsc_.header.cf = LV_COLOR_FORMAT_RGB565;
                media_cover_dsc_.header.w = media_cover_->side;
                media_cover_dsc_.header.h = media_cover_->side;
                media_cover_dsc_.header.stride = media_cover_->side * 2;
                media_cover_dsc_.data_size = media_cover_->side * media_cover_->side * 2;
                media_cover_dsc_.data = media_cover_->pixels;
                lv_image_set_src(media_cover_image_, &media_cover_dsc_);
            }
        }
    }
    // 0 placeholder, 1 cover, 2 equalizer.
    int shown = 0;
    if (radio || (song && media_art_mode_ == 1)) shown = 2;
    else if (!path.empty() && media_cover_ && media_cover_->path == path) shown = 1;
    auto show = [](lv_obj_t* obj, bool on) {
        if (on) lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    };
    show(media_art_placeholder_, shown == 0);
    show(media_cover_image_, shown == 1);
    show(media_eq_, shown == 2 && eq_buf_ != nullptr);
    // The static cover gets rounded corners; the moving equalizer needs none
    // (clipping children costs a masked layer on every frame).
    lv_obj_set_style_clip_corner(media_art_, shown == 1, 0);
    const bool eq_running = shown == 2 && lv_obj_is_visible(media_eq_);
    SpectrumAnalyzer::GetInstance().SetEnabled(eq_running);
    if (eq_running) lv_timer_resume(media_eq_timer_);
}

void LcdDisplay::UpdateMediaProgress(bool online, const RadioStationInfo& online_station) {
    if (!media_seek_) return;
    auto format = [](uint32_t ms) {
        char text[12];
        std::snprintf(text, sizeof(text), "%lu:%02lu", static_cast<unsigned long>(ms / 60000),
                      static_cast<unsigned long>(ms / 1000 % 60));
        return std::string(text);
    };
    bool show = false;
    bool seekable = false;
    int value = 0;
    std::string left;
    std::string right;
    if (online) {
        // Music online: real position, no seeking (grey).
        auto& radio = InternetRadioPlayer::GetInstance();
        const uint32_t position = radio.IsActive() ? radio.GetPositionMs() : online_station.resume_ms;
        const uint32_t duration = online_station.duration_ms;
        show = true;
        value = duration ? static_cast<int>(std::min<uint64_t>(1000, static_cast<uint64_t>(position) * 1000 / duration)) : 0;
        left = format(position);
        if (duration) right = format(duration);
    } else if (active_media_source_ == ActiveMediaSource::Radio) {
        // Radio: how much audio is buffered ahead.
        const uint32_t buffered = std::min<uint32_t>(
            Application::GetInstance().GetAudioService().GetRadioBufferedMs(), RADIO_PREBUFFER_MS);
        show = true;
        value = static_cast<int>(buffered * 1000 / RADIO_PREBUFFER_MS);
        char text[12];
        std::snprintf(text, sizeof(text), "%.1fs", buffered / 1000.0f);
        right = text;
    } else if (active_media_source_ == ActiveMediaSource::Player) {
        auto& sd = SdMusicPlayer::GetInstance();
        const uint32_t duration = sd.GetDurationMs();
        const uint32_t position = std::min(sd.GetPositionMs(), duration ? duration : UINT32_MAX);
        show = true;
        seekable = sd.CanSeek() && duration > 0;
        value = duration ? static_cast<int>(static_cast<uint64_t>(position) * 1000 / duration) : 0;
        left = format(position);
        right = duration ? format(duration) : "--:--";
    }
    auto set_hidden = [](lv_obj_t* obj, bool hidden) {
        if (hidden) lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    };
    set_hidden(media_seek_, !show);
    set_hidden(media_time_left_, !show);
    set_hidden(media_time_right_, !show);
    if (!show) {
        media_seek_dragging_ = false;
        return;
    }
    // Seekable: accent bar with a knob; otherwise a grey bar without one
    // (the radio buffer keeps the accent colour).
    const bool radio_buffer = !online && active_media_source_ == ActiveMediaSource::Radio;
    if (seekable) lv_obj_add_flag(media_seek_, LV_OBJ_FLAG_CLICKABLE);
    else lv_obj_remove_flag(media_seek_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(media_seek_, seekable ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_bg_color(media_seek_, seekable || radio_buffer ? kAccent : lv_color_hex(0x59636D),
                              LV_PART_INDICATOR);
    if (media_seek_dragging_) return;  // the finger owns the bar and the left time
    if (seekable && lv_tick_get() < media_seek_hold_until_) return;
    lv_slider_set_value(media_seek_, value, LV_ANIM_OFF);
    if (std::strcmp(lv_label_get_text(media_time_left_), left.c_str()) != 0)
        lv_label_set_text(media_time_left_, left.c_str());
    if (std::strcmp(lv_label_get_text(media_time_right_), right.c_str()) != 0)
        lv_label_set_text(media_time_right_, right.c_str());
}

void LcdDisplay::TickEqualizer() {
    if (!media_eq_ || saver_active_ || !lv_obj_is_visible(media_eq_)) {
        // Page left, screensaver or another source: stop until UpdateMediaArt().
        SpectrumAnalyzer::GetInstance().SetEnabled(false);
        lv_timer_pause(media_eq_timer_);
        eq_level_.fill(0.0f);
        eq_peak_.fill(0.0f);
        eq_peak_speed_.fill(0.0f);
        return;
    }
    std::array<float, SpectrumAnalyzer::kBands> bands{};
    if (!SpectrumAnalyzer::GetInstance().ReadBands(bands)) return;
    for (size_t i = 0; i < bands.size(); ++i) {
        float& level = eq_level_[i];
        level += (bands[i] - level) * (bands[i] > level ? 0.32f : 0.14f);
        // The cap is pushed up by the bar, holds, then falls slower.
        if (level >= eq_peak_[i]) {
            eq_peak_[i] = level;
            eq_peak_speed_[i] = 0.0f;
            eq_peak_hold_[i] = 8;
        } else if (eq_peak_hold_[i] > 0) {
            --eq_peak_hold_[i];
        } else {
            eq_peak_speed_[i] += 0.006f;
            eq_peak_[i] = std::max(level, eq_peak_[i] - eq_peak_speed_[i]);
        }
    }
    // Silence (paused, between tracks): draw the empty picture once.
    bool blank = true;
    for (size_t i = 0; i < bands.size(); ++i)
        if (eq_level_[i] > 0.02f || eq_peak_[i] > 0.02f) blank = false;
    if (blank && eq_blank_) return;
    eq_blank_ = blank;
    DrawEqualizer();
    lv_obj_invalidate(media_eq_);
}

// "Equalizer" style of espP4_AI: bars of cells green -> yellow -> red with
// caps, filled straight into the RGB565 picture (sized for both panels).
void LcdDisplay::DrawEqualizer() {
    if (!eq_buf_) return;
    const int side = eq_side_;
    auto rgb565 = [](lv_color_t c) {
        return static_cast<uint16_t>(((c.red >> 3) << 11) | ((c.green >> 2) << 5) | (c.blue >> 3));
    };
    const uint16_t background = rgb565(kCard);
    std::fill(eq_buf_, eq_buf_ + static_cast<size_t>(side) * side, background);
    const int bands = static_cast<int>(SpectrumAnalyzer::kBands);
    const int pitch = std::max(3, side / bands);
    const int bar = std::max(2, pitch * 2 / 3);
    const int x0 = (side - pitch * bands + (pitch - bar)) / 2;
    const int cell_pitch = std::max(3, side / 15);
    const int cell = cell_pitch - 1;
    const int max_cells = std::max(1, side / cell_pitch);
    const int bottom = side - 1 - (side - max_cells * cell_pitch) / 2;
    auto fill = [&](int x, int y0, int y1, uint16_t colour) {
        for (int y = std::max(0, y0); y <= std::min(side - 1, y1); ++y)
            std::fill(eq_buf_ + y * side + std::max(0, x), eq_buf_ + y * side + std::min(side, x + bar), colour);
    };
    const uint16_t cap_colour = rgb565(lv_color_hex(0xE8F4F2));
    for (int i = 0; i < bands; ++i) {
        const int x = x0 + i * pitch;
        const int cells = std::clamp(static_cast<int>(eq_level_[i] * max_cells + 0.5f), 1, max_cells);
        for (int c = 0; c < cells; ++c) {
            const float f = static_cast<float>(c) / max_cells;
            const lv_color_t colour =
                f < 0.55f ? lv_color_mix(lv_color_hex(0xF2C94C), lv_color_hex(0x36D9A0),
                                         static_cast<uint8_t>(255 * f / 0.55f))
                          : lv_color_mix(lv_color_hex(0xFF5A5A), lv_color_hex(0xF2C94C),
                                         static_cast<uint8_t>(255 * (f - 0.55f) / 0.45f));
            const int y = bottom - c * cell_pitch;
            fill(x, y - cell + 1, y, rgb565(colour));
        }
        const int peak = std::min(max_cells, static_cast<int>(eq_peak_[i] * max_cells + 0.5f));
        if (peak > cells) {
            const int y = bottom - peak * cell_pitch;
            fill(x, y - 1, y, cap_colour);
        }
    }
}
#endif

void LcdDisplay::RestartVolumePopupTimer() {
    if (volume_popup_timer_) lv_timer_delete(volume_popup_timer_);
    volume_popup_timer_ = lv_timer_create([](lv_timer_t* timer) {
        auto display = static_cast<LcdDisplay*>(lv_timer_get_user_data(timer));
        if (!display) return;
        display->volume_popup_timer_ = nullptr;  // one-shot: deletes itself
        // Never close it under a finger that is still on the slider.
        if (display->volume_slider_ && lv_obj_has_state(display->volume_slider_, LV_STATE_PRESSED)) {
            display->RestartVolumePopupTimer();
            return;
        }
        if (display->quick_settings_open_) display->ToggleQuickSettings();
    }, 3000, this);
    lv_timer_set_repeat_count(volume_popup_timer_, 1);
}

void LcdDisplay::SyncVolumePopup() {
    auto codec = Board::GetInstance().GetAudioCodec();
    if (!codec) return;
    const int volume = std::clamp(codec->output_volume(), 0, 100);
    // Not while the slider is dragged: it already shows the value.
    if (volume_slider_ && !lv_obj_has_state(volume_slider_, LV_STATE_PRESSED) &&
        lv_slider_get_value(volume_slider_) != volume)
        lv_slider_set_value(volume_slider_, volume, LV_ANIM_OFF);
    if (volume_val_label_) lv_label_set_text_fmt(volume_val_label_, "%d%%", volume);
    const char* icon = volume == 0 ? MATERIAL_SYMBOLS_VOLUME_OFF : MATERIAL_SYMBOLS_VOLUME_UP;
    if (volume_mute_icon_ && std::strcmp(lv_label_get_text(volume_mute_icon_), icon) != 0)
        lv_label_set_text(volume_mute_icon_, icon);
    // Status bar speaker icon, same rule.
    if (mute_label_ && std::strcmp(lv_label_get_text(mute_label_), icon) != 0) lv_label_set_text(mute_label_, icon);
}

void LcdDisplay::ToggleMute() {
    auto codec = Board::GetInstance().GetAudioCodec();
    if (!codec) return;
    if (codec->output_volume() > 0) {
        volume_before_mute_ = codec->output_volume();
        codec->SetOutputVolume(0);
    } else {
        codec->SetOutputVolume(std::clamp(volume_before_mute_, 1, 100));
    }
    codec->PersistOutputVolume();
    UpdateServiceIndicators();
}

namespace {

// Checks the update channel (nullptr: this build's language) with the radio
// paused: the stream and the manifest request do not share the network.
// Runs on the main loop.
CustomOtaPolicy::CheckResult CheckUpdatesPausingRadio(const char* language) {
    auto& radio = InternetRadioPlayer::GetInstance();
    auto& media_player = MediaPlayer::GetInstance();
    const bool radio_was_playing = radio.IsPlaying();
    if (radio_was_playing) {
        // Reuse the voice-interruption lifecycle. Stop() synchronously
        // waits for the stream task, decoder, audio focus, and HTTP
        // client to be released before the OTA request starts.
        media_player.PauseForVoice();
    }
    const auto result = language ? CustomOtaPolicy::CheckLanguageBuild(language)
                                 : CustomOtaPolicy::CheckForStableUpdate();
    // Resume only when the voice-pause state still belongs to the radio
    // that was playing before this check. A user stop or another media
    // transition clears that state and must not be undone here.
    if (radio_was_playing) {
        RadioStationInfo paused_station;
        if (media_player.GetRadioStationPausedForVoice(paused_station)) {
            media_player.PlayForVoice();
        }
    }
    return result;
}

struct FirmwareLanguage {
    const char* key;  // the manifest variant key
    const char* name;
};
const FirmwareLanguage kFirmwareLanguages[2] = {
    {"RU", Lang::Strings::UI_LANGUAGE_NAME_RU},
    {"EN", Lang::Strings::UI_LANGUAGE_NAME_EN},
};

}  // namespace

void LcdDisplay::StartOtaCheck() {
    if (ota_check_in_progress_ || language_check_in_progress_) return;
    ota_check_in_progress_ = true;
    if (ota_check_button_) lv_obj_add_state(ota_check_button_, LV_STATE_DISABLED);
    if (ota_check_button_label_) lv_label_set_text(ota_check_button_label_, Lang::Strings::UI_CHECKING);
    ESP_LOGI(TAG, "OTA_UI_CHECK_TAP");
    Application::GetInstance().Schedule([this]() {
        const bool available =
            CheckUpdatesPausingRadio(nullptr) == CustomOtaPolicy::CheckResult::kAvailable;
        const std::string version = CustomOtaPolicy::GetStableUpdateMetadata().version;

        Application::GetInstance().Schedule([this, available, version]() {
            SetOtaUpdateAvailable(available, version.c_str());
            ota_check_in_progress_ = false;
            if (ota_check_button_) lv_obj_clear_state(ota_check_button_, LV_STATE_DISABLED);
            if (ota_check_button_label_) lv_label_set_text(ota_check_button_label_, Lang::Strings::UI_CHECK);
        });
    });
}

void LcdDisplay::SetOtaUpdateAvailable(bool available, const char* version) {
    DisplayLockGuard lock(this);
    if (!ota_update_row_ || !quick_settings_panel_) return;

    const auto& metadata = CustomOtaPolicy::GetStableUpdateMetadata();
    const bool valid = available && version != nullptr && version[0] != '\0' &&
                       CustomOtaPolicy::IsUpdateAvailable() && metadata.version[0] != '\0' &&
                       strcmp(metadata.version, version) == 0 && metadata.size > 0 &&
                       metadata.sha256[0] != '\0' && metadata.url[0] != '\0' &&
                       metadata.board[0] != '\0' && metadata.chip[0] != '\0' &&
                       !metadata.language_change &&
                       strcmp(metadata.language, CustomOtaPolicy::LanguageKey()) == 0;
    lv_obj_remove_flag(ota_update_row_, LV_OBJ_FLAG_HIDDEN);
    ota_install_requested_ = false;
    if (valid) {
        lv_label_set_text_fmt(ota_update_version_label_, Lang::Strings::UI_UPDATE_AVAILABLE, version);
        lv_obj_clear_state(ota_update_button_, LV_STATE_DISABLED);
        lv_obj_set_style_bg_color(ota_update_button_, kAccent, 0);
        lv_obj_set_style_text_color(ota_update_button_label_, kOnAccent, 0);
        ESP_LOGI(TAG, "OTA_UI_UPDATE_ROW status=available version=%s", version);
    } else {
        const char* status = Lang::Strings::UI_UP_TO_DATE;
        switch (metadata.result) {
        case CustomOtaPolicy::CheckResult::kNoBuild: status = Lang::Strings::UI_NO_BUILDS_YET; break;
        case CustomOtaPolicy::CheckResult::kFailed: status = Lang::Strings::UI_COULD_NOT_CHECK; break;
        case CustomOtaPolicy::CheckResult::kAvailable: status = Lang::Strings::UI_UPDATE_REJECTED; break;
        default: break;
        }
        lv_label_set_text(ota_update_version_label_, status);
        lv_obj_add_state(ota_update_button_, LV_STATE_DISABLED);
        lv_obj_set_style_bg_color(ota_update_button_, kCardHi, 0);
        lv_obj_set_style_text_color(ota_update_button_label_, kMuted, 0);
        ESP_LOGI(TAG, "OTA_UI_UPDATE_ROW status=up_to_date");
    }
    lv_label_set_text(ota_update_button_label_, Lang::Strings::UI_UPDATE);
}

#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
void LcdDisplay::UpdateAnimeFaceRuntimeState() {
    if (!anime_face_.IsInitialized()) return;
    const auto state = Application::GetInstance().GetDeviceState();
    AnimeFace::ApplicationState face_state = AnimeFace::ApplicationState::Idle;
    switch (state) {
    case kDeviceStateListening:
        face_state = AnimeFace::ApplicationState::Listening;
        break;
    case kDeviceStateConnecting:
    case kDeviceStateActivating:
        face_state = AnimeFace::ApplicationState::Thinking;
        break;
    case kDeviceStateSpeaking:
        face_state = AnimeFace::ApplicationState::Speaking;
        break;
    default:
        face_state = AnimeFace::ApplicationState::Idle;
        break;
    }
    anime_face_.SetApplicationState(face_state);
}

namespace {
// Screensaver layout in the S 480x320 canvas (B coordinates are converted by
// the fnk_b_layout macros; glyph images are sized per board).
constexpr int kSaverClockY = 44;
constexpr float kSaverDriftX = 10.0f;
constexpr float kSaverDriftY = 8.0f;
constexpr double kSaverDriftPeriodX = 660.0;  // seconds
constexpr double kSaverDriftPeriodY = 470.0;
constexpr uint8_t kSaverBrightness = 20;      // %, never raises a lower user level
const char* const kSaverWeekdays[] = {Lang::Strings::UI_WEEKDAY_SUNDAY, Lang::Strings::UI_WEEKDAY_MONDAY, Lang::Strings::UI_WEEKDAY_TUESDAY, Lang::Strings::UI_WEEKDAY_WEDNESDAY,
                                      Lang::Strings::UI_WEEKDAY_THURSDAY,     Lang::Strings::UI_WEEKDAY_FRIDAY,     Lang::Strings::UI_WEEKDAY_SATURDAY};
const char* const kSaverMonths[] = {Lang::Strings::UI_MONTH_1, Lang::Strings::UI_MONTH_2, Lang::Strings::UI_MONTH_3,    Lang::Strings::UI_MONTH_4,  Lang::Strings::UI_MONTH_5,    Lang::Strings::UI_MONTH_6,
                                    Lang::Strings::UI_MONTH_7,   Lang::Strings::UI_MONTH_8, Lang::Strings::UI_MONTH_9, Lang::Strings::UI_MONTH_10, Lang::Strings::UI_MONTH_11, Lang::Strings::UI_MONTH_12};

// Glyph size in canvas units (B images are drawn at panel size).
int SaverGlyphW(const lv_image_dsc_t* glyph) {
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    return glyph->header.w * 3 / 2;
#else
    return glyph->header.w;
#endif
}
int SaverGlyphH(const lv_image_dsc_t* glyph) {
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    return glyph->header.h * 4 / 3;
#else
    return glyph->header.h;
#endif
}

lv_obj_t* SaverBox(lv_obj_t* parent, int x, int y, int w, int h, lv_color_t color, int radius = 0) {
    lv_obj_t* obj = lv_obj_create(parent);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_bg_color(obj, color, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_style_radius(obj, radius, 0);
    lv_obj_remove_flag(obj, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    return obj;
}

lv_obj_t* SaverTransparent(lv_obj_t* parent, int x, int y, int w, int h) {
    lv_obj_t* obj = SaverBox(parent, x, y, w, h, lv_color_black());
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    return obj;
}
}  // namespace

void LcdDisplay::CreateScreensaver() {
    saver_root_ = lv_obj_create(lv_layer_top());
    lv_obj_set_pos(saver_root_, 0, 0);
    lv_obj_set_size(saver_root_, 480, 320);
    lv_obj_set_style_bg_color(saver_root_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(saver_root_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(saver_root_, 0, 0);
    lv_obj_set_style_radius(saver_root_, 0, 0);
    lv_obj_set_style_pad_all(saver_root_, 0, 0);
    lv_obj_remove_flag(saver_root_, LV_OBJ_FLAG_SCROLLABLE);
    // Clickable: a touch lands here (and wakes the screen through the input
    // activity hook) instead of pressing a control underneath.
    lv_obj_add_flag(saver_root_, LV_OBJ_FLAG_CLICKABLE);

    saver_content_ = SaverTransparent(saver_root_, 0, 0, 480, 320);
    for (int i = 0; i < 5; ++i) {
        saver_clock_[i] = lv_image_create(saver_content_);
        lv_image_set_src(saver_clock_[i], SaverGlyph(0, i == 2 ? 10 : 0));
        lv_obj_set_style_image_recolor(saver_clock_[i], i == 2 ? kAccent : kText, 0);
        lv_obj_set_style_image_recolor_opa(saver_clock_[i], LV_OPA_COVER, 0);
    }
    saver_date_ = lv_label_create(saver_content_);
    lv_obj_set_width(saver_date_, 480);
    lv_obj_set_style_text_font(saver_date_, &font_noto_sans_radio_16_4, 0);
    lv_obj_set_style_text_color(saver_date_, kMuted, 0);
    lv_obj_set_style_text_align(saver_date_, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(saver_date_, "");

    saver_weather_icon_ = SaverTransparent(saver_content_, 0, 0, 58, 58);
    for (int i = 0; i < 5; ++i) {
        saver_temp_[i] = lv_image_create(saver_content_);
        lv_image_set_src(saver_temp_[i], SaverGlyph(1, 0));
        lv_obj_set_style_image_recolor(saver_temp_[i], kAccent, 0);
        lv_obj_set_style_image_recolor_opa(saver_temp_[i], LV_OPA_COVER, 0);
        lv_obj_add_flag(saver_temp_[i], LV_OBJ_FLAG_HIDDEN);
    }
    saver_condition_ = lv_label_create(saver_content_);
    lv_obj_set_width(saver_condition_, 440);
    lv_label_set_long_mode(saver_condition_, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(saver_condition_, &font_noto_sans_radio_16_4, 0);
    lv_obj_set_style_text_color(saver_condition_, kText, 0);
    lv_obj_set_style_text_align(saver_condition_, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(saver_condition_, "");

    // Source icons (same drawings as the navigation buttons), top right.
    saver_radio_icon_ = SaverTransparent(saver_content_, 410, 14, 56, 40);
    {
        auto receiver = SaverBox(saver_radio_icon_, 12, 14, 32, 19, lv_color_black(), 4);
        lv_obj_set_style_border_width(receiver, 2, 0);
        lv_obj_set_style_border_color(receiver, kAccent, 0);
        SaverBox(saver_radio_icon_, 17, 5, 3, 9, kAccent);
        SaverBox(saver_radio_icon_, 17, 19, 8, 9, kAccent, 4);
        SaverBox(saver_radio_icon_, 29, 19, 10, 2, kAccent);
        SaverBox(saver_radio_icon_, 29, 25, 10, 2, kAccent);
    }
    lv_obj_add_flag(saver_radio_icon_, LV_OBJ_FLAG_HIDDEN);
    saver_music_icon_ = SaverTransparent(saver_content_, 410, 14, 56, 40);
    SaverBox(saver_music_icon_, 22, 7, 3, 19, kAccent);
    SaverBox(saver_music_icon_, 38, 7, 3, 19, kAccent);
    SaverBox(saver_music_icon_, 22, 7, 19, 4, kAccent);
    SaverBox(saver_music_icon_, 15, 23, 10, 7, kAccent, 4);
    SaverBox(saver_music_icon_, 31, 23, 10, 7, kAccent, 4);
    lv_obj_add_flag(saver_music_icon_, LV_OBJ_FLAG_HIDDEN);

    lv_obj_add_flag(saver_root_, LV_OBJ_FLAG_HIDDEN);
}

void LcdDisplay::ShowScreensaver() {
    if (saver_root_ == nullptr || saver_active_) return;
    if (quick_settings_open_) ToggleQuickSettings();
    saver_active_ = true;
    saver_panel_off_ = false;
    saver_shown_ms_ = lv_tick_get();
    saver_minute_key_ = -1;
    saver_weather_generation_ = UINT32_MAX;
    UpdateScreensaver(true);
    lv_obj_move_foreground(saver_root_);
    lv_obj_remove_flag(saver_root_, LV_OBJ_FLAG_HIDDEN);
    // The face animation is hidden under the saver: stop redrawing it.
    if (anime_face_timer_) lv_timer_pause(anime_face_timer_);
    if (auto backlight = Board::GetInstance().GetBacklight()) {
        if (backlight->brightness() > kSaverBrightness) backlight->SetBrightness(kSaverBrightness, false);
    }
    auto_brightness_dimmed_ = true;
    ESP_LOGI(TAG, "SCREENSAVER shown");
}

void LcdDisplay::HideScreensaver() {
    if (saver_root_ == nullptr || !saver_active_) return;
    saver_active_ = false;
    saver_panel_off_ = false;
    lv_obj_add_flag(saver_root_, LV_OBJ_FLAG_HIDDEN);
    if (anime_face_timer_) lv_timer_resume(anime_face_timer_);
    top_clock_minute_key_ = -1;
    ESP_LOGI(TAG, "SCREENSAVER hidden");
}

void LcdDisplay::UpdateScreensaver(bool force) {
    if (saver_content_ == nullptr) return;
    const time_t now = time(nullptr);
    struct tm local{};
    TimeOffset::ToLocalTime(now, &local);
    const bool time_valid = local.tm_year >= 2025 - 1900;
    const int minute_key = time_valid ? local.tm_yday * 1440 + local.tm_hour * 60 + local.tm_min : -2;
    const int clock_h = SaverGlyphH(SaverGlyph(0, 0));
    if (force || minute_key != saver_minute_key_) {
        saver_minute_key_ = minute_key;
        const int glyphs[5] = {time_valid ? local.tm_hour / 10 : 0, time_valid ? local.tm_hour % 10 : 0, 10,
                               time_valid ? local.tm_min / 10 : 0, time_valid ? local.tm_min % 10 : 0};
        int total = 0;
        for (int i = 0; i < 5; ++i) total += SaverGlyphW(SaverGlyph(0, glyphs[i]));
        int x = (480 - total) / 2;
        for (int i = 0; i < 5; ++i) {
            const lv_image_dsc_t* glyph = SaverGlyph(0, glyphs[i]);
            lv_image_set_src(saver_clock_[i], glyph);
            lv_obj_set_pos(saver_clock_[i], x, kSaverClockY);
            lv_obj_set_style_opa(saver_clock_[i], time_valid || i == 2 ? LV_OPA_COVER : LV_OPA_30, 0);
            x += SaverGlyphW(glyph);
        }
        char date[64] = "";
        if (time_valid) {
            snprintf(date, sizeof(date), "%s, %d %s", kSaverWeekdays[local.tm_wday % 7], local.tm_mday,
                     kSaverMonths[local.tm_mon % 12]);
        }
        lv_label_set_text(saver_date_, date);
        lv_obj_set_pos(saver_date_, 0, kSaverClockY + clock_h + 10);
    }

    // Slow drift against burn-in: about one pixel every ten seconds.
    const double seconds = static_cast<double>(now % 86400);
    const int shift_x = static_cast<int>(lround(kSaverDriftX * sin(seconds * 6.283185307 / kSaverDriftPeriodX)));
    const int shift_y = static_cast<int>(lround(kSaverDriftY * sin(seconds * 6.283185307 / kSaverDriftPeriodY + 1.0)));
    lv_obj_set_pos(saver_content_, shift_x, shift_y);

    // Playing source (not on pause): radio, or a note for SD / online music.
    auto& radio = InternetRadioPlayer::GetInstance();
    const bool radio_playing = radio.IsPlaying();
    const bool online = radio_playing && radio.GetCurrentStation().online_track;
    const bool music_playing = SdMusicPlayer::GetInstance().IsPlaying() || online;
    if (radio_playing && !online) lv_obj_remove_flag(saver_radio_icon_, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(saver_radio_icon_, LV_OBJ_FLAG_HIDDEN);
    if (music_playing) lv_obj_remove_flag(saver_music_icon_, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(saver_music_icon_, LV_OBJ_FLAG_HIDDEN);

    const auto data = WeatherService::GetInstance().GetSnapshot();
    if (!force && data.generation == saver_weather_generation_) return;
    saver_weather_generation_ = data.generation;
    const int weather_y = kSaverClockY + clock_h + 46;
    // Weather row: icon + large temperature, centred as a group.
    int indexes[5];
    int count = 0;
    if (data.valid) {
        char text[12];
        const long degrees = std::lround(data.current.temperature);
        // A sign for every temperature but zero.
        if (degrees == 0) snprintf(text, sizeof(text), "0");
        else snprintf(text, sizeof(text), "%+ld", degrees);
        for (const char* p = text; *p != '\0' && count < 4; ++p) {
            if (*p == '-') indexes[count++] = 10;
            else if (*p == '+') indexes[count++] = 11;
            else if (*p >= '0' && *p <= '9') indexes[count++] = *p - '0';
        }
    } else {
        indexes[count++] = 10;
        indexes[count++] = 10;
    }
    indexes[count++] = 12;
    int temp_w = 0;
    for (int i = 0; i < count; ++i) temp_w += SaverGlyphW(SaverGlyph(1, indexes[i]));
    const int temp_h = SaverGlyphH(SaverGlyph(1, 0));
    const int group_w = 58 + 14 + temp_w;
    int x = (480 - group_w) / 2;
    lv_obj_set_pos(saver_weather_icon_, x, weather_y + (temp_h - 58) / 2);
    if (data.valid) {
        DrawWeatherIcon(saver_weather_icon_, WeatherService::IconForCode(data.current.weather_code), true,
                        !data.current.is_day);
    } else {
        lv_obj_clean(saver_weather_icon_);
    }
    x += 58 + 14;
    for (int i = 0; i < 5; ++i) {
        if (i >= count) {
            lv_obj_add_flag(saver_temp_[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        const lv_image_dsc_t* glyph = SaverGlyph(1, indexes[i]);
        lv_image_set_src(saver_temp_[i], glyph);
        lv_obj_set_pos(saver_temp_[i], x, weather_y);
        lv_obj_remove_flag(saver_temp_[i], LV_OBJ_FLAG_HIDDEN);
        x += SaverGlyphW(glyph);
    }
    std::string condition = data.valid
                                ? WeatherService::DescriptionForCode(data.current.weather_code, data.current.is_day)
                                : Lang::Strings::UI_NO_WEATHER_DATA;
    const auto location = WeatherService::GetInstance().GetLocation();
    if (data.valid && !location.name.empty()) condition += " · " + location.name;
    lv_label_set_text(saver_condition_, condition.c_str());
    lv_obj_set_pos(saver_condition_, 20, weather_y + temp_h + 12);
}

void LcdDisplay::SelectTheme(int index) {
    // The colours are read once at start, so a change needs a restart: ask first.
    if (index == ui_theme::ActiveIndex() || index < 0 || index >= ui_theme::kCount || avatar_dialog_ != nullptr) return;
    theme_pending_ = index;
    char text[160];
    snprintf(text, sizeof(text), Lang::Strings::UI_THEME_CONFIRM, ui_theme::kThemes[index].name);
    ShowRestartDialog(text, &LcdDisplay::ApplyTheme, nullptr);
}

void LcdDisplay::ApplyTheme() {
    const int index = theme_pending_;
    CloseAvatarDialog();
    {
        Settings settings("display", true);
        settings.SetInt("ui_theme_v2", index);
    }
    ESP_LOGI(TAG, "THEME_CHANGE to=%d; rebooting", index);
    Application::GetInstance().Schedule([]() {
        vTaskDelay(pdMS_TO_TICKS(300));
        Application::GetInstance().Reboot();
    });
}

void LcdDisplay::SelectAvatar(bool neon) {
    // The avatar is built once at start, so a change needs a restart: ask first.
    if (neon == avatar_neon_ || avatar_dialog_ != nullptr) return;
    avatar_pending_neon_ = neon;
    char text[160];
    snprintf(text, sizeof(text), Lang::Strings::UI_AVATAR_CONFIRM,
             neon ? Lang::Strings::UI_AVATAR_NEON : Lang::Strings::UI_AVATAR_ANIME);
    ShowRestartDialog(text, &LcdDisplay::ApplyAvatar, nullptr);
}

void LcdDisplay::ShowRestartDialog(const char* message, void (LcdDisplay::*apply)(), void (LcdDisplay::*cancel)()) {
    if (avatar_dialog_ != nullptr) return;
    restart_apply_ = apply;
    restart_cancel_ = cancel;
    avatar_dialog_ = lv_obj_create(lv_layer_top());
    lv_obj_set_size(avatar_dialog_, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_style_bg_color(avatar_dialog_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(avatar_dialog_, LV_OPA_70, 0);
    lv_obj_set_style_border_width(avatar_dialog_, 0, 0);
    lv_obj_set_style_pad_all(avatar_dialog_, 0, 0);
    lv_obj_add_flag(avatar_dialog_, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t* card = lv_obj_create(avatar_dialog_);
    lv_obj_set_size(card, 390, 178);
    lv_obj_center(card);
    lv_obj_set_style_bg_color(card, kCard, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, kAccent, 0);
    lv_obj_set_style_radius(card, 14, 0);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* text = lv_label_create(card);
    lv_label_set_text(text, message);
    lv_obj_set_style_text_font(text, &font_noto_sans_radio_16_4, 0);
    lv_obj_set_style_text_color(text, kText, 0);
    lv_obj_set_style_text_align(text, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(text, LV_ALIGN_TOP_MID, 0, 14);

    auto make_button = [this, card](const char* caption, bool yes) {
        lv_obj_t* button = lv_btn_create(card);
        lv_obj_set_size(button, 140, 40);
        lv_obj_align(button, yes ? LV_ALIGN_BOTTOM_RIGHT : LV_ALIGN_BOTTOM_LEFT, yes ? -20 : 20, -16);
        lv_obj_set_style_bg_color(button, yes ? kAccent : kCardHi, 0);
        lv_obj_set_style_radius(button, 8, 0);
        lv_obj_set_style_shadow_width(button, 0, 0);
        lv_obj_t* label = lv_label_create(button);
        lv_label_set_text(label, caption);
        lv_obj_set_style_text_font(label, &font_noto_sans_radio_16_4, 0);
        lv_obj_set_style_text_color(label, yes ? kOnAccent : kText, 0);
        lv_obj_center(label);
        if (yes) {
            lv_obj_add_event_cb(button, [](lv_event_t* e) {
                auto self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
                if (self && self->restart_apply_) (self->*(self->restart_apply_))();
            }, LV_EVENT_CLICKED, this);
        } else {
            lv_obj_add_event_cb(button, [](lv_event_t* e) {
                auto self = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
                if (!self) return;
                auto cancel = self->restart_cancel_;
                self->CloseAvatarDialog();
                if (cancel) (self->*cancel)();
            }, LV_EVENT_CLICKED, this);
        }
    };
    make_button(Lang::Strings::UI_NO, false);
    make_button(Lang::Strings::UI_YES, true);
}

void LcdDisplay::CloseAvatarDialog() {
    if (avatar_dialog_ != nullptr) {
        lv_obj_delete_async(avatar_dialog_);
        avatar_dialog_ = nullptr;
    }
}

void LcdDisplay::RefreshWakeWordChoice() {
    if (!settings_wake_dropdown_) return;
    // Only the words whose models are in the assets partition (an OTA update
    // does not bring new models); the active one is selected.
    const uint32_t mask = wake_choice::AvailableMask();
    const int active = wake_choice::ActiveIndex();
    std::string options;
    settings_wake_option_count_ = 0;
    int selected = 0;
    for (int i = 0; i < wake_choice::kCount; ++i) {
        if ((mask & (1u << i)) == 0 && i != active) continue;
        if (i == active) selected = settings_wake_option_count_;
        if (!options.empty()) options += "\n";
        options += wake_choice::kNames[i];
        settings_wake_options_[settings_wake_option_count_++] = i;
    }
    if (settings_wake_option_count_ == 0) {
        options = "--";
        settings_wake_options_[0] = -1;
        settings_wake_option_count_ = 1;
    }
    lv_dropdown_set_options(settings_wake_dropdown_, options.c_str());
    lv_dropdown_set_selected(settings_wake_dropdown_, selected);
    if (settings_wake_option_count_ > 1) lv_obj_remove_state(settings_wake_dropdown_, LV_STATE_DISABLED);
    else lv_obj_add_state(settings_wake_dropdown_, LV_STATE_DISABLED);
}

void LcdDisplay::CancelWakeWord() {
    wake_pending_index_ = -1;
    RefreshWakeWordChoice();  // back to the word that listens
}

void LcdDisplay::ApplyWakeWord() {
    const int index = wake_pending_index_;
    CloseAvatarDialog();
    if (index < 0) return;
    wake_choice::Store(index);
    ESP_LOGI(TAG, "WAKE_WORD_CHANGE to=%s; rebooting", wake_choice::kKeys[index]);
    if (settings_wake_dropdown_) lv_obj_add_state(settings_wake_dropdown_, LV_STATE_DISABLED);
    Application::GetInstance().Schedule([]() {
        vTaskDelay(pdMS_TO_TICKS(300));
        Application::GetInstance().Reboot();
    });
}

void LcdDisplay::RefreshLanguageChoice() {
    for (int i = 0; i < 2; ++i) {
        lv_obj_t* choice = settings_language_buttons_[i];
        if (!choice) continue;
        const bool current = std::strcmp(kFirmwareLanguages[i].key, CustomOtaPolicy::LanguageKey()) == 0;
        const bool selected = language_pending_ >= 0 ? i == language_pending_ : current;
        lv_obj_set_style_bg_color(choice, selected ? kAccent : kCardHi, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(choice, 0), selected ? kOnAccent : kText, 0);
        if (language_check_in_progress_) {
            lv_obj_add_state(choice, LV_STATE_DISABLED);
        } else {
            lv_obj_clear_state(choice, LV_STATE_DISABLED);
        }
    }
}

void LcdDisplay::SelectLanguage(int index) {
    if (index < 0 || index > 1 || language_check_in_progress_ || ota_check_in_progress_ || avatar_dialog_) return;
    if (std::strcmp(kFirmwareLanguages[index].key, CustomOtaPolicy::LanguageKey()) == 0) return;
    language_pending_ = index;
    language_check_in_progress_ = true;
    if (settings_language_status_) lv_label_set_text(settings_language_status_, Lang::Strings::UI_CHECKING_THE_BUILDS);
    RefreshLanguageChoice();
    ESP_LOGI(TAG, "LANGUAGE_CHECK to=%s", kFirmwareLanguages[index].key);
    Application::GetInstance().Schedule([this, index]() {
        CheckUpdatesPausingRadio(kFirmwareLanguages[index].key);
        Application::GetInstance().Schedule([this, index]() { OnLanguageChecked(index); });
    });
}

void LcdDisplay::OnLanguageChecked(int index) {
    DisplayLockGuard lock(this);
    language_check_in_progress_ = false;
    const auto& metadata = CustomOtaPolicy::GetStableUpdateMetadata();
    const bool installable = metadata.result == CustomOtaPolicy::CheckResult::kAvailable &&
                             CustomOtaPolicy::IsUpdateAvailable() && metadata.language_change &&
                             std::strcmp(metadata.language, kFirmwareLanguages[index].key) == 0;
    if (installable) {
        if (settings_language_status_) lv_label_set_text(settings_language_status_, "");
        snprintf(language_confirm_text_, sizeof(language_confirm_text_), Lang::Strings::UI_LANGUAGE_CONFIRM,
                 kFirmwareLanguages[index].name, metadata.version);
        RefreshLanguageChoice();
        ShowRestartDialog(language_confirm_text_, &LcdDisplay::ApplyLanguage, &LcdDisplay::CancelLanguage);
        return;
    }
    if (settings_language_status_) {
        switch (metadata.result) {
        case CustomOtaPolicy::CheckResult::kNoBuild:
            lv_label_set_text(settings_language_status_, Lang::Strings::UI_NO_BUILD_IN_THIS_LANGUAGE);
            break;
        case CustomOtaPolicy::CheckResult::kOlder:
            lv_label_set_text_fmt(settings_language_status_, Lang::Strings::UI_BUILD_IN_THIS_LANGUAGE_IS_OLDER,
                                  metadata.version);
            break;
        default:
            lv_label_set_text(settings_language_status_, Lang::Strings::UI_COULD_NOT_CHECK);
            break;
        }
    }
    language_pending_ = -1;
    RefreshLanguageChoice();
}

void LcdDisplay::ApplyLanguage() {
    CloseAvatarDialog();
    for (auto choice : settings_language_buttons_)
        if (choice) lv_obj_add_state(choice, LV_STATE_DISABLED);
    if (settings_language_status_) lv_label_set_text(settings_language_status_, Lang::Strings::UI_RESTARTING);
    ESP_LOGI(TAG, "LANGUAGE_CHANGE to=%s", language_pending_ >= 0 ? kFirmwareLanguages[language_pending_].key : "?");
    // Restarts into the minimal updater; it only returns on failure.
    if (!CustomOtaPolicy::RequestFirmwareInstall()) {
        if (settings_language_status_) lv_label_set_text(settings_language_status_, Lang::Strings::UI_UPDATE_REJECTED);
        language_pending_ = -1;
        RefreshLanguageChoice();
    }
}

void LcdDisplay::CancelLanguage() {
    language_pending_ = -1;
    RefreshLanguageChoice();
}

void LcdDisplay::SelectAmplifier(bool external) {
    if (external == FnkExternalAmpSelected()) return;
    amp_pending_external_ = external;
    ShowRestartDialog(external ? Lang::Strings::UI_AMP_EXTERNAL_CONFIRM : Lang::Strings::UI_AMP_INTERNAL_CONFIRM,
                      &LcdDisplay::ApplyAmplifier, nullptr);
}

void LcdDisplay::ApplyAmplifier() {
    const bool external = amp_pending_external_;
    CloseAvatarDialog();
    FnkSelectExternalAmp(external);
    ESP_LOGI(TAG, "AMPLIFIER_CHANGE to=%s; rebooting", external ? "external" : "internal");
    for (auto button : settings_amp_buttons_)
        if (button) lv_obj_add_state(button, LV_STATE_DISABLED);
    Application::GetInstance().Schedule([]() {
        vTaskDelay(pdMS_TO_TICKS(300));
        Application::GetInstance().Reboot();
    });
}

void LcdDisplay::SelectMicInput(bool external) {
    if (external == FnkExternalMicSelected()) return;
    mic_pending_external_ = external;
    ShowRestartDialog(external ? Lang::Strings::UI_MIC_EXTERNAL_CONFIRM : Lang::Strings::UI_MIC_INTERNAL_CONFIRM,
                      &LcdDisplay::ApplyMicInput, nullptr);
}

void LcdDisplay::ApplyMicInput() {
    const bool external = mic_pending_external_;
    CloseAvatarDialog();
    FnkSelectExternalMic(external);
    ESP_LOGI(TAG, "MIC_INPUT_CHANGE to=%s; rebooting", external ? "external" : "internal");
    for (auto button : settings_mic_input_buttons_)
        if (button) lv_obj_add_state(button, LV_STATE_DISABLED);
    Application::GetInstance().Schedule([]() {
        vTaskDelay(pdMS_TO_TICKS(300));
        Application::GetInstance().Reboot();
    });
}

void LcdDisplay::StepMicGain(int direction) {
    const int db = std::clamp(FnkMicGainDb() + direction * kFnkMicGainStepDb, 0, FnkMicGainMaxDb());
    FnkSetMicGainDb(db);
    if (settings_mic_gain_label_)
        lv_label_set_text_fmt(settings_mic_gain_label_, Lang::Strings::UI_DB_FORMAT, db);
}

void LcdDisplay::ApplyGenTab() {
    const bool enable = !gen_tab_enabled_;
    CloseAvatarDialog();
    {
        Settings settings("display", true);
        settings.SetBool("gen_tab", enable);
    }
    ESP_LOGI(TAG, "GEN_TAB_CHANGE to=%d; rebooting", enable ? 1 : 0);
    if (settings_gen_button_) lv_obj_add_state(settings_gen_button_, LV_STATE_DISABLED);
    Application::GetInstance().Schedule([]() {
        vTaskDelay(pdMS_TO_TICKS(300));
        Application::GetInstance().Reboot();
    });
}

void LcdDisplay::ApplyAvatar() {
    const bool neon = avatar_pending_neon_;
    CloseAvatarDialog();
    {
        Settings settings("display", true);
        settings.SetInt("avatar", neon ? 1 : 0);  // 1: the second avatar (now the neon eyes)
    }
    ESP_LOGI(TAG, "AVATAR_CHANGE to=%s; rebooting", neon ? "neon" : "anime");
    for (int i = 0; i < 2; ++i) {
        if (avatar_buttons_[i]) {
            lv_obj_add_state(avatar_buttons_[i], LV_STATE_DISABLED);
            lv_obj_set_style_bg_color(avatar_buttons_[i], (i == 1) == neon ? kAccent : kCardHi, 0);
        }
    }
    Application::GetInstance().Schedule([]() {
        vTaskDelay(pdMS_TO_TICKS(300));
        Application::GetInstance().Reboot();
    });
}
#endif

void LcdDisplay::RestoreSystemBrightness() {
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    HideScreensaver();
#endif
    auto backlight = Board::GetInstance().GetBacklight();
    if (backlight == nullptr) {
        auto_brightness_dimmed_ = false;
        return;
    }

    Settings settings("display");
    int normal_brightness = settings.GetInt("brightness", backlight->brightness());
    normal_brightness = std::clamp(normal_brightness, 10, 100);
    const bool dimmed_before = auto_brightness_dimmed_;
    ESP_LOGW(TAG,
             "AUTO_RESTORE begin task=%s core=%u dimmed_before=%d current=%u target=%d",
             pcTaskGetName(nullptr), static_cast<unsigned>(xPortGetCoreID()), dimmed_before,
             static_cast<unsigned>(backlight->brightness()), normal_brightness);
    backlight->SetBrightness(static_cast<uint8_t>(normal_brightness), false);
    auto_brightness_dimmed_ = false;
    ESP_LOGW(TAG, "AUTO_RESTORE requested dimmed_after=%d", auto_brightness_dimmed_);
}

void LcdDisplay::RegisterDisplayActivity(const char* source) {
    const bool dimmed_before = auto_brightness_dimmed_;
    auto backlight = Board::GetInstance().GetBacklight();
    ESP_LOGW(TAG,
             "AUTO_ACTIVITY source=%s task=%s core=%u dimmed_before=%d backlight_current=%u",
             source ? source : "OTHER_UI", pcTaskGetName(nullptr),
             static_cast<unsigned>(xPortGetCoreID()), dimmed_before,
             backlight ? static_cast<unsigned>(backlight->brightness()) : 0U);
    last_display_activity_ms_ = lv_tick_get();
    if (auto_brightness_dimmed_)
        RestoreSystemBrightness();
}

bool LcdDisplay::WakeDisplayFromTouch() {
    if (!auto_brightness_enabled_ || !auto_brightness_zero_enabled_ ||
        !auto_brightness_dimmed_) {
        return false;
    }

    RegisterDisplayActivity("TOUCH_WAKE");
    return true;
}

void LcdDisplay::UpdateAutoBrightnessControls() {
    if (auto_brightness_button_) {
        lv_obj_set_style_bg_color(auto_brightness_button_,
                                  auto_brightness_enabled_ ? kAccent : kCardHi, 0);
        auto* caption = lv_obj_get_child(auto_brightness_button_, 0);
        if (caption) {
            lv_label_set_text(caption, auto_brightness_enabled_ ? Lang::Strings::UI_ON : Lang::Strings::UI_OFF);
            lv_obj_set_style_text_font(caption, &font_noto_sans_radio_16_4, 0);
            lv_obj_set_style_text_color(caption, auto_brightness_enabled_ ? kOnAccent : kText, 0);
        }
    }
    if (auto_brightness_zero_button_) {
        lv_obj_set_style_bg_color(
            auto_brightness_zero_button_,
            !auto_brightness_enabled_ ? kCardHi
                                      : auto_brightness_zero_enabled_ ? kAccent : kCard,
            0);
        if (auto* zero_caption = lv_obj_get_child(auto_brightness_zero_button_, 0)) {
            lv_obj_set_style_text_color(zero_caption,
                                        !auto_brightness_enabled_ ? kMuted
                                        : auto_brightness_zero_enabled_ ? kOnAccent : kText, 0);
        }
        if (auto_brightness_enabled_) {
            lv_obj_remove_state(auto_brightness_zero_button_, LV_STATE_DISABLED);
        } else {
            lv_obj_add_state(auto_brightness_zero_button_, LV_STATE_DISABLED);
        }
    }
    if (auto_brightness_timeout_label_) {
        lv_label_set_text(auto_brightness_timeout_label_,
                          kAutoBrightnessTimeoutLabels[auto_brightness_timeout_index_]);
    }
}

void LcdDisplay::SetAutoBrightnessZeroEnabled(bool enabled) {
    if (!auto_brightness_enabled_ || auto_brightness_zero_enabled_ == enabled) {
        RegisterDisplayActivity("AUTO_ZERO_SETTING");
        return;
    }

    auto_brightness_zero_enabled_ = enabled;
    Settings settings("display", true);
    settings.SetBool("auto_dim_zero", enabled);
    RegisterDisplayActivity("AUTO_ZERO_SETTING");
    UpdateAutoBrightnessControls();
}

void LcdDisplay::SetAutoBrightnessEnabled(bool enabled) {
    if (auto_brightness_enabled_ == enabled) {
        RegisterDisplayActivity("AUTO_SETTING");
        return;
    }

    auto_brightness_enabled_ = enabled;
    Settings settings("display", true);
    settings.SetBool("auto_brightness", enabled);
    RegisterDisplayActivity("AUTO_SETTING");
    UpdateAutoBrightnessControls();
}

void LcdDisplay::UpdateTimeOffsetLabel() {
    if (time_offset_label_ == nullptr) return;
    const int hours = TimeOffset::GetHours();
    if (hours == 0) {
        lv_label_set_text(time_offset_label_, Lang::Strings::UI_HOURS_ZERO);
    } else {
        lv_label_set_text_fmt(time_offset_label_, Lang::Strings::UI_HOURS_SIGNED, hours);
    }
}

void LcdDisplay::AdjustTimeOffset(int delta) {
    const int current = TimeOffset::GetHours();
    const int next = TimeOffset::SetHours(current + delta);
    if (next == current) return;
    UpdateTimeOffsetLabel();
    RegisterDisplayActivity("TIME_OFFSET");
    top_clock_minute_key_ = -1;
    // Redraw the clock and the weather date/update time with the new offset.
    UpdateServiceIndicators();
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    weather_generation_ = UINT32_MAX;
    UpdateWeatherUI();
#endif
}

void LcdDisplay::AdjustAutoBrightnessTimeout(int delta) {
    const int next = std::clamp(static_cast<int>(auto_brightness_timeout_index_) + delta,
                                0, static_cast<int>(sizeof(kAutoBrightnessTimeoutMs) /
                                                     sizeof(kAutoBrightnessTimeoutMs[0])) - 1);
    if (next == auto_brightness_timeout_index_) {
        RegisterDisplayActivity("AUTO_SETTING");
        return;
    }

    auto_brightness_timeout_index_ = static_cast<uint8_t>(next);
    Settings settings("display", true);
        settings.SetInt("auto_dim_time", auto_brightness_timeout_index_);
    RegisterDisplayActivity("AUTO_SETTING");
    UpdateAutoBrightnessControls();
}

void LcdDisplay::UpdateAutoBrightness() {
    const auto state = Application::GetInstance().GetDeviceState();
    const bool ai_active = state == kDeviceStateConnecting ||
                           state == kDeviceStateListening ||
                           state == kDeviceStateSpeaking ||
                           state == kDeviceStateNotifying;
    const uint32_t now = lv_tick_get();

    if (ai_active) {
        if (!ai_brightness_active_ || auto_brightness_dimmed_)
            RestoreSystemBrightness();
        ai_brightness_active_ = true;
        last_display_activity_ms_ = now;
        return;
    }

    if (ai_brightness_active_) {
        ai_brightness_active_ = false;
        last_display_activity_ms_ = now;
        return;
    }

    if (!auto_brightness_enabled_) {
        if (auto_brightness_dimmed_)
            RestoreSystemBrightness();
        return;
    }

    if (!auto_brightness_dimmed_ &&
        lv_tick_elaps(last_display_activity_ms_) >=
            kAutoBrightnessTimeoutMs[auto_brightness_timeout_index_]) {
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
        // The screensaver replaces plain dimming; "turn the screen off" blanks
        // the backlight a minute after it appears.
        ShowScreensaver();
#else
        if (auto backlight = Board::GetInstance().GetBacklight()) {
            backlight->SetBrightness(auto_brightness_zero_enabled_ ? 0 : 10, false);
            auto_brightness_dimmed_ = true;
        }
#endif
    }
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    if (saver_active_ && !saver_panel_off_ && auto_brightness_zero_enabled_ &&
        lv_tick_elaps(saver_shown_ms_) >= 60000) {
        if (auto backlight = Board::GetInstance().GetBacklight()) backlight->SetBrightness(0, false);
        saver_panel_off_ = true;
        ESP_LOGI(TAG, "SCREENSAVER backlight off");
    }
#endif
}

void LcdDisplay::UpdateServiceIndicators() {
    UpdateAutoBrightness();
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    if (saver_active_) {
        // Nothing under the screensaver needs refreshing.
        UpdateScreensaver(false);
        return;
    }
#endif
    UpdateSettingsInfo();
    // LVGL timer context: read service state without changing it.
    auto& sd = SdMusicPlayer::GetInstance();
    auto& radio = InternetRadioPlayer::GetInstance();
    const char* player_state = sd.IsPlaying() ? "Playing" : sd.IsPaused() ? "Paused" : "";
    const char* radio_state = radio.IsPlaying() ? "Playing" : radio.IsPaused() ? "Paused" : "";
    if (InternetRadioPlayer::GetInstance().IsActive()) active_media_source_ = ActiveMediaSource::Radio;
    else if (SdMusicPlayer::GetInstance().IsPlaying() || SdMusicPlayer::GetInstance().IsPaused()) active_media_source_ = ActiveMediaSource::Player;
    else active_media_source_ = ActiveMediaSource::None;
    bool center_radio = active_media_source_ == ActiveMediaSource::Radio ||
                        (active_media_source_ == ActiveMediaSource::None &&
                         media_browser_mode_ == MediaBrowserMode::Radio);
    // "Music online": a single online file in the radio player, playing or
    // paused (by the user or for a conversation).
    RadioStationInfo online_station;
    bool online = false;
    if (active_media_source_ == ActiveMediaSource::Radio) {
        online_station = radio.GetCurrentStation();
        online = online_station.online_track;
    } else if (active_media_source_ == ActiveMediaSource::None) {
        RadioStationInfo parked;
        if ((MediaPlayer::GetInstance().GetRadioStationPausedForVoice(parked) ||
             MediaPlayer::GetInstance().GetRadioStationPausedByUser(parked)) &&
            parked.online_track) {
            online_station = parked;
            online = true;
        }
    }
    bool shuffle_on = sd.IsShuffleEnabled();
    bool repeat_on = sd.IsRepeatEnabled();
    bool audius_track = false;
    bool audius_center = false;
#if CONFIG_FNK_AUDIUS_MUSIC
    // An Audius track plays through the radio player but is music: shuffle, repeat and the skips act on its queue.
    audius_track = online && AudiusMusic::IsAudiusTrack(online_station);
    {
        RadioStationInfo parked;
        const bool idle = active_media_source_ == ActiveMediaSource::None &&
                          !MediaPlayer::GetInstance().GetRadioStationPausedForVoice(parked) &&
                          !MediaPlayer::GetInstance().GetRadioStationPausedByUser(parked);
        audius_center = audius_track || (idle && AudiusListShown());
    }
    audius_center_ = audius_center;
    if (audius_center) {
        center_radio = false;
        shuffle_on = AudiusMusic::GetInstance().ShuffleEnabled();
        repeat_on = AudiusMusic::GetInstance().RepeatEnabled();
    }
#endif
    if (media_shuffle_button_) {
        if (center_radio) lv_obj_add_flag(media_shuffle_button_, LV_OBJ_FLAG_HIDDEN);
        else {
            lv_obj_remove_flag(media_shuffle_button_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_bg_color(media_shuffle_button_, shuffle_on ? kAccent : kCard, 0);
        }
    }
    if (media_repeat_button_) {
        if (center_radio) lv_obj_add_flag(media_repeat_button_, LV_OBJ_FLAG_HIDDEN);
        else {
            lv_obj_remove_flag(media_repeat_button_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_bg_color(media_repeat_button_, repeat_on ? kAccent : kCard, 0);
        }
    }
    if (media_favorite_button_) {
        if (center_radio && !online) {
            lv_obj_remove_flag(media_favorite_button_, LV_OBJ_FLAG_HIDDEN);
            std::string uuid;
            if (active_media_source_ == ActiveMediaSource::Radio)
                uuid = radio.GetCurrentStation().stationuuid;
            else {
                RadioStationInfo voice_station;
                RadioStationInfo manual_station;
                if (MediaPlayer::GetInstance().GetRadioStationPausedForVoice(voice_station))
                    uuid = voice_station.stationuuid;
                else if (MediaPlayer::GetInstance().GetRadioStationPausedByUser(manual_station))
                    uuid = manual_station.stationuuid;
                else
                    uuid = RadioBrowser::GetInstance().GetSelectedStationUuid();
            }
            lv_label_set_text(lv_obj_get_child(media_favorite_button_, 0),
                              IsStationFavorite(uuid) ? "★" : "☆");
            lv_obj_set_style_text_font(lv_obj_get_child(media_favorite_button_, 0), &font_noto_sans_symbols_star_20_4, 0);
        }
        else lv_obj_add_flag(media_favorite_button_, LV_OBJ_FLAG_HIDDEN);
    }
    LayoutMediaSecondaryRow();
    if (media_play_button_) {
        const bool playing = (active_media_source_ == ActiveMediaSource::Radio)
                                 ? InternetRadioPlayer::GetInstance().IsPlaying()
                                 : (active_media_source_ == ActiveMediaSource::Player)
                                     ? SdMusicPlayer::GetInstance().IsPlaying() : false;
        lv_label_set_text(lv_obj_get_child(media_play_button_, 0), playing ? MATERIAL_SYMBOLS_PAUSE : MATERIAL_SYMBOLS_PLAY_ARROW);
    }
    if (media_title_label_) {
        std::string title = Lang::Strings::UI_NOTHING_PLAYING;
        if (active_media_source_ == ActiveMediaSource::Radio) {
            const auto station = InternetRadioPlayer::GetInstance().GetCurrentStation();
            title = station.name;
        } else if (active_media_source_ == ActiveMediaSource::Player) {
            // The file actually playing: the browsed playlist (Music / GEN
            // tab) may differ from the one that plays.
            const std::string path = sd.GetActiveTrackPath();
            if (path.empty()) {
                title = MediaPlayer::GetInstance().GetTitle();
            } else {
                // Artist on one line, the title on up to two below it.
                std::string artist;
                std::string song;
                TrackDisplayParts(path, artist, song);
                title = SplitTwoLines(song, &font_noto_sans_radio_14_4, PanelWidth(104));
                if (!artist.empty())
                    title = FitLine(artist, &font_noto_sans_radio_14_4, PanelWidth(104)) + "\n" + title;
            }
        } else {
            RadioStationInfo voice_station;
            if (MediaPlayer::GetInstance().GetRadioStationPausedForVoice(voice_station)) {
                title = voice_station.name.empty() ? "--" : voice_station.name;
            } else {
                RadioStationInfo manual_station;
                if (MediaPlayer::GetInstance().GetRadioStationPausedByUser(manual_station)) {
                    title = manual_station.name.empty() ? "--" : manual_station.name;
                } else {
                    // Browsing tabs never changes the player title.
                    title = Lang::Strings::UI_NOTHING_PLAYING;
                }
            }
        }
        const bool active = active_media_source_ != ActiveMediaSource::None;
        if (media_header_label_) {
            if (active) lv_obj_remove_flag(media_header_label_, LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(media_header_label_, LV_OBJ_FLAG_HIDDEN);
        }
        if (online) {
            // Song on up to two lines, the artist on the third.
            title = SplitTwoLines(online_station.name, &font_noto_sans_radio_14_4, PanelWidth(104));
            if (!online_station.artist.empty())
                title += "\n" + FitLine(online_station.artist, &font_noto_sans_radio_14_4, PanelWidth(104));
        }
        if (title.empty()) title = (active_media_source_ == ActiveMediaSource::Radio) ? "--" : Lang::Strings::UI_NOTHING_PLAYING;
        // Station and other names: two lines at most, broken logically.
        if (title.find('\n') == std::string::npos)
            title = SplitTwoLines(title, &font_noto_sans_radio_14_4, PanelWidth(104));
        lv_label_set_text(media_title_label_, title.c_str());
    }
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    UpdateMediaArt();
    UpdateMediaProgress(online, online_station);
#endif
    if (media_header_label_) {
        // Source line: a song online, a station, or a local track (SD or GEN).
        const char* source = audius_track ? "Audius"
                             : online     ? Lang::Strings::UI_SOURCE_ONLINE
                             : active_media_source_ == ActiveMediaSource::Radio ? Lang::Strings::UI_SOURCE_RADIO
                                                                                : Lang::Strings::UI_MUSIC;
        if (std::strcmp(lv_label_get_text(media_header_label_), source) != 0)
            lv_label_set_text(media_header_label_, source);
    }
    // A paused online track keeps its header (the generic code hides it).
    if (online && media_header_label_) lv_obj_remove_flag(media_header_label_, LV_OBJ_FLAG_HIDDEN);
    for (auto skip : {media_prev_button_, media_next_button_}) {
        if (!skip) continue;
        if (online && !audius_track) lv_obj_add_state(skip, LV_STATE_DISABLED);
        else lv_obj_clear_state(skip, LV_STATE_DISABLED);
    }
    static int last_track_count = -1;
    static MediaBrowserMode last_browser_mode = MediaBrowserMode::Radio;
    static uint32_t last_catalog_generation = UINT32_MAX;
    const int track_count = static_cast<int>(sd.GetPlaylistSize());
    const uint32_t catalog_generation = RadioStorage::GetInstance().GetCatalogGeneration();
    const bool catalog_changed = catalog_generation != last_catalog_generation;
    // Key of the playing item, so the list highlight follows track/station changes.
    static std::string last_playing_key;
    std::string playing_key;
    if (radio.IsActive()) {
        const auto station = radio.GetCurrentStation();
        playing_key = "r" + (station.online_track ? station.url_resolved : station.stationuuid);
    } else if (online) {
        playing_key = "p" + online_station.url_resolved;
    } else {
        playing_key = sd.GetActiveTrackPath();
    }
    bool list_changed = false;
#if CONFIG_FNK_AUDIUS_MUSIC
    list_changed = AudiusListShown() && AudiusMusic::GetInstance().Revision() != audius_shown_revision_;
#endif
    if (track_count != last_track_count || media_browser_mode_ != last_browser_mode || catalog_changed ||
        playing_key != last_playing_key || list_changed) {
        last_track_count = track_count; last_browser_mode = media_browser_mode_;
        last_playing_key = playing_key;
        last_catalog_generation = catalog_generation;
        RefreshRadioCatalogPage(catalog_changed && media_browser_mode_ == MediaBrowserMode::Radio);
    }
    if (media_shuffle_button_ && media_repeat_button_) {
        if (active_media_source_ == ActiveMediaSource::Radio && !audius_center) {
            lv_obj_add_state(media_shuffle_button_, LV_STATE_DISABLED);
            lv_obj_add_state(media_repeat_button_, LV_STATE_DISABLED);
        } else {
            lv_obj_clear_state(media_shuffle_button_, LV_STATE_DISABLED);
            lv_obj_clear_state(media_repeat_button_, LV_STATE_DISABLED);
        }
    }
    const auto state = Application::GetInstance().GetDeviceState();
    (void)player_state;
    (void)radio_state;
    // AI button: "AI" text, or the listening / speaking icon.
    const int ai_mode = state == kDeviceStateListening ? 1
                        : (state == kDeviceStateSpeaking || state == kDeviceStateNotifying) ? 2 : 0;
    if (ai_mode != nav_ai_mode_ && nav_ai_icon_) {
        // Robot when idle, ear while listening, voice while speaking.
        nav_ai_mode_ = ai_mode;
        lv_image_set_src(nav_ai_icon_, ai_mode == 1   ? &kNavIcon_ear_sound
                                       : ai_mode == 2 ? &kNavIcon_voice_selection
                                                      : &kNavIcon_robot_2);
        lv_obj_set_style_image_recolor(nav_ai_icon_, ai_mode == 0 ? kText : kAccent, 0);
    }
    // Source icons: grey when idle, accent while their source plays.
    const bool generated_playback = sd.IsGeneratedPlayback();
    const bool audius_playing = audius_track && radio.IsPlaying();
    const bool radio_on = radio.IsPlaying() && !audius_playing;
    const bool music_on = (sd.IsPlaying() && !generated_playback) || audius_playing;
    const bool generated_on = sd.IsPlaying() && generated_playback;
    const int media_mask = (radio_on ? 1 : 0) | (music_on ? 2 : 0) | (generated_on ? 4 : 0);
    if (media_mask != nav_media_active_mask_) {
        nav_media_active_mask_ = media_mask;
        for (int k = 0; k < 2; ++k) {
            const lv_color_t color = (k == 0 ? radio_on : music_on) ? kAccent : kMuted;
            for (auto part : nav_icon_parts_[k]) lv_obj_set_style_bg_color(part, color, 0);
        }
        if (nav_radio_receiver_)
            lv_obj_set_style_border_color(nav_radio_receiver_, radio_on ? kAccent : kMuted, 0);
        if (nav_gen_icon_) lv_obj_set_style_image_recolor(nav_gen_icon_, generated_on ? kAccent : kMuted, 0);
    }
    if (top_volume_value_label_) {
        auto codec = Board::GetInstance().GetAudioCodec();
        lv_label_set_text_fmt(top_volume_value_label_, "%d%%", codec ? codec->output_volume() : 0);
    }
    if (quick_settings_open_) SyncVolumePopup();
    if (top_battery_value_label_) {
        int level = 0;
        bool charging = false, discharging = false;
        if (Board::GetInstance().GetBatteryLevel(level, charging, discharging))
            lv_label_set_text_fmt(top_battery_value_label_, "%d%%", level);
    }
    if (top_time_label_) {
        time_t now = time(nullptr);
        struct tm tm_now;
        TimeOffset::ToLocalTime(now, &tm_now);
        if (tm_now.tm_year >= 2025 - 1900) {
            // This runs every 250 ms; redraw only when the shown minute changes.
            const int minute_key =
                ((tm_now.tm_year * 366 + tm_now.tm_yday) * 24 + tm_now.tm_hour) * 60 + tm_now.tm_min;
            if (minute_key != top_clock_minute_key_) {
                top_clock_minute_key_ = minute_key;
                char time_text[8];
                strftime(time_text, sizeof(time_text), "%H:%M", &tm_now);
                lv_label_set_text(top_time_label_, time_text);
                if (top_date_label_) {
                    char date_text[16];
                    strftime(date_text, sizeof(date_text), "%d.%m.%Y", &tm_now);
                    lv_label_set_text(top_date_label_, date_text);
                    // Centred on x 183 (between the Wi-Fi and speaker icons),
                    // 10 px apart, in panel pixels.
                    lv_obj_update_layout(top_bar_);
                    const int32_t time_w = lv_obj_get_width(top_time_label_);
                    const int32_t gap = PanelWidth(10);
                    const int32_t x = PanelWidth(183) - (time_w + gap + lv_obj_get_width(top_date_label_)) / 2;
                    lv_obj_set_x(top_time_label_, x);
                    lv_obj_set_x(top_date_label_, x + time_w + gap);
                }
            }
        }
    }
}

void LcdDisplay::SwitchTab(int tab_index)
{
    DisplayLockGuard lock(this);

    // Any tab switch (including automatic ones) leaves the settings menu.
    if (settings_root_) lv_obj_add_flag(settings_root_, LV_OBJ_FLAG_HIDDEN);
    current_tab_index_ = tab_index;
    // AI has no media-browser mode of its own. Preserve the last media mode
    // while AI is visible so opening it never prepares or scans a playlist.
    if (tab_index == 1)
        media_browser_mode_ = MediaBrowserMode::Player;
    else if (tab_index == 2)
        media_browser_mode_ = MediaBrowserMode::Radio;
    else if (tab_index == 3)
        media_browser_mode_ = MediaBrowserMode::Generated;
    media_radio_mode_ = (media_browser_mode_ == MediaBrowserMode::Radio);
#if CONFIG_FNK_AUDIUS_MUSIC
    CloseAudiusPicker();
    if (tab_index == 1 && audius_source_) AudiusMusic::GetInstance().EnsureLoaded();
#endif
    if (tab_index == 3) {
        std::string error;
        if (!MediaPlayer::GetInstance().PrepareGeneratedPlaylist(error))
            ESP_LOGW(TAG, "Generated browser rejected: %s", error.c_str());
    } else if (tab_index == 1) {
        std::string error;
        if (!MediaPlayer::GetInstance().PrepareSdPlaylist(error))
            ESP_LOGW(TAG, "SD browser rejected: %s", error.c_str());
    }
    if (media_favorite_button_) {
        if (media_radio_mode_) {
            lv_obj_remove_flag(media_favorite_button_, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(media_favorite_button_, LV_OBJ_FLAG_HIDDEN);
        }
    }
    LogUiMemory("UI_MEM_AFTER_TAB_SWITCH");

    if (ai_view_)
        (tab_index == 0) ? lv_obj_remove_flag(ai_view_, LV_OBJ_FLAG_HIDDEN)
                         : lv_obj_add_flag(ai_view_, LV_OBJ_FLAG_HIDDEN);
    if (panel_player_)
        (tab_index == 0) ? lv_obj_add_flag(panel_player_, LV_OBJ_FLAG_HIDDEN)
                         : lv_obj_remove_flag(panel_player_, LV_OBJ_FLAG_HIDDEN);
    if (tab_index == 2) RefreshRadioCatalogPage(true);

    /* navigation highlight */

    for (int i = 0; i < 4; ++i)
    {
        if (!nav_buttons_[i])
            continue;

        bool selected =
            (tab_index == 0 && i == 0) ||
            (tab_index == 1 && i == 2) ||
            (tab_index == 2 && i == 1) ||
            (tab_index == 3 && i == 3);

        lv_obj_set_style_bg_color(
            nav_buttons_[i],
            selected ? kCardHi : ui_theme::Active().inset,
            0);

        lv_obj_set_style_border_width(nav_buttons_[i], selected ? 2 : 0, 0);
        lv_obj_set_style_border_color(nav_buttons_[i], kAccent, 0);
    }

    if (quick_settings_open_)
        ToggleQuickSettings();

    UpdateServiceIndicators();
    lv_obj_move_foreground(top_bar_);
}

// Spreads the visible secondary controls (shuffle, favorite, stop, repeat)
// evenly across the 218 px player panel instead of fixed slots with gaps.
void LcdDisplay::LayoutMediaSecondaryRow() {
    lv_obj_t* controls[] = {media_shuffle_button_, media_favorite_button_, media_stop_button_, media_repeat_button_};
    lv_obj_t* visible[4];
    int count = 0;
    for (auto control : controls) {
        if (control && !lv_obj_has_flag(control, LV_OBJ_FLAG_HIDDEN)) visible[count++] = control;
    }
    if (count == 0) return;
    constexpr int kButton = 40;
    const int gap = count >= 4 ? 14 : 30;
    const int total = count * kButton + (count - 1) * gap;
    int x = (218 - total) / 2;
    for (int i = 0; i < count; ++i) {
        lv_obj_set_pos(visible[i], x, 214);
        x += kButton + gap;
    }
}

void LcdDisplay::ShowSettings(bool show) {
    if (!settings_root_) return;
    if (quick_settings_open_) ToggleQuickSettings();
    if (show) {
        SelectSettingsSection(settings_section_);
        lv_obj_remove_flag(settings_root_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(settings_root_);
        lv_obj_move_foreground(top_bar_);
    } else {
        lv_obj_add_flag(settings_root_, LV_OBJ_FLAG_HIDDEN);
    }
}

void LcdDisplay::UpdateSettingsInfo() {
    if (!settings_root_ || lv_obj_has_flag(settings_root_, LV_OBJ_FLAG_HIDDEN)) return;
    if (settings_section_ == 0 && settings_wifi_status_label_) {
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
        if (settings_weather_credit_) {
            // The chosen source is highlighted; the credit names the source of
            // the weather on screen (it may be the other one after a failure).
            auto& weather = WeatherService::GetInstance();
            const int chosen = weather.GetSelectedProvider();
            for (int i = 0; i < 2; ++i) {
                if (!settings_weather_buttons_[i]) continue;
                lv_obj_set_style_bg_color(settings_weather_buttons_[i], i == chosen ? kAccent : kCardHi, 0);
                lv_obj_set_style_text_color(lv_obj_get_child(settings_weather_buttons_[i], 0),
                                            i == chosen ? kOnAccent : kText, 0);
            }
            const int shown = weather.GetSnapshot().provider;
            const int source = shown >= 0 ? shown : chosen;
            lv_label_set_text(settings_weather_credit_, source == 1 ? Lang::Strings::UI_WEATHER_CREDIT_METNO
                                                                    : Lang::Strings::UI_WEATHER_CREDIT_OPEN_METEO);
        }
        auto& wifi = WifiManager::GetInstance();
        const bool connected = wifi.IsConnected();
        lv_label_set_text(settings_wifi_status_label_, connected ? Lang::Strings::UI_WIFI_CONNECTED : Lang::Strings::UI_WIFI_NOT_CONNECTED);
        lv_obj_set_style_text_color(settings_wifi_status_label_,
                                    connected ? kAccent : lv_color_hex(0xF87171), 0);
        const std::string ssid = connected ? wifi.GetSsid() : std::string();
        lv_label_set_text(settings_wifi_ssid_label_, ssid.empty() ? "--" : ssid.c_str());
        int bars = 0;
        if (connected) {
            const int rssi = wifi.GetRssi();
            const char* quality = rssi >= -55 ? Lang::Strings::UI_SIGNAL_EXCELLENT : rssi >= -67 ? Lang::Strings::UI_SIGNAL_GOOD
                                : rssi >= -75 ? Lang::Strings::UI_SIGNAL_FAIR : Lang::Strings::UI_SIGNAL_WEAK;
            bars = rssi >= -55 ? 4 : rssi >= -67 ? 3 : rssi >= -75 ? 2 : 1;
            lv_label_set_text_fmt(settings_wifi_signal_label_, "%s, %d dBm", quality, rssi);
        } else {
            lv_label_set_text(settings_wifi_signal_label_, "--");
        }
        for (int i = 0; i < 4; ++i) {
            if (settings_signal_bars_[i])
                lv_obj_set_style_bg_color(settings_signal_bars_[i], i < bars ? kAccent : kBorder, 0);
        }
        const std::string ip = connected ? wifi.GetIpAddress() : std::string();
        lv_label_set_text(settings_wifi_ip_label_, ip.empty() ? "--" : ip.c_str());
#endif
    } else if (settings_section_ == 2 && settings_volume_slider_) {
        auto codec = Board::GetInstance().GetAudioCodec();
        if (codec && !lv_obj_has_state(settings_volume_slider_, LV_STATE_PRESSED)) {
            lv_slider_set_value(settings_volume_slider_, codec->output_volume(), LV_ANIM_OFF);
            lv_label_set_text_fmt(settings_volume_label_, "%d%%", codec->output_volume());
        }
        if (settings_mic_bar_ && settings_mic_label_) {
            int peak_db = -90;
            if (Application::GetInstance().GetAudioService().TakeMicPeakDb(peak_db)) {
                // -60 dBFS (silence) .. 0 dBFS (full scale) -> 0..100 %.
                const int percent = std::clamp((peak_db + 60) * 100 / 60, 0, 100);
                lv_bar_set_value(settings_mic_bar_, percent, LV_ANIM_OFF);
                lv_label_set_text_fmt(settings_mic_label_, Lang::Strings::UI_DB_FORMAT, peak_db);
                lv_obj_set_style_text_color(settings_mic_label_, kText, 0);
                lv_obj_set_style_bg_color(settings_mic_bar_, peak_db > -3 ? lv_color_hex(0xF87171) : kAccent,
                                          LV_PART_INDICATOR);
            } else {
                lv_bar_set_value(settings_mic_bar_, 0, LV_ANIM_OFF);
                lv_label_set_text(settings_mic_label_, Lang::Strings::UI_NO_DATA_LOWER);
                lv_obj_set_style_text_color(settings_mic_label_, kMuted, 0);
            }
        }
    } else if (settings_section_ == 3 && settings_memory_label_) {
        lv_label_set_text_fmt(settings_memory_label_, Lang::Strings::UI_MEMORY_FORMAT,
                              static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                              static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024));
    }
}

void LcdDisplay::SelectSettingsSection(int section) {
    static const char* const kTitles[4] = {Lang::Strings::UI_NETWORK, Lang::Strings::UI_SCREEN, Lang::Strings::UI_SOUND, Lang::Strings::UI_SYSTEM};

    if (section < 0 || section >= 4) section = 0;
    settings_section_ = section;
    if (settings_title_label_) lv_label_set_text(settings_title_label_, kTitles[section]);
    UpdateSettingsInfo();
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    if (section == 2) RefreshWakeWordChoice();
#endif
    for (int i = 0; i < 4; ++i) {
        // Same selection look as the main navigation column.
        if (settings_section_buttons_[i]) {
            lv_obj_set_style_bg_color(settings_section_buttons_[i],
                                      i == section ? kCardHi : ui_theme::Active().inset, 0);
            lv_obj_set_style_border_width(settings_section_buttons_[i], i == section ? 2 : 0, 0);
            lv_obj_set_style_border_color(settings_section_buttons_[i], kAccent, 0);
        }
        if (settings_pages_[i]) {
            if (i == section) lv_obj_remove_flag(settings_pages_[i], LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(settings_pages_[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
void LcdDisplay::ToggleHomeAssistantSettingsServer() {
    auto& server = HomeAssistantSettingsServer::GetInstance();
    if (server.IsRunning()) {
        server.Stop();
        ShowNotification("Web portal OFF");
        return;
    }
    if (!WifiManager::GetInstance().IsConnected()) {
        ShowNotification("Wi-Fi is not connected");
        return;
    }
    server.Start();
    if (server.IsRunning()) {
        std::string message = "Web portal\nhttp://" + WifiManager::GetInstance().GetIpAddress() + "/";
        ShowNotification(message, 5000);
    } else {
        ShowNotification("Web portal unavailable");
    }
}

void LcdDisplay::StartOtaPartitionRefresh() {
    if (ota0_partition_button_ == nullptr || ota1_partition_button_ == nullptr) return;
    auto* data = new (std::nothrow) OtaPartitionInspectTaskData;
    if (!data) {
        Application::GetInstance().Schedule([this]() {
            OtaPartitionSwitcher::Snapshot snapshot;
            ApplyOtaPartitionSnapshot(snapshot, false);
        });
        return;
    }
    data->completion = [this](const OtaPartitionSwitcher::Snapshot& snapshot, bool success) {
        ApplyOtaPartitionSnapshot(snapshot, success);
    };
    if (xTaskCreatePinnedToCore(OtaPartitionInspectTask, "ota_part_refresh", 6144, data, 2,
                                nullptr, 0) != pdPASS) {
        delete data;
        Application::GetInstance().Schedule([this]() {
            OtaPartitionSwitcher::Snapshot snapshot;
            ApplyOtaPartitionSnapshot(snapshot, false);
        });
    }
}

void LcdDisplay::ApplyOtaPartitionSnapshot(const OtaPartitionSwitcher::Snapshot& snapshot,
                                           bool success) {
    if (ota0_partition_button_ == nullptr || ota1_partition_button_ == nullptr) return;
    auto apply = [](lv_obj_t* button, const OtaPartitionSwitcher::PartitionInfo& info,
                    bool inspected) {
        if (!button) return;
        const bool active = inspected && info.running;
        const bool boot_target = inspected && info.boot && !info.running;
        lv_obj_set_style_bg_color(button, active ? kAccent
                                                 : (boot_target ? lv_color_hex(0xD97706) : kCard),
                                  0);
        lv_obj_set_style_text_color(button, active ? kOnAccent : kText, 0);
        if (info.selectable && !active && !boot_target) lv_obj_clear_state(button, LV_STATE_DISABLED);
        else lv_obj_add_state(button, LV_STATE_DISABLED);
        auto* label = lv_obj_get_child(button, 0);
        if (label) {
            char text[80] = {};
            const bool empty_slot =
                !inspected || !info.present ||
                (!info.version[0] && strcmp(info.reason, "app_descriptor_missing") == 0);
            if (empty_slot) {
                snprintf(text, sizeof(text), "OTA %d\nempty", info.index);
            } else if (info.version[0]) {
                // Keep the user-facing button stable while a custom OTA
                // transaction is pending.  The internal reason
                // "custom_update_pending" is diagnostic text and is too
                // long for this compact button; the image version remains
                // useful even while the slot is temporarily disabled.
                snprintf(text, sizeof(text), "OTA %d\n%s", info.index, info.version);
            } else {
                snprintf(text, sizeof(text), "OTA %d\n%s", info.index, info.reason);
            }
            lv_label_set_text(label, text);
        }
    };
    DisplayLockGuard lock(this);
    apply(ota0_partition_button_, snapshot.slots[0], success);
    apply(ota1_partition_button_, snapshot.slots[1], success);
}

void LcdDisplay::StartOtaPartitionSwitch(int index) {
    if (index < 0 || index > 1 || ota_partition_switch_in_progress_ ||
        ota_partition_dialog_ != nullptr) return;
    if (Application::GetInstance().GetDeviceState() == kDeviceStateUpgrading) {
        ShowNotification("OTA update is already in progress");
        return;
    }
    ota_partition_switch_in_progress_ = true;
    if (ota0_partition_button_) lv_obj_add_state(ota0_partition_button_, LV_STATE_DISABLED);
    if (ota1_partition_button_) lv_obj_add_state(ota1_partition_button_, LV_STATE_DISABLED);
    ESP_LOGI(TAG, "OTA_PARTITION_UI_INSPECT_START slot=%d", index);
    auto inspection_failed = [this]() {
        Application::GetInstance().Schedule([this]() {
            ota_partition_switch_in_progress_ = false;
            ShowNotification("OTA check unavailable");
            StartOtaPartitionRefresh();
        });
    };
    auto* data = new (std::nothrow) OtaPartitionInspectTaskData;
    if (!data) {
        inspection_failed();
        return;
    }
    data->completion = [this, index](const OtaPartitionSwitcher::Snapshot& snapshot,
                                     bool success) {
        if (!success || !snapshot.slots[index].selectable) {
            ota_partition_switch_in_progress_ = false;
            ApplyOtaPartitionSnapshot(snapshot, success);
            ShowNotification(success ? snapshot.slots[index].reason : "OTA check failed");
            return;
        }
        ShowOtaPartitionDialog(index, snapshot.slots[index]);
    };
    if (xTaskCreatePinnedToCore(OtaPartitionInspectTask, "ota_part_inspect", 6144, data, 2,
                                nullptr, 0) != pdPASS) {
        delete data;
        inspection_failed();
    }
}

void LcdDisplay::ShowOtaPartitionDialog(int index,
                                        const OtaPartitionSwitcher::PartitionInfo& info) {
    DisplayLockGuard lock(this);
    if (ota_partition_dialog_ != nullptr) return;
    ota_partition_dialog_index_ = index;
    ota_partition_dialog_ = lv_obj_create(lv_layer_top());
    lv_obj_set_size(ota_partition_dialog_, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_style_bg_color(ota_partition_dialog_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(ota_partition_dialog_, LV_OPA_70, 0);
    lv_obj_set_style_border_width(ota_partition_dialog_, 0, 0);
    lv_obj_set_style_pad_all(ota_partition_dialog_, 0, 0);
    lv_obj_add_flag(ota_partition_dialog_, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t* card = lv_obj_create(ota_partition_dialog_);
    lv_obj_set_size(card, 390, 178);
    lv_obj_center(card);
    lv_obj_set_style_bg_color(card, kCard, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, kAccent, 0);
    lv_obj_set_style_radius(card, 14, 0);
    lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* text = lv_label_create(card);
    char message[180] = {};
    snprintf(message, sizeof(message), "Switch to OTA %d?\nVersion: %s\nThe device will restart.",
             index, info.version[0] ? info.version : "unknown");
    lv_label_set_text(text, message);
    lv_obj_set_style_text_font(text, &font_noto_sans_radio_16_4, 0);
    lv_obj_set_style_text_color(text, kText, 0);
    lv_obj_align(text, LV_ALIGN_TOP_MID, 0, 18);
    lv_obj_set_style_text_align(text, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t* cancel = lv_btn_create(card);
    lv_obj_set_size(cancel, 130, 40);
    lv_obj_align(cancel, LV_ALIGN_BOTTOM_LEFT, 20, -18);
    lv_obj_set_style_bg_color(cancel, kCardHi, 0);
    auto* cancel_label = lv_label_create(cancel);
    lv_label_set_text(cancel_label, "Cancel");
    lv_obj_center(cancel_label);
    lv_obj_add_event_cb(cancel, [](lv_event_t* event) {
        auto* display = static_cast<LcdDisplay*>(lv_event_get_user_data(event));
        if (display && lv_event_get_code(event) == LV_EVENT_CLICKED)
            display->CloseOtaPartitionDialog();
    }, LV_EVENT_CLICKED, this);

    lv_obj_t* restart = lv_btn_create(card);
    lv_obj_set_size(restart, 150, 40);
    lv_obj_align(restart, LV_ALIGN_BOTTOM_RIGHT, -20, -18);
    lv_obj_set_style_bg_color(restart, kAccent, 0);
    auto* restart_label = lv_label_create(restart);
    lv_label_set_text(restart_label, "Restart");
    lv_obj_center(restart_label);
    lv_obj_add_event_cb(restart, [](lv_event_t* event) {
        auto* display = static_cast<LcdDisplay*>(lv_event_get_user_data(event));
        if (!display || lv_event_get_code(event) != LV_EVENT_CLICKED) return;
        const int index = display->ota_partition_dialog_index_;
        display->CloseOtaPartitionDialog(false);
        Application::GetInstance().Schedule([display, index]() {
            std::string error;
            bool success = false;
            if (Application::GetInstance().GetDeviceState() == kDeviceStateUpgrading) {
                error = "ota_update_in_progress";
            } else {
                success = OtaPartitionSwitcher::SwitchTo(index, error);
            }
            Application::GetInstance().Schedule([display, success, error]() {
                display->ota_partition_switch_in_progress_ = false;
                if (!success) {
                    display->ShowNotification(std::string("OTA switch failed: ") + error);
                    display->StartOtaPartitionRefresh();
                    return;
                }
                display->ShowNotification("Boot partition changed. Restarting...");
                Application::GetInstance().Reboot();
            });
        });
    }, LV_EVENT_CLICKED, this);
}

void LcdDisplay::CloseOtaPartitionDialog(bool reset_operation) {
    if (ota_partition_dialog_ != nullptr) {
        lv_obj_del(ota_partition_dialog_);
        ota_partition_dialog_ = nullptr;
    }
    ota_partition_dialog_index_ = -1;
    if (reset_operation) {
        ota_partition_switch_in_progress_ = false;
        StartOtaPartitionRefresh();
    }
}

#endif

void LcdDisplay::SetupQuickSettingsOverlay(lv_obj_t* parent) {
    auto set_quick_settings_font = [](lv_obj_t* object) {
#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
        // The radio font contains the complete Cyrillic range, including Э.
        // Keep every Quick Settings label at its native 16 px size.
        lv_obj_set_style_text_font(object, &font_noto_sans_radio_16_4, 0);
        lv_obj_set_style_transform_scale(object, LV_SCALE_NONE, 0);
#else
        lv_obj_set_style_text_font(object, LV_FONT_DEFAULT, 0);
#endif
    };

    Settings settings("display");
    auto_brightness_enabled_ = settings.GetBool("auto_brightness", false);
    auto_brightness_zero_enabled_ = settings.GetBool("auto_dim_zero", false);
    const int saved_timeout = settings.GetInt("auto_dim_time", kDefaultAutoBrightnessTimeoutIndex);
    auto_brightness_timeout_index_ = static_cast<uint8_t>(std::clamp(
        saved_timeout, 0, static_cast<int>(sizeof(kAutoBrightnessTimeoutMs) /
                                            sizeof(kAutoBrightnessTimeoutMs[0])) - 1));
    last_display_activity_ms_ = lv_tick_get();

    for (lv_indev_t* indev = lv_indev_get_next(nullptr); indev != nullptr;
         indev = lv_indev_get_next(indev)) {
        lv_indev_add_event_cb(indev, [](lv_event_t* e) {
            auto display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
            if (display && lv_event_get_code(e) == LV_EVENT_PRESSED)
                display->RegisterDisplayActivity("LVGL_INDEV_PRESSED");
        }, LV_EVENT_PRESSED, this);
    }

    quick_settings_panel_ = lv_obj_create(parent);
    // Volume popup under the status bar, right-aligned below the speaker
    // icon: mute button, slider, value. The other rows created here move to
    // the settings menu.
    lv_obj_set_size(quick_settings_panel_, 260, 60);
    lv_obj_set_pos(quick_settings_panel_, 212, 38);
    lv_obj_set_style_bg_color(quick_settings_panel_, ui_theme::Active().quick_bg, 0);
    lv_obj_set_style_bg_opa(quick_settings_panel_, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(quick_settings_panel_, 14, 0);
    lv_obj_set_style_border_width(quick_settings_panel_, 2, 0);
    lv_obj_set_style_border_color(quick_settings_panel_, ui_theme::Active().quick_edge, 0);
    lv_obj_set_style_shadow_width(quick_settings_panel_, 0, 0);
    lv_obj_set_style_pad_all(quick_settings_panel_, 0, 0);
    lv_obj_set_scrollbar_mode(quick_settings_panel_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_remove_flag(quick_settings_panel_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(quick_settings_panel_, LV_OBJ_FLAG_HIDDEN);

    // Header Row: Title + Close Button
    lv_obj_t* header = lv_obj_create(quick_settings_panel_);
    lv_obj_set_size(header, 416, 40);
    lv_obj_align(header, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_opa(header, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(header, 0, 0);
    lv_obj_set_style_pad_all(header, 0, 0);
    lv_obj_remove_flag(header, LV_OBJ_FLAG_SCROLLABLE);


    lv_obj_t* close_btn = lv_btn_create(header);
    lv_obj_set_size(close_btn, 36, 36);
    lv_obj_align(close_btn, LV_ALIGN_RIGHT_MID, -5, 0);
    lv_obj_set_style_radius(close_btn, 18, 0);
    lv_obj_set_style_bg_color(close_btn, ui_theme::Active().track, 0);
    lv_obj_t* close_label = lv_label_create(close_btn);
    lv_label_set_text(close_label, "X");
    set_quick_settings_font(close_label);
    lv_obj_set_style_text_color(close_label, lv_color_hex(0xFFFFFF), 0);
    lv_obj_center(close_label);

    // Clock correction for a server time zone that differs from the user's:
    // [-]  "Время +1 ч"  [+], stored in NVS.
    // Built in its own row: the row is moved to the Screen settings page.
    qs_time_row_ = lv_obj_create(quick_settings_panel_);
    lv_obj_set_size(qs_time_row_, 396, 45);
    lv_obj_set_style_bg_opa(qs_time_row_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(qs_time_row_, 0, 0);
    lv_obj_set_style_pad_all(qs_time_row_, 0, 0);
    lv_obj_remove_flag(qs_time_row_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t* time_row = qs_time_row_;
    auto make_offset_button = [this, time_row, &set_quick_settings_font](const char* text, int x,
                                                                          int delta) {
        lv_obj_t* button = lv_btn_create(time_row);
        lv_obj_set_size(button, 36, 36);
        lv_obj_align(button, LV_ALIGN_LEFT_MID, x, 0);
        lv_obj_set_style_radius(button, 18, 0);
        lv_obj_set_style_bg_color(button, ui_theme::Active().track, 0);
        lv_obj_t* caption = lv_label_create(button);
        lv_label_set_text(caption, text);
        set_quick_settings_font(caption);
        lv_obj_set_style_text_color(caption, lv_color_hex(0xFFFFFF), 0);
        lv_obj_center(caption);
        lv_obj_set_user_data(button, reinterpret_cast<void*>(static_cast<intptr_t>(delta)));
        lv_obj_add_event_cb(button, [](lv_event_t* e) {
            auto display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
            auto target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
            const int step = static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(target)));
            if (display) display->AdjustTimeOffset(step);
        }, LV_EVENT_CLICKED, this);
    };
    make_offset_button("-", 10, -1);
    time_offset_label_ = lv_label_create(time_row);
    lv_obj_set_width(time_offset_label_, 112);
    lv_obj_set_style_text_align(time_offset_label_, LV_TEXT_ALIGN_CENTER, 0);
    set_quick_settings_font(time_offset_label_);
    lv_obj_set_style_text_color(time_offset_label_, lv_color_hex(0xFFFFFF), 0);
    lv_obj_align(time_offset_label_, LV_ALIGN_LEFT_MID, 50, 0);
    make_offset_button("+", 166, 1);
    UpdateTimeOffsetLabel();

    lv_obj_add_event_cb(close_btn, [](lv_event_t* e) {
        auto display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
        if (display) display->ToggleQuickSettings();
    }, LV_EVENT_CLICKED, this);

    // Volume Row (Anchored at X=95 to avoid label overlap)
    lv_obj_t* vol_row = lv_obj_create(quick_settings_panel_);
    lv_obj_set_size(vol_row, 256, 56);
    lv_obj_align(vol_row, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_opa(vol_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(vol_row, 0, 0);
    lv_obj_set_style_pad_all(vol_row, 0, 0);
    lv_obj_remove_flag(vol_row, LV_OBJ_FLAG_SCROLLABLE);

    // Mute / restore button.
    lv_obj_t* mute_btn = lv_btn_create(vol_row);
    lv_obj_set_size(mute_btn, 44, 44);
    lv_obj_align(mute_btn, LV_ALIGN_LEFT_MID, 6, 0);
    lv_obj_set_style_radius(mute_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(mute_btn, ui_theme::Active().track, 0);
    lv_obj_set_style_bg_color(mute_btn, ui_theme::Active().accent2, LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(mute_btn, 0, 0);
    lv_obj_set_style_pad_all(mute_btn, 0, 0);
    volume_mute_icon_ = lv_label_create(mute_btn);
    lv_label_set_text(volume_mute_icon_, MATERIAL_SYMBOLS_VOLUME_UP);
    lv_obj_set_style_text_font(volume_mute_icon_, &BUILTIN_ICON_FONT, 0);
    lv_obj_set_style_text_color(volume_mute_icon_, lv_color_hex(0xFFFFFF), 0);
    lv_obj_center(volume_mute_icon_);
    lv_obj_add_event_cb(mute_btn, [](lv_event_t* e) {
        auto display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
        if (!display) return;
        display->ToggleMute();
        display->SyncVolumePopup();
        display->RestartVolumePopupTimer();
    }, LV_EVENT_CLICKED, this);

    volume_slider_ = lv_slider_create(vol_row);
    lv_obj_set_size(volume_slider_, 136, 12);
    lv_obj_align(volume_slider_, LV_ALIGN_LEFT_MID, 64, 0);
    lv_obj_set_ext_click_area(volume_slider_, 14);
    lv_slider_set_range(volume_slider_, 0, 100);
    auto codec = Board::GetInstance().GetAudioCodec();
    int cur_vol = codec ? codec->output_volume() : 0;
    lv_slider_set_value(volume_slider_, cur_vol, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(volume_slider_, ui_theme::Active().track, LV_PART_MAIN);
    lv_obj_set_style_bg_color(volume_slider_, ui_theme::Active().accent2, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(volume_slider_, ui_theme::Active().knob, LV_PART_KNOB);

    volume_val_label_ = lv_label_create(vol_row);
    lv_label_set_text_fmt(volume_val_label_, "%d%%", cur_vol);
    set_quick_settings_font(volume_val_label_);
    lv_obj_set_style_text_color(volume_val_label_, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_width(volume_val_label_, 46);
    lv_obj_set_style_text_align(volume_val_label_, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(volume_val_label_, LV_ALIGN_RIGHT_MID, -6, 0);
    // The popup closes by itself (or by the speaker icon): no header, no X.
    lv_obj_add_flag(header, LV_OBJ_FLAG_HIDDEN);

    lv_obj_add_event_cb(volume_slider_, [](lv_event_t* e) {
        auto display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
        auto slider = (const lv_obj_t*)lv_event_get_target(e);
        int val = lv_slider_get_value(slider);
        auto c = Board::GetInstance().GetAudioCodec();
        if (c) c->SetOutputVolume(val);
        if (display) {
            display->SyncVolumePopup();
            display->RestartVolumePopupTimer();
        }
    }, LV_EVENT_VALUE_CHANGED, this);
    lv_obj_add_event_cb(volume_slider_, [](lv_event_t* e) {
        auto codec = Board::GetInstance().GetAudioCodec();
        if (codec) codec->PersistOutputVolume();
        auto display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
        if (display) display->RestartVolumePopupTimer();
    }, LV_EVENT_RELEASED, this);

    // Brightness Row (Anchored at X=95 to avoid label overlap)
    lv_obj_t* bright_row = lv_obj_create(quick_settings_panel_);
    qs_bright_row_ = bright_row;
    lv_obj_set_size(bright_row, 416, 45);
    lv_obj_align(bright_row, LV_ALIGN_TOP_MID, 0, 95);
    lv_obj_set_style_bg_opa(bright_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(bright_row, 0, 0);
    lv_obj_set_style_pad_all(bright_row, 0, 0);
    lv_obj_remove_flag(bright_row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* bright_icon = lv_label_create(bright_row);
    lv_label_set_text(bright_icon, Lang::Strings::UI_SCREEN);
    lv_obj_set_width(bright_icon, 100);
    lv_obj_set_style_pad_left(bright_icon, 4, 0);
    set_quick_settings_font(bright_icon);
    lv_obj_set_style_text_color(bright_icon, lv_color_hex(0xFFFFFF), 0);
    lv_obj_align(bright_icon, LV_ALIGN_LEFT_MID, 0, 0);

    brightness_slider_ = lv_slider_create(bright_row);
    lv_obj_set_size(brightness_slider_, 220, 16);
    lv_obj_align(brightness_slider_, LV_ALIGN_LEFT_MID, 95, 0);
    lv_slider_set_range(brightness_slider_, 10, 100);
    auto bl = Board::GetInstance().GetBacklight();
    int cur_bright = bl ? bl->brightness() : 100;
    lv_slider_set_value(brightness_slider_, cur_bright, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(brightness_slider_, ui_theme::Active().track, LV_PART_MAIN);
    lv_obj_set_style_bg_color(brightness_slider_, ui_theme::Active().accent2, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(brightness_slider_, ui_theme::Active().knob, LV_PART_KNOB);

    brightness_val_label_ = lv_label_create(bright_row);
    lv_label_set_text_fmt(brightness_val_label_, "%d%%", cur_bright);
    set_quick_settings_font(brightness_val_label_);
    lv_obj_set_style_text_color(brightness_val_label_, lv_color_hex(0xFFFFFF), 0);
    lv_obj_align(brightness_val_label_, LV_ALIGN_LEFT_MID, 330, 0);

    lv_obj_add_event_cb(brightness_slider_, [](lv_event_t* e) {
        auto display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
        auto slider = (const lv_obj_t*)lv_event_get_target(e);
        int val = lv_slider_get_value(slider);
        auto b = Board::GetInstance().GetBacklight();
        if (b) b->SetBrightness(val, true);
        if (display && display->brightness_val_label_) {
            lv_label_set_text_fmt(display->brightness_val_label_, "%d%%", val);
        }
    }, LV_EVENT_VALUE_CHANGED, this);

    // Auto brightness row
    lv_obj_t* auto_row = lv_obj_create(quick_settings_panel_);
    qs_auto_row_ = auto_row;
    lv_obj_set_size(auto_row, 416, 45);
    lv_obj_align(auto_row, LV_ALIGN_TOP_MID, 0, 145);
    lv_obj_set_style_bg_opa(auto_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(auto_row, 0, 0);
    lv_obj_set_style_pad_all(auto_row, 0, 0);
    lv_obj_remove_flag(auto_row, LV_OBJ_FLAG_SCROLLABLE);

    auto_brightness_button_ = lv_btn_create(auto_row);
    lv_obj_set_size(auto_brightness_button_, 42, 40);
    lv_obj_align(auto_brightness_button_, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_set_style_radius(auto_brightness_button_, 10, 0);
    lv_obj_set_style_border_width(auto_brightness_button_, 0, 0);
    auto* auto_icon = lv_label_create(auto_brightness_button_);
    lv_label_set_text(auto_icon, MATERIAL_SYMBOLS_BRIGHTNESS_6);
    lv_obj_set_style_text_font(auto_icon, &BUILTIN_ICON_FONT, 0);
    lv_obj_set_style_text_color(auto_icon, kText, 0);
    lv_obj_center(auto_icon);
    lv_obj_add_event_cb(auto_brightness_button_, [](lv_event_t* e) {
        auto display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
        if (display) display->SetAutoBrightnessEnabled(!display->auto_brightness_enabled_);
    }, LV_EVENT_CLICKED, this);

    auto_brightness_timeout_label_ = lv_label_create(auto_row);
    lv_obj_set_size(auto_brightness_timeout_label_, 52, 40);
    set_quick_settings_font(auto_brightness_timeout_label_);
    lv_obj_set_style_text_color(auto_brightness_timeout_label_, kText, 0);
    lv_obj_set_style_text_align(auto_brightness_timeout_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(auto_brightness_timeout_label_, LV_ALIGN_LEFT_MID, 50, 0);

    auto make_timeout_button = [this, auto_row](const char* icon, int x, int delta) {
        auto button = lv_btn_create(auto_row);
        lv_obj_set_size(button, 38, 38);
        lv_obj_align(button, LV_ALIGN_LEFT_MID, x, 0);
        lv_obj_set_style_radius(button, 9, 0);
        lv_obj_set_style_bg_color(button, kCard, 0);
        lv_obj_set_style_border_width(button, 0, 0);
        auto label = lv_label_create(button);
        lv_label_set_text(label, icon);
        lv_obj_set_style_text_font(label, &BUILTIN_ICON_FONT, 0);
        lv_obj_set_style_text_color(label, kText, 0);
        lv_obj_center(label);
        if (delta < 0) {
            lv_obj_add_event_cb(button, [](lv_event_t* e) {
                auto display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
                if (display) display->AdjustAutoBrightnessTimeout(-1);
            }, LV_EVENT_CLICKED, this);
        } else {
            lv_obj_add_event_cb(button, [](lv_event_t* e) {
                auto display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
                if (display) display->AdjustAutoBrightnessTimeout(1);
            }, LV_EVENT_CLICKED, this);
        }
    };
    make_timeout_button(MATERIAL_SYMBOLS_KEYBOARD_ARROW_LEFT, 110, -1);
    make_timeout_button(MATERIAL_SYMBOLS_KEYBOARD_ARROW_RIGHT, 154, 1);

    auto_brightness_zero_button_ = lv_btn_create(auto_row);
    lv_obj_set_size(auto_brightness_zero_button_, 52, 38);
    lv_obj_align(auto_brightness_zero_button_, LV_ALIGN_LEFT_MID, 208, 0);
    lv_obj_set_style_radius(auto_brightness_zero_button_, 9, 0);
    lv_obj_set_style_border_width(auto_brightness_zero_button_, 0, 0);
    auto zero_label = lv_label_create(auto_brightness_zero_button_);
    lv_label_set_text(zero_label, "0%");
    set_quick_settings_font(zero_label);
    lv_obj_set_style_text_color(zero_label, kText, 0);
    lv_obj_center(zero_label);
    lv_obj_add_event_cb(auto_brightness_zero_button_, [](lv_event_t* e) {
        auto display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
        if (display) {
            display->SetAutoBrightnessZeroEnabled(!display->auto_brightness_zero_enabled_);
        }
    }, LV_EVENT_CLICKED, this);
    UpdateAutoBrightnessControls();

#if CONFIG_BOARD_TYPE_FREENOVE_FNK0104S || CONFIG_BOARD_TYPE_FREENOVE_FNK0104B
    // Home Assistant settings server stays hidden until Quick Settings is opened.
    lv_obj_t* ha_row = lv_obj_create(quick_settings_panel_);
    qs_ha_row_ = ha_row;
    lv_obj_set_size(ha_row, 416, 45);
    lv_obj_align(ha_row, LV_ALIGN_TOP_MID, 0, 195);
    lv_obj_set_style_bg_opa(ha_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ha_row, 0, 0);
    lv_obj_set_style_pad_all(ha_row, 0, 0);
    lv_obj_remove_flag(ha_row, LV_OBJ_FLAG_SCROLLABLE);

    ha_settings_button_ = lv_btn_create(ha_row);
    lv_obj_set_size(ha_settings_button_, 150, 40);
    lv_obj_align(ha_settings_button_, LV_ALIGN_LEFT_MID, 10, 0);
    lv_obj_set_style_radius(ha_settings_button_, 10, 0);
    lv_obj_set_style_bg_color(ha_settings_button_, kCard, 0);
    lv_obj_set_style_border_width(ha_settings_button_, 0, 0);
    auto* ha_caption = lv_label_create(ha_settings_button_);
    lv_label_set_text(ha_caption, Lang::Strings::UI_SET_UP);
    set_quick_settings_font(ha_caption);
    lv_obj_set_style_text_color(ha_caption, kText, 0);
    lv_obj_center(ha_caption);
    lv_obj_add_event_cb(ha_settings_button_, [](lv_event_t* e) {
        if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
        auto* display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
        if (display != nullptr) display->ToggleHomeAssistantSettingsServer();
    }, LV_EVENT_CLICKED, this);

    auto make_ota_partition_button = [ha_row, &set_quick_settings_font](lv_obj_t** target,
                                                                         const char* text, int x) {
        *target = lv_btn_create(ha_row);
        lv_obj_set_size(*target, 96, 40);
        lv_obj_align(*target, LV_ALIGN_LEFT_MID, x, 0);
        lv_obj_set_style_radius(*target, 10, 0);
        lv_obj_set_style_bg_color(*target, kCard, 0);
        lv_obj_set_style_border_width(*target, 0, 0);
        auto* caption = lv_label_create(*target);
        lv_label_set_text(caption, text);
        set_quick_settings_font(caption);
        lv_obj_set_style_text_color(caption, kText, 0);
        lv_obj_center(caption);
        lv_obj_add_state(*target, LV_STATE_DISABLED);
    };
    make_ota_partition_button(&ota0_partition_button_, "OTA 0", 170);
    make_ota_partition_button(&ota1_partition_button_, "OTA 1", 272);
    lv_obj_add_event_cb(ota0_partition_button_, [](lv_event_t* e) {
        if (lv_event_get_code(e) == LV_EVENT_CLICKED) {
            auto* display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
            if (display) display->StartOtaPartitionSwitch(0);
        }
    }, LV_EVENT_CLICKED, this);
    lv_obj_add_event_cb(ota1_partition_button_, [](lv_event_t* e) {
        if (lv_event_get_code(e) == LV_EVENT_CLICKED) {
            auto* display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
            if (display) display->StartOtaPartitionSwitch(1);
        }
    }, LV_EVENT_CLICKED, this);
    StartOtaPartitionRefresh();
#endif

    // OTA actions are explicit. Opening Quick Settings never performs network work.
    ota_update_row_ = lv_obj_create(quick_settings_panel_);
    lv_obj_set_size(ota_update_row_, 416, 45);
    lv_obj_align(ota_update_row_, LV_ALIGN_TOP_MID, 0, 245);
    lv_obj_set_style_bg_opa(ota_update_row_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ota_update_row_, 0, 0);
    lv_obj_set_style_pad_all(ota_update_row_, 0, 0);
    lv_obj_remove_flag(ota_update_row_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(ota_update_row_, LV_OBJ_FLAG_HIDDEN);

    ota_update_version_label_ = lv_label_create(ota_update_row_);
    lv_label_set_text(ota_update_version_label_, Lang::Strings::UI_NOT_CHECKED);
    lv_obj_set_width(ota_update_version_label_, 170);
    lv_label_set_long_mode(ota_update_version_label_, LV_LABEL_LONG_DOT);
    set_quick_settings_font(ota_update_version_label_);
    lv_obj_set_style_text_color(ota_update_version_label_, kText, 0);
    lv_obj_align(ota_update_version_label_, LV_ALIGN_LEFT_MID, 4, 0);

    ota_check_button_ = lv_btn_create(ota_update_row_);
    lv_obj_set_size(ota_check_button_, 104, 40);
    lv_obj_align(ota_check_button_, LV_ALIGN_LEFT_MID, 178, 0);
    lv_obj_set_style_radius(ota_check_button_, 10, 0);
    lv_obj_set_style_bg_color(ota_check_button_, kCard, 0);
    ota_check_button_label_ = lv_label_create(ota_check_button_);
    lv_label_set_text(ota_check_button_label_, Lang::Strings::UI_CHECK);
    set_quick_settings_font(ota_check_button_label_);
    lv_obj_set_style_text_color(ota_check_button_label_, kText, 0);
    lv_obj_center(ota_check_button_label_);
    lv_obj_add_event_cb(ota_check_button_, [](lv_event_t* e) {
        if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
        auto* display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
        if (display) display->StartOtaCheck();
    }, LV_EVENT_CLICKED, this);

    ota_update_button_ = lv_btn_create(ota_update_row_);
    lv_obj_set_size(ota_update_button_, 108, 40);
    lv_obj_align(ota_update_button_, LV_ALIGN_RIGHT_MID, -4, 0);
    lv_obj_set_style_radius(ota_update_button_, 10, 0);
    lv_obj_set_style_bg_color(ota_update_button_, kAccent, 0);
    lv_obj_set_style_border_width(ota_update_button_, 0, 0);
    ota_update_button_label_ = lv_label_create(ota_update_button_);
    lv_label_set_text(ota_update_button_label_, Lang::Strings::UI_UPDATE);
    set_quick_settings_font(ota_update_button_label_);
    lv_obj_set_style_text_color(ota_update_button_label_, kOnAccent, 0);
    lv_obj_center(ota_update_button_label_);
    lv_obj_add_state(ota_update_button_, LV_STATE_DISABLED);
    lv_obj_add_event_cb(ota_update_button_, [](lv_event_t* e) {
        if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
        auto* display = static_cast<LcdDisplay*>(lv_event_get_user_data(e));
        if (!display || display->ota_install_requested_ ||
            !CustomOtaPolicy::IsUpdateAvailable()) {
            return;
        }
        const auto& metadata = CustomOtaPolicy::GetStableUpdateMetadata();
        if (metadata.version[0] == '\0' || metadata.size == 0 || metadata.sha256[0] == '\0' ||
            metadata.url[0] == '\0' || metadata.board[0] == '\0' || metadata.chip[0] == '\0' ||
            metadata.language_change || strcmp(metadata.language, CustomOtaPolicy::LanguageKey()) != 0) {
            ESP_LOGW(TAG, "OTA_UI_INSTALL_REJECTED reason=invalid_metadata");
            return;
        }
        display->ota_install_requested_ = true;
        lv_obj_add_state(display->ota_update_button_, LV_STATE_DISABLED);
        lv_label_set_text(display->ota_update_button_label_, Lang::Strings::UI_RESTARTING);
        ESP_LOGI(TAG, "OTA_UI_INSTALL_TAP version=%s", metadata.version);
        if (!CustomOtaPolicy::RequestFirmwareInstall()) {
            display->ota_install_requested_ = false;
            lv_obj_clear_state(display->ota_update_button_, LV_STATE_DISABLED);
            lv_label_set_text(display->ota_update_button_label_, Lang::Strings::UI_UPDATE);
        }
    }, LV_EVENT_CLICKED, this);
}

bool LcdDisplay::IsStationFavorite(const std::string& uuid) {
    if (uuid.empty()) {
        favorite_station_cached_ = false;
        favorite_station_uuid_[0] = '\0';
        return false;
    }
    if (!favorite_station_cached_ || uuid != favorite_station_uuid_) {
        SetStationFavoriteCache(uuid, RadioStorage::GetInstance().ContainsFavoriteUuid(uuid));
    }
    return favorite_station_is_favorite_;
}

void LcdDisplay::SetStationFavoriteCache(const std::string& uuid, bool is_favorite) {
    std::strncpy(favorite_station_uuid_, uuid.c_str(), sizeof(favorite_station_uuid_) - 1);
    favorite_station_uuid_[sizeof(favorite_station_uuid_) - 1] = '\0';
    favorite_station_cached_ = !uuid.empty();
    favorite_station_is_favorite_ = is_favorite;
}
