// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#pragma once
// "Neon eyes" (from espP4_AI) as an LVGL widget with the calls of AnimeFace.
// The behaviour runs on the LVGL task; the picture is rendered at the size of
// the face box by a low-priority task on core 0 into a second buffer, and the
// LVGL task only swaps the finished picture in (the software renderer is too
// heavy for core 1, which also runs the touch input, MP3 decoding and the
// wake word).

#include <atomic>
#include <cstdint>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <lvgl.h>

#include "anime_face.h"
#include "face_reaction.h"
#include "neon_core.h"

class NeonFace {
public:
    ~NeonFace();
    // The picture is `width` px wide, with the neon layout's aspect ratio,
    // centred in `parent` (size parent_width x parent_height).
    bool Initialize(lv_obj_t* parent, int parent_width, int parent_height, int width);
    bool IsInitialized() const { return buffers_[0] != nullptr; }
    // The theme changed: draw the eyes again in its colour (LVGL task).
    void Redraw() { dirty_ = true; }
    lv_obj_t* Root() const { return root_; }

    void Update(uint32_t now_ms);
    void SetApplicationState(AnimeFace::ApplicationState state);
    void SetEmotion(AnimeFace::FaceEmotion emotion);
    void PlayWink(bool left_eye = false, uint32_t duration_ms = 500);
    void PlayReaction(FaceReaction reaction, FaceReactionSource source = FaceReactionSource::Unknown);
    void SetSpeechLevel(uint8_t level, uint32_t now_ms) { animator_.SetSpeech(level, now_ms); }
    // Behaviour inputs: sleepy after a quiet time, dancing to music.
    void SetIdleSeconds(uint32_t seconds) { animator_.SetIdleSeconds(seconds); }
    void SetMusicPlaying(bool playing) { animator_.SetMusic(playing); }
    void OnMusicBeat(uint32_t now_ms, uint8_t strength) { animator_.Beat(now_ms, strength); }

private:
    static void RenderTask(void* arg);

    lv_obj_t* root_ = nullptr;
    lv_obj_t* image_ = nullptr;
    lv_image_dsc_t dsc_[2] = {};
    uint16_t* buffers_[2] = {};
    int front_ = 0;  // the buffer on screen; the task draws the other one
    int width_ = 0;
    int height_ = 0;
    neon::Animator animator_;
    // Hand-over to the render task: the pose to draw and whether a finished
    // picture waits to be shown.
    neon::Pose job_pose_{};
    SemaphoreHandle_t job_ready_ = nullptr;
    std::atomic<bool> busy_{false};
    std::atomic<bool> done_{false};
    TaskHandle_t task_ = nullptr;
    uint32_t now_ms_ = 0, drawn_ms_ = 0, fingerprint_ = 0;
    bool dirty_ = true;
};
