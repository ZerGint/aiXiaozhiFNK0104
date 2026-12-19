#include "thai_text.h"

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

#include "thai_text_table.inc"

bool IsThaiBase(uint32_t cp) {
    return cp >= 0x0E01 && cp <= 0x0E2E;
}

bool IsThaiMark(uint32_t cp) {
    return cp == 0x0E31 || cp == 0x0E33 || (cp >= 0x0E34 && cp <= 0x0E3A) ||
           (cp >= 0x0E47 && cp <= 0x0E4E);
}

uint32_t DecodeUtf8(const char* s, size_t* length) {
    const unsigned char* p = reinterpret_cast<const unsigned char*>(s);
    if (p[0] < 0x80) {
        *length = 1;
        return p[0];
    }
    if ((p[0] & 0xE0) == 0xC0 && p[1] != 0) {
        *length = 2;
        return ((p[0] & 0x1F) << 6) | (p[1] & 0x3F);
    }
    if ((p[0] & 0xF0) == 0xE0 && p[1] != 0 && p[2] != 0) {
        *length = 3;
        return ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
    }
    if ((p[0] & 0xF8) == 0xF0 && p[1] != 0 && p[2] != 0 && p[3] != 0) {
        *length = 4;
        return ((p[0] & 0x07) << 18) | ((p[1] & 0x3F) << 12) | ((p[2] & 0x3F) << 6) |
               (p[3] & 0x3F);
    }
    *length = 1;
    return p[0];
}

void AppendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

bool LookupCluster(const char* cluster, uint32_t* codepoint) {
    for (const auto& entry : kThaiClusters) {
        if (std::strcmp(entry.text, cluster) == 0) {
            *codepoint = entry.codepoint;
            return true;
        }
    }
    return false;
}

}  // namespace

std::string ThaiShapeText(const char* text) {
    if (text == nullptr) {
        return std::string();
    }
    std::string out;
    out.reserve(std::strlen(text) + 8);
    bool changed = false;
    const char* p = text;
    while (*p != '\0') {
        size_t len = 0;
        const uint32_t cp = DecodeUtf8(p, &len);
        if (IsThaiBase(cp)) {
            const char* q = p + len;
            size_t cluster_len = len;
            while (*q != '\0') {
                size_t mark_len = 0;
                const uint32_t mark = DecodeUtf8(q, &mark_len);
                if (!IsThaiMark(mark)) {
                    break;
                }
                cluster_len += mark_len;
                q += mark_len;
            }
            if (q > p + len && cluster_len < 32) {
                char cluster[32];
                std::memcpy(cluster, p, cluster_len);
                cluster[cluster_len] = '\0';
                uint32_t pua = 0;
                if (LookupCluster(cluster, &pua)) {
                    AppendUtf8(out, pua);
                    changed = true;
                    p = q;
                    continue;
                }
            }
        }
        out.append(p, len);
        p += len;
    }
    if (!changed) {
        return std::string(text);
    }
    return out;
}

void ThaiShapeLabelSetText(lv_obj_t* label, const char* text) {
    if (label == nullptr || text == nullptr) {
        lv_label_set_text(label, text);
        return;
    }
    const std::string shaped = ThaiShapeText(text);
    lv_label_set_text(label, shaped.c_str());
}

void ThaiShapeLabelSetTextFmt(lv_obj_t* label, const char* fmt, ...) {
    if (label == nullptr || fmt == nullptr) {
        return;
    }
    char buffer[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    ThaiShapeLabelSetText(label, buffer);
}
