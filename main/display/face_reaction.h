// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef FACE_REACTION_H
#define FACE_REACTION_H

#include <cstdint>

enum class FaceReaction : uint8_t {
    WakeAttention,
};

enum class FaceReactionSource : uint8_t {
    Unknown,
    Touch,
    WakeWord,
};

#endif
