// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#pragma once

#include <lvgl.h>

// The flip clock screensaver: hours, minutes and seconds on three cards that
// turn over, the date and a row of weather cards under them. It works in panel pixels and fits
// itself to the panel width. LVGL task only.
class FlipClock {
public:
    struct Style {
        lv_color_t accent, text, muted;
        const lv_font_t* date_font;
        const lv_font_t* sky_font;
        const lv_font_t* city_font;
    };
    void Create(lv_obj_t* parent, const Style& style);
    lv_obj_t* Root() const { return root_; }
    void SetDate(const char* text) { lv_label_set_text(date_, text); }
    // The card for the weather icon; the owner draws it.
    lv_obj_t* IconCard() const { return icon_card_; }
    static lv_color_t CardColour();
    void SetWeather(int degrees, const char* sky, const char* city);
    void HideWeather() { lv_obj_add_flag(weather_, LV_OBJ_FLAG_HIDDEN); }
    // Where the weather stands, in panel pixels: its place may be used for something else.
    int32_t WeatherY() const { return lv_obj_get_style_y(weather_, LV_PART_MAIN); }
    int32_t WeatherHeight() const { return lv_obj_get_style_height(weather_, LV_PART_MAIN); }
    // Shows the current time and follows it until Stop().
    void Start();
    void Stop();

private:
    // A whole card drawn at some height; only one half of it is visible.
    struct Face {
        lv_obj_t* card = nullptr;
        lv_obj_t* digits[2] = {};
    };
    struct Card {
        FlipClock* clock = nullptr;
        Face upper, lower;            // at rest
        Face upper_flap, lower_flap;  // the turning leaf
        int value = -1;
    };

    void CreateWeather(const Style& style, int32_t x, int32_t y, int32_t width, bool two_rows);
    Face CreateFace(lv_obj_t* half, lv_color_t accent);
    void SetFaceValue(Face& face, int value);
    void PlaceFlap(Face& face, int32_t scale, bool lower);
    void SetValue(Card& card, int value, bool animate);
    void Tick(bool animate);
    void OnTimer();
    void CountFrame(int32_t progress);
    static void AnimateCard(void* var, int32_t progress);

    lv_obj_t* root_ = nullptr;
    lv_obj_t* date_ = nullptr;
    lv_obj_t* weather_ = nullptr;
    lv_obj_t* icon_card_ = nullptr;
    lv_obj_t* temperature_card_ = nullptr;
    lv_obj_t* temperature_[4] = {};  // sign, two digits, degree
    lv_obj_t* sky_ = nullptr;
    lv_obj_t* city_ = nullptr;
    lv_timer_t* timer_ = nullptr;
    Card cards_[3];
    int32_t side_ = 0;  // a card is a square
    int32_t digit_y_ = 0;
    bool large_ = false;
    bool time_valid_ = false;
    // How smooth the seconds turn, logged once a minute.
    uint32_t last_frame_ms_ = 0;
    uint32_t worst_gap_ms_ = 0;
    uint32_t frames_ = 0;
    uint32_t turns_ = 0;
};
