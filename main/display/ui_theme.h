// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#pragma once

// Colour themes of the ES3C boards (the same four as on the ESP32-P4 player),
// each in a dark and a light version.
// The colour theme (NVS namespace "display", key "ui_theme_v2") and dark or light (key "theme_mode":
// dark, light or auto by day and night) both switch at run time: Select() changes the palette Active()
// returns, and the display recolours what is on screen.

#include <atomic>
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

// The light version of a P4 palette: the same roles, with white text on the
// accent instead of the darkened background.
constexpr Palette FromP4Light(const char* name, uint32_t bg, uint32_t bar, uint32_t card, uint32_t surface,
                              uint32_t surface2, uint32_t accent, uint32_t accent_dim, uint32_t accent_deep,
                              uint32_t track, uint32_t text, uint32_t muted) {
    Palette p = FromP4(name, bg, bar, card, surface, surface2, accent, accent_dim, accent_deep, track, text, muted);
    p.on_accent = 0xFFFFFF;
    return p;
}

// Light versions, in the order of kThemes: a pale tinted background, near-white
// cards, dark text and a deeper accent that keeps white text readable.
inline constexpr Palette kLightThemes[] = {
    FromP4Light(Lang::Strings::UI_THEME_BLUE_NIGHT, 0xE4ECF4, 0xF3F7FB, 0xFBFDFF, 0xD3DFEA, 0xDAE5F0, 0x0A74A8,
                0x9FCBE3, 0x085D87, 0xB6C7D8, 0x0E1B2A, 0x566879),
    FromP4Light(Lang::Strings::UI_THEME_SUNSET, 0xF4EAE5, 0xFBF5F2, 0xFFFCFB, 0xE9D9D1, 0xEFE0D8, 0xC4521D,
                0xF0BDA0, 0xA0421A, 0xD6C0B6, 0x2A1714, 0x7A5E57),
    FromP4Light(Lang::Strings::UI_THEME_EMERALD, 0xE3F1EA, 0xF3F9F6, 0xFBFEFC, 0xD0E6DB, 0xD8EBE2, 0x0E8660,
                0xA2DAC3, 0x0B6B4C, 0xB3D0C2, 0x0C2219, 0x4F6D5D),
    FromP4Light(Lang::Strings::UI_THEME_GRAPHITE, 0xE9EBED, 0xF6F7F8, 0xFDFDFE, 0xDADDE1, 0xE1E3E7, 0x23864F,
                0xB0DEC3, 0x1C6B40, 0xC1C5CB, 0x16181C, 0x5D636C),
};
static_assert(sizeof(kLightThemes) / sizeof(kLightThemes[0]) == kCount, "a light version for every theme");

enum Mode { kModeDark = 0, kModeLight = 1, kModeAuto = 2 };

// Graphite is what an update from 1.3.0 gets until a theme is chosen.
inline constexpr int kDefault = 3;

inline int StoredIndex() {
    Settings settings("display", false);
    const int index = settings.GetInt("ui_theme_v2", kDefault);
    return index >= 0 && index < kCount ? index : kDefault;
}

// Atomic: the neon face reads it on its render task.
inline std::atomic<int>& IndexState() {
    static std::atomic<int> index{StoredIndex()};
    return index;
}

inline int ActiveIndex() { return IndexState().load(std::memory_order_relaxed); }

struct Colours {
    lv_color_t bg, top, nav, panel, panel2, card, card_hi, accent, border, text, muted;
    lv_color_t edge, inset, track, accent2, knob, quick_bg, quick_edge, glow1, glow2, on_accent;
};
inline constexpr int kRoleCount = 21;
static_assert(sizeof(Colours) == kRoleCount * sizeof(lv_color_t), "Colours is read as an array of roles");

