#pragma once

#include <lvgl.h>
#include <string>

// Convert Thai base+combining-mark clusters into pre-shaped PUA glyphs from the
// generated fonts. Text without known clusters is returned unchanged.
std::string ThaiShapeText(const char* text);

// Replacements for lv_label_set_text / lv_label_set_text_fmt that shape Thai
// before handing the string to LVGL.
void ThaiShapeLabelSetText(lv_obj_t* label, const char* text);
void ThaiShapeLabelSetTextFmt(lv_obj_t* label, const char* fmt, ...);
