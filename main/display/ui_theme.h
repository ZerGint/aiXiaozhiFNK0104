// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#pragma once

// Colour themes of the ES3C boards (the same four as on the ESP32-P4 player).
// The active theme is read once from NVS (namespace "display", key "ui_theme_v2") at the first use and
// stays until the next boot: choosing a theme in the settings stores the choice, a restart applies it.

#include <cstdint>

#include <lvgl.h>

#include "assets/lang_config.h"
#include "settings.h"

namespace ui_theme {

struct Palette {
    const char* name;
    uint32_t bg, top, nav, panel, panel2, card, card_hi, accent, border, text, muted;
    uint32_t edge;        // outline of a quiet button
    uint32_t inset;       // dark fill of a quiet button
    uint32_t track;       // slider track / small button fill
    uint32_t accent2;     // slider indicator, pressed accent
    uint32_t knob;        // slider knob
    uint32_t quick_bg;    // quick settings panel
    uint32_t quick_edge;  // its outline
    uint32_t glow1;       // start animation: dot
    uint32_t glow2;       // start animation: bars
    uint32_t on_accent;   // text on an accent fill
    uint32_t neon;        // the neon eyes of the avatar
};

constexpr uint32_t Mix(uint32_t a, uint32_t b, int weight_of_a) {  // 0..255
    auto channel = [&](int shift) -> uint32_t {
        const int ca = (a >> shift) & 0xFF, cb = (b >> shift) & 0xFF;
        return static_cast<uint32_t>((ca * weight_of_a + cb * (255 - weight_of_a)) / 255) & 0xFF;
    };
    return (channel(16) << 16) | (channel(8) << 8) | channel(0);
}

// A P4 palette (bg, bar, card, surface, surface2, accent, accent_dim, accent_deep, track, text, muted).
constexpr Palette FromP4(const char* name, uint32_t bg, uint32_t bar, uint32_t card, uint32_t surface, uint32_t surface2,
                         uint32_t accent, uint32_t accent_dim, uint32_t accent_deep, uint32_t track, uint32_t text,
                         uint32_t muted) {
    return {name,
            bg,
            bar,
            Mix(bg, bar, 128),
            bar,
            Mix(bg, bar, 80),
            card,
            surface2,
            accent,
            track,
            text,
            muted,
            accent_dim,
            Mix(bg, surface, 128),
            track,
            accent_deep,
            Mix(accent, 0xFFFFFF, 160),
            bar,
            accent_deep,
            Mix(accent, 0xFFFFFF, 140),
            Mix(accent, 0xFFFFFF, 190),
            Mix(bg, 0x000000, 100),
            accent};
}

inline constexpr Palette kThemes[] = {
    FromP4(Lang::Strings::UI_THEME_BLUE_NIGHT, 0x071421, 0x10263B, 0x1B2B43, 0x163149, 0x20384B, 0x35C5F4, 0x1E4D6B,
           0x1678AA, 0x2A4A66, 0xF2F7FF, 0x9DB2C7),
    FromP4(Lang::Strings::UI_THEME_SUNSET, 0x1A0F12, 0x2B1A1E, 0x3A2429, 0x2F1D22, 0x45292E, 0xFF8A4C, 0x7A3E22,
           0xD9622B, 0x5A3A36, 0xFFF3EC, 0xC9A9A0),
    FromP4(Lang::Strings::UI_THEME_EMERALD, 0x06150F, 0x0E2A20, 0x173A2D, 0x102B21, 0x1F4A3A, 0x36D9A0, 0x1F6B52,
           0x1FA377, 0x2E5A4A, 0xEEFBF5, 0x9FC4B5),
    FromP4(Lang::Strings::UI_THEME_GRAPHITE, 0x0E0F12, 0x1A1C21, 0x25282F, 0x1E2025, 0x30343C, 0x7CE0A3, 0x2F6B4B,
           0x4DB57A, 0x3A3F48, 0xF1F3F5, 0xA3A9B3),
};
inline constexpr int kCount = sizeof(kThemes) / sizeof(kThemes[0]);

// Graphite is what an update from 1.3.0 gets until a theme is chosen.
inline constexpr int kDefault = 3;

inline int StoredIndex() {
    Settings settings("display", false);
    const int index = settings.GetInt("ui_theme_v2", kDefault);
    return index >= 0 && index < kCount ? index : kDefault;
}

inline int ActiveIndex() {
    static const int index = StoredIndex();
    return index;
}

struct Colours {
    lv_color_t bg, top, nav, panel, panel2, card, card_hi, accent, border, text, muted;
    lv_color_t edge, inset, track, accent2, knob, quick_bg, quick_edge, glow1, glow2, on_accent;
};

inline const Colours& Active() {
    static const Colours colours = [] {
        const Palette& p = kThemes[ActiveIndex()];
        auto c = [](uint32_t value) { return lv_color_hex(value); };
        return Colours{c(p.bg),   c(p.top),   c(p.nav),    c(p.panel),      c(p.panel2),  c(p.card),    c(p.card_hi),
                       c(p.accent), c(p.border), c(p.text),   c(p.muted),      c(p.edge),    c(p.inset),   c(p.track),
                       c(p.accent2), c(p.knob), c(p.quick_bg), c(p.quick_edge), c(p.glow1),   c(p.glow2), c(p.on_accent)};
    }();
    return colours;
}

}  // namespace ui_theme
