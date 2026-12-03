// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#pragma once
// The face of the FNK0104 AI screen: the anime face or the neon eyes, chosen
// in Settings (NVS display/avatar: 0 anime, 1 neon) and fixed until a
// restart. Only the chosen one is created. It has the calls of AnimeFace, so
// the display code drives either face the same way.

#include <cstdint>

#include <lvgl.h>

#include "anime_face.h"
#include "neon_face.h"

class FnkFace {
public:
    using ApplicationState = AnimeFace::ApplicationState;
    using FaceEmotion = AnimeFace::FaceEmotion;

    // Before Initialize(): which face to create.
    void SetNeon(bool neon) { neon_ = neon; }
    bool IsNeon() const { return neon_; }

    // `box_side` is the face box in panel pixels (the neon picture's width).
    bool Initialize(lv_obj_t* parent, int screen_width, int screen_height, int box_side) {
        return neon_ ? neon_face_.Initialize(parent, box_side, box_side, box_side)
                     : anime_.Initialize(parent, screen_width, screen_height);
    }
    bool IsInitialized() const { return neon_ ? neon_face_.IsInitialized() : anime_.IsInitialized(); }
    lv_obj_t* Root() const { return neon_ ? neon_face_.Root() : anime_.Root(); }

    void Update(uint32_t now_ms) { neon_ ? neon_face_.Update(now_ms) : anime_.Update(now_ms); }
    void SetApplicationState(ApplicationState state) {
        neon_ ? neon_face_.SetApplicationState(state) : anime_.SetApplicationState(state);
    }
    void SetEmotion(FaceEmotion emotion) { neon_ ? neon_face_.SetEmotion(emotion) : anime_.SetEmotion(emotion); }
    void PlayWink(bool left_eye = false, uint32_t duration_ms = 500) {
        neon_ ? neon_face_.PlayWink(left_eye, duration_ms) : anime_.PlayWink(left_eye, duration_ms);
    }
    void PlayReaction(FaceReaction reaction, FaceReactionSource source = FaceReactionSource::Unknown) {
        neon_ ? neon_face_.PlayReaction(reaction, source) : anime_.PlayReaction(reaction, source);
    }
    void SetSpeechLevel(uint8_t level, uint32_t now_ms) {
        neon_ ? neon_face_.SetSpeechLevel(level, now_ms) : anime_.SetSpeechLevel(level, now_ms);
    }
    // Behaviour inputs: seconds without a touch, music playing, a beat.
    void SetIdleSeconds(uint32_t seconds) {
        neon_ ? neon_face_.SetIdleSeconds(seconds) : anime_.SetIdleSeconds(seconds);
    }
    void SetMusicPlaying(bool playing) { neon_ ? neon_face_.SetMusicPlaying(playing) : anime_.SetMusicPlaying(playing); }
    void OnMusicBeat(uint32_t now_ms, uint8_t strength) {
        neon_ ? neon_face_.OnMusicBeat(now_ms, strength) : anime_.OnMusicBeat(now_ms, strength);
    }

private:
    bool neon_ = false;
    AnimeFace anime_;
    NeonFace neon_face_;
};
