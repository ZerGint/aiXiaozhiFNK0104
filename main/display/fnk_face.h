// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#pragma once
// The face of the FNK0104 AI screen: the anime face or the neon eyes, chosen
// in Settings (NVS display/avatar: 0 anime, 1 neon). Only the chosen one
// exists; Switch() destroys it and creates the other in the same box, so the
// choice applies without a restart. It has the calls of AnimeFace, so the
// display code drives either face the same way. LVGL task only.

#include <cstdint>
#include <memory>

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
        parent_ = parent;
        screen_width_ = screen_width;
        screen_height_ = screen_height;
        box_side_ = box_side;
        return Create();
    }

    // The other face, at once: the old one is destroyed first (the neon face
    // waits for its render task), the new one gets the current state.
    bool Switch(bool neon) {
        if (neon == neon_ && IsInitialized()) return true;
        Destroy();
        neon_ = neon;
        return Create();
    }

    bool IsInitialized() const {
        return neon_ ? (neon_face_ && neon_face_->IsInitialized()) : (anime_ && anime_->IsInitialized());
    }
    lv_obj_t* Root() const {
        return neon_ ? (neon_face_ ? neon_face_->Root() : nullptr) : (anime_ ? anime_->Root() : nullptr);
    }
    // The theme changed: the neon eyes take its colour (the anime face has its own).
    void OnThemeChanged() {
        if (neon_face_) neon_face_->Redraw();
    }

    void Update(uint32_t now_ms) {
        if (neon_face_) neon_face_->Update(now_ms);
        else if (anime_) anime_->Update(now_ms);
    }
    void SetApplicationState(ApplicationState state) {
        state_ = state;
        if (neon_face_) neon_face_->SetApplicationState(state);
        else if (anime_) anime_->SetApplicationState(state);
    }
    void SetEmotion(FaceEmotion emotion) {
        emotion_ = emotion;
        if (neon_face_) neon_face_->SetEmotion(emotion);
        else if (anime_) anime_->SetEmotion(emotion);
    }
    void PlayWink(bool left_eye = false, uint32_t duration_ms = 500) {
        if (neon_face_) neon_face_->PlayWink(left_eye, duration_ms);
        else if (anime_) anime_->PlayWink(left_eye, duration_ms);
    }
    void PlayReaction(FaceReaction reaction, FaceReactionSource source = FaceReactionSource::Unknown) {
        if (neon_face_) neon_face_->PlayReaction(reaction, source);
        else if (anime_) anime_->PlayReaction(reaction, source);
    }
    void SetSpeechLevel(uint8_t level, uint32_t now_ms) {
        if (neon_face_) neon_face_->SetSpeechLevel(level, now_ms);
        else if (anime_) anime_->SetSpeechLevel(level, now_ms);
    }
    // Behaviour inputs: seconds without a touch, music playing, a beat.
    void SetIdleSeconds(uint32_t seconds) {
        if (neon_face_) neon_face_->SetIdleSeconds(seconds);
        else if (anime_) anime_->SetIdleSeconds(seconds);
    }
    void SetMusicPlaying(bool playing) {
        music_ = playing;
        if (neon_face_) neon_face_->SetMusicPlaying(playing);
        else if (anime_) anime_->SetMusicPlaying(playing);
    }
    void OnMusicBeat(uint32_t now_ms, uint8_t strength) {
        if (neon_face_) neon_face_->OnMusicBeat(now_ms, strength);
        else if (anime_) anime_->OnMusicBeat(now_ms, strength);
    }

private:
    bool Create() {
        if (parent_ == nullptr) return false;
        bool ok = false;
        if (neon_) {
            neon_face_ = std::make_unique<NeonFace>();
            ok = neon_face_->Initialize(parent_, box_side_, box_side_, box_side_);
            if (!ok) neon_face_.reset();
        } else {
            anime_ = std::make_unique<AnimeFace>();
            ok = anime_->Initialize(parent_, screen_width_, screen_height_);
            if (!ok) {
                if (anime_->Root() != nullptr) lv_obj_delete(anime_->Root());
                anime_.reset();
            }
        }
        if (ok) {
            SetApplicationState(state_);
            SetEmotion(emotion_);
            SetMusicPlaying(music_);
        }
        return ok;
    }

    void Destroy() {
        // AnimeFace is plain LVGL objects under its root (images in flash);
        // NeonFace frees its task, buffers and root itself.
        if (anime_) {
            if (anime_->Root() != nullptr) lv_obj_delete(anime_->Root());
            anime_.reset();
        }
        neon_face_.reset();
    }

    bool neon_ = false;
    lv_obj_t* parent_ = nullptr;
    int screen_width_ = 0, screen_height_ = 0, box_side_ = 0;
    ApplicationState state_ = ApplicationState::Idle;
    FaceEmotion emotion_ = FaceEmotion::Neutral;
    bool music_ = false;
    std::unique_ptr<AnimeFace> anime_;
    std::unique_ptr<NeonFace> neon_face_;
};
