// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#pragma once

#include "display/lcd_display.h"

// FNK0104B shows the FNK0104S interface on a 320x240 panel. The shared layout
// code works on the S 480x320 canvas and LcdDisplay converts each coordinate
// to the panel when the object is configured (see lcd_display.cc), so this
// class only reports that logical canvas (320x427 in portrait).
class Fnk0104bLcdDisplay final : public SpiLcdDisplay {
public:
    Fnk0104bLcdDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel, int width,
                       int height, int offset_x, int offset_y, bool mirror_x, bool mirror_y,
                       bool swap_xy);

protected:
    lv_coord_t GetLayoutWidth() const override { return IsPortrait() ? 320 : 480; }
    lv_coord_t GetLayoutHeight() const override { return IsPortrait() ? 427 : 320; }

private:
    bool IsPortrait() const {
        return lv_display_get_vertical_resolution(display_) > lv_display_get_horizontal_resolution(display_);
    }
};