constexpr void Roles(const Palette& p, uint32_t (&out)[kRoleCount]) {
    const uint32_t values[kRoleCount] = {p.bg,    p.top,   p.nav,   p.panel,   p.panel2,   p.card,       p.card_hi,
                                         p.accent, p.border, p.text,  p.muted,   p.edge,     p.inset,      p.track,
                                         p.accent2, p.knob,  p.quick_bg, p.quick_edge, p.glow1, p.glow2, p.on_accent};
    for (int i = 0; i < kRoleCount; ++i) out[i] = values[i];
}

// The display swaps colours on screen by value, role by role: two roles may
// share a colour in one palette only if they share it in the other.
constexpr bool SwapIsUnambiguous(const Palette& from, const Palette& to) {
    uint32_t d[kRoleCount] = {}, l[kRoleCount] = {};
    Roles(from, d);
    Roles(to, l);
    for (int i = 0; i < kRoleCount; ++i)
        for (int j = 0; j < kRoleCount; ++j)
            if ((d[i] == d[j]) != (l[i] == l[j])) return false;
    return true;
}
constexpr bool AllSwapsUnambiguous() {
    for (int a = 0; a < 2 * kCount; ++a)
        for (int b = 0; b < 2 * kCount; ++b)
            if (!SwapIsUnambiguous(a < kCount ? kThemes[a] : kLightThemes[a - kCount],
                                   b < kCount ? kThemes[b] : kLightThemes[b - kCount]))
                return false;
    return true;
}
static_assert(AllSwapsUnambiguous(), "two palettes cannot be swapped by value: change a colour");

inline Mode StoredMode() {
    const int mode = Settings("display", false).GetInt("theme_mode", kModeDark);
    return mode >= kModeDark && mode <= kModeAuto ? static_cast<Mode>(mode) : kModeDark;
}

// Light at start: the light mode, or the auto mode when it last chose light
// (key "theme_auto_day"), so the screen does not flash dark first.
// Atomic: the neon face reads it on its render task.
inline std::atomic<bool>& LightState() {
    static std::atomic<bool> light{[] {
        const Mode mode = StoredMode();
        return mode == kModeLight || (mode == kModeAuto && Settings("display", false).GetBool("theme_auto_day", false));
    }()};
    return light;
}

inline bool IsLight() { return LightState().load(std::memory_order_relaxed); }

inline const Palette& PaletteFor(bool light) { return (light ? kLightThemes : kThemes)[ActiveIndex()]; }

inline Colours Build(const Palette& p) {
    auto c = [](uint32_t value) { return lv_color_hex(value); };
    return Colours{c(p.bg),     c(p.top),    c(p.nav),      c(p.panel),      c(p.panel2), c(p.card),  c(p.card_hi),
                   c(p.accent), c(p.border), c(p.text),     c(p.muted),      c(p.edge),   c(p.inset), c(p.track),
                   c(p.accent2), c(p.knob),  c(p.quick_bg), c(p.quick_edge), c(p.glow1),  c(p.glow2), c(p.on_accent)};
}

inline Colours& Storage() {
    static Colours colours = Build(PaletteFor(LightState()));
    return colours;
}

// The palette in use. LVGL task only.
inline const Colours& Active() { return Storage(); }

// The dark version of the current theme, for what always sits on black
// (the screensaver).
inline Colours Dark() { return Build(kThemes[ActiveIndex()]); }

// Behind the AI face: black in the dark mode, the weather panel's colour
// (panel2) in the light one. Safe on other tasks (the neon renderer).
inline uint32_t FaceBackground() { return IsLight() ? kLightThemes[ActiveIndex()].panel2 : 0x000000; }
inline uint32_t FaceNeon() { return PaletteFor(IsLight()).neon; }

// Switches the colour theme and dark/light (LVGL task). Objects created from
// now on take the new colours; the display recolours the existing ones.
inline void Select(int index, bool light) {
    if (index < 0 || index >= kCount) return;
    Storage();  // built with the old state first
    IndexState().store(index, std::memory_order_relaxed);
    LightState().store(light, std::memory_order_relaxed);
    Storage() = Build(PaletteFor(light));
}

}  // namespace ui_theme
