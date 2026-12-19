// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "flip_clock.h"

#include <algorithm>
#include <cstdlib>
#include <ctime>

#include <esp_log.h>
#include <sys/time.h>

#include "flip_glyphs.h"
#include "time_offset.h"

namespace {
constexpr uint32_t kCardColour = 0x242424;
constexpr char kTag[] = "FlipClock";
constexpr uint32_t kFlipMs = 400;
constexpr int32_t kProgressMax = 2 * LV_SCALE_NONE;  // the leaf goes down, then opens below
constexpr int32_t kMinScale = LV_SCALE_NONE / 16;    // a thinner leaf is not drawn

lv_obj_t* Box(lv_obj_t* parent, int32_t x, int32_t y, int32_t w, int32_t h) {
    lv_obj_t* box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_pos(box, x, y);
    lv_obj_set_size(box, w, h);
    lv_obj_remove_flag(box, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    return box;
}

lv_obj_t* CardBox(lv_obj_t* parent, int32_t x, int32_t y, int32_t w, int32_t h, int32_t radius) {
    lv_obj_t* card = Box(parent, x, y, w, h);
    lv_obj_set_style_bg_color(card, lv_color_hex(kCardColour), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, radius, 0);
    return card;
}

void Slit(lv_obj_t* parent, int32_t x, int32_t y, int32_t w, int32_t h) {
    lv_obj_t* slit = Box(parent, x, y, w, h);
    lv_obj_set_style_bg_color(slit, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(slit, LV_OPA_COVER, 0);
}

lv_obj_t* Text(lv_obj_t* parent, int32_t x, int32_t y, int32_t w, const lv_font_t* font, lv_color_t colour) {
    lv_obj_t* label = lv_label_create(parent);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_width(label, w);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, colour, 0);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(label, "");
    return label;
}
}  // namespace

void FlipClock::Create(lv_obj_t* parent, const Style& style) {
    const int32_t width = lv_display_get_horizontal_resolution(nullptr);
    const int32_t height = lv_display_get_vertical_resolution(nullptr);
    const bool portrait = height > width;
    large_ = !portrait;
    // Panels 480, 320 and 240 px wide.
    auto by_width = [width](int32_t wide, int32_t middle, int32_t narrow) {
        return width >= 480 ? wide : width >= 320 ? middle : narrow;
    };
    side_ = by_width(132, 88, 66);
    const int32_t gap = by_width(20, 14, 10);
    const int32_t hinge = by_width(4, 2, 2);
    // Centred on the panel. Landscape: the playing source has the strip above
    // the cards.
    const int32_t y = by_width(40, portrait ? 92 : 34, 54);
    const int32_t date_space = by_width(46, portrait ? 74 : 39, 50);
    const int32_t row_width = 3 * side_ + 2 * gap;
    const int32_t left = (width - row_width) / 2;
    digit_y_ = (side_ - static_cast<int32_t>(FlipGlyph(large_, 0)->header.h)) / 2;

    root_ = Box(parent, 0, 0, width, height);
    int32_t x = left;
    for (auto& card : cards_) {
        card.clock = this;
        // Each half clips the whole cards inside it.
        lv_obj_t* upper = Box(root_, x, y, side_, side_ / 2);
        lv_obj_t* lower = Box(root_, x, y + side_ / 2, side_, side_ / 2);
        card.upper = CreateFace(upper, style.accent);
        card.lower = CreateFace(lower, style.accent);
        lv_obj_set_y(card.lower.card, -side_ / 2);
        card.upper_flap = CreateFace(upper, style.accent);
        card.lower_flap = CreateFace(lower, style.accent);
        lv_obj_add_flag(card.upper_flap.card, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(card.lower_flap.card, LV_OBJ_FLAG_HIDDEN);
        Slit(root_, x, y + (side_ - hinge) / 2, side_, hinge);
        x += side_ + gap;
    }

    date_ = Text(root_, 0, y + side_ + (date_space - lv_font_get_line_height(style.date_font)) / 2, width,
                 style.date_font, style.accent);
    CreateWeather(style, left, y + side_ + date_space, row_width, portrait);
}

// The icon, the temperature, and the sky over the city. Portrait: the last
// card has a row of its own.
void FlipClock::CreateWeather(const Style& style, int32_t x, int32_t y, int32_t width, bool two_rows) {
    const bool small = width < (two_rows ? 250 : 400);
    const int32_t h = small ? 44 : 62;
    const int32_t gap = small ? 8 : 10;
    const int32_t icon_w = two_rows ? (width - gap) / 2 : h;
    const int32_t temperature_w = two_rows ? icon_w : (small ? 72 : 104);
    const int32_t text_w = two_rows ? width : width - icon_w - temperature_w - 2 * gap;
    const int32_t radius = small ? 6 : 8;

    weather_ = Box(root_, x, y, width, two_rows ? 2 * h + gap : h);
    lv_obj_add_flag(weather_, LV_OBJ_FLAG_HIDDEN);
    icon_card_ = CardBox(weather_, 0, 0, icon_w, h, radius);
    Slit(icon_card_, 0, h / 2 - 1, icon_w, 2);  // under the icon

    temperature_card_ = CardBox(weather_, icon_w + gap, 0, temperature_w, h, radius);
    for (auto& glyph : temperature_) {
        glyph = lv_image_create(temperature_card_);
        lv_obj_set_y(glyph, (h - static_cast<int32_t>(FlipTemperatureGlyph(0)->header.h)) / 2);
        lv_obj_set_style_image_recolor(glyph, style.accent, 0);
        lv_obj_set_style_image_recolor_opa(glyph, LV_OPA_COVER, 0);
    }
    Slit(temperature_card_, 0, h / 2 - 1, temperature_w, 2);

    lv_obj_t* card = CardBox(weather_, two_rows ? 0 : width - text_w, two_rows ? h + gap : 0, text_w, h, radius);
    Slit(card, 0, h / 2 - 1, text_w, 2);
    auto line = [&](int32_t top, const lv_font_t* font, lv_color_t colour) {
        auto label = Text(card, 6, top + (h / 2 - lv_font_get_line_height(font)) / 2, text_w - 12, font, colour);
        lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
        lv_obj_set_height(label, lv_font_get_line_height(font));
        return label;
    };
    sky_ = line(0, style.sky_font, style.text);
    city_ = line(h / 2, style.city_font, style.muted);
}

lv_color_t FlipClock::CardColour() { return lv_color_hex(kCardColour); }

void FlipClock::SetWeather(int degrees, const char* sky, const char* city) {
    const int value = std::min(std::abs(degrees), 99);
    int glyphs[4];
    int count = 0;
    if (degrees != 0) glyphs[count++] = degrees < 0 ? 10 : 11;
    if (value >= 10) glyphs[count++] = value / 10;
    glyphs[count++] = value % 10;
    glyphs[count++] = 12;
    int32_t total = 0;
    for (int i = 0; i < count; ++i) total += FlipTemperatureGlyph(glyphs[i])->header.w;
    lv_obj_update_layout(temperature_card_);
    int32_t x = (lv_obj_get_width(temperature_card_) - total) / 2;
    for (int i = 0; i < 4; ++i) {
        lv_obj_set_flag(temperature_[i], LV_OBJ_FLAG_HIDDEN, i >= count);
        if (i >= count) continue;
        const lv_image_dsc_t* glyph = FlipTemperatureGlyph(glyphs[i]);
        lv_image_set_src(temperature_[i], glyph);
        lv_obj_set_x(temperature_[i], x);
        x += glyph->header.w;
    }
    lv_label_set_text(sky_, sky);
    lv_label_set_text(city_, city);
    lv_obj_remove_flag(weather_, LV_OBJ_FLAG_HIDDEN);
}

FlipClock::Face FlipClock::CreateFace(lv_obj_t* half, lv_color_t accent) {
    Face face;
    face.card = CardBox(half, 0, 0, side_, side_, side_ / 10);
    const int32_t digit_w = FlipGlyph(large_, 0)->header.w;
    for (int i = 0; i < 2; ++i) {
        lv_obj_t* digit = lv_image_create(face.card);
        lv_image_set_src(digit, FlipGlyph(large_, 0));
        lv_image_set_pivot(digit, 0, 0);
        lv_obj_set_pos(digit, side_ / 2 + (i - 1) * digit_w, digit_y_);
        lv_obj_set_style_image_recolor(digit, accent, 0);
        lv_obj_set_style_image_recolor_opa(digit, LV_OPA_COVER, 0);
        face.digits[i] = digit;
    }
    return face;
}

void FlipClock::SetFaceValue(Face& face, int value) {
    lv_image_set_src(face.digits[0], FlipGlyph(large_, value / 10));
    lv_image_set_src(face.digits[1], FlipGlyph(large_, value % 10));
    for (auto digit : face.digits) lv_obj_set_style_opa(digit, time_valid_ ? LV_OPA_COVER : LV_OPA_30, 0);
}

// The card squeezed towards the hinge, which stays in the middle.
void FlipClock::PlaceFlap(Face& face, int32_t scale, bool lower) {
    if (scale < kMinScale) {
        lv_obj_add_flag(face.card, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    const int32_t above_hinge = side_ / 2 * scale / LV_SCALE_NONE;
    lv_obj_set_y(face.card, lower ? -above_hinge : side_ / 2 - above_hinge);
    lv_obj_set_height(face.card, side_ * scale / LV_SCALE_NONE);
    for (auto digit : face.digits) {
        lv_image_set_scale_y(digit, static_cast<uint32_t>(scale));
        lv_obj_set_y(digit, digit_y_ * scale / LV_SCALE_NONE);
    }
    lv_obj_remove_flag(face.card, LV_OBJ_FLAG_HIDDEN);
}

void FlipClock::AnimateCard(void* var, int32_t progress) {
    auto& card = *static_cast<Card*>(var);
    auto& clock = *card.clock;
    if (&card == &clock.cards_[2]) clock.CountFrame(progress);
    clock.PlaceFlap(card.upper_flap, LV_SCALE_NONE - progress, false);
    if (progress >= kProgressMax) {
        clock.SetFaceValue(card.lower, card.value);
        lv_obj_add_flag(card.lower_flap.card, LV_OBJ_FLAG_HIDDEN);
    } else {
        clock.PlaceFlap(card.lower_flap, progress - LV_SCALE_NONE, true);
    }
}

void FlipClock::SetValue(Card& card, int value, bool animate) {
    if (animate && value == card.value) return;
    lv_anim_delete(&card, AnimateCard);
    const int old_value = card.value;
    card.value = value;
    SetFaceValue(card.upper, value);
    if (!animate || old_value < 0) {
        AnimateCard(&card, kProgressMax);
        return;
    }
    SetFaceValue(card.lower, old_value);
    SetFaceValue(card.upper_flap, old_value);
    SetFaceValue(card.lower_flap, value);
    AnimateCard(&card, 0);  // the old leaf covers the new digits at once
    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, &card);
    lv_anim_set_exec_cb(&anim, AnimateCard);
    lv_anim_set_values(&anim, 0, kProgressMax);
    lv_anim_set_duration(&anim, kFlipMs);
    lv_anim_set_path_cb(&anim, lv_anim_path_ease_in_out);
    lv_anim_start(&anim);
}

void FlipClock::Tick(bool animate) {
    struct tm local{};
    TimeOffset::ToLocalTime(time(nullptr), &local);
    const bool valid = local.tm_year >= 2025 - 1900;
    if (valid != time_valid_) {
        time_valid_ = valid;
        animate = false;
    }
    SetValue(cards_[0], valid ? local.tm_hour : 0, animate);
    SetValue(cards_[1], valid ? local.tm_min : 0, animate);
    SetValue(cards_[2], valid ? std::min(local.tm_sec, 59) : 0, animate);
}

// Right at the start of each second.
void FlipClock::OnTimer() {
    Tick(true);
    struct timeval now{};
    gettimeofday(&now, nullptr);
    const uint32_t ms = static_cast<uint32_t>(now.tv_usec / 1000);
    lv_timer_set_period(timer_, 1000 - ms + 2);
}

void FlipClock::CountFrame(int32_t progress) {
    const uint32_t now = lv_tick_get();
    if (progress > 0) {
        worst_gap_ms_ = std::max(worst_gap_ms_, now - last_frame_ms_);
        ++frames_;
    }
    last_frame_ms_ = now;
    if (progress >= kProgressMax && ++turns_ >= 60) {
        ESP_LOGI(kTag, "FLIP_STATS turns=%u frames_per_turn=%u worst_gap_ms=%u", static_cast<unsigned>(turns_),
                 static_cast<unsigned>(frames_ / turns_), static_cast<unsigned>(worst_gap_ms_));
        turns_ = frames_ = worst_gap_ms_ = 0;
    }
}

void FlipClock::Start() {
    Tick(false);
    last_frame_ms_ = lv_tick_get();
    turns_ = frames_ = worst_gap_ms_ = 0;
    if (timer_ == nullptr) {
        timer_ = lv_timer_create([](lv_timer_t* timer) {
            static_cast<FlipClock*>(lv_timer_get_user_data(timer))->OnTimer();
        }, 10, this);
    }
}

void FlipClock::Stop() {
    if (timer_ != nullptr) lv_timer_delete(timer_);
    timer_ = nullptr;
    for (auto& card : cards_) {
        // A leaf stopped half-way ends its turn.
        if (lv_anim_delete(&card, AnimateCard)) AnimateCard(&card, kProgressMax);
    }
}
