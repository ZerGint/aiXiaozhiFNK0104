// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "neon_face.h"
#include "ui_theme.h"

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/idf_additions.h>

namespace {
constexpr char kTag[] = "NeonFace";
constexpr uint32_t kFrameMs = 66;  // at most 15 pictures a second; a still face is not drawn again
neon::Colours FaceColours() {
    neon::Colours colours;
    colours.background = ui_theme::FaceBackground();  // the AI panel behind it
    colours.light = ui_theme::FaceNeon();
    return colours;
}
}  // namespace

NeonFace::~NeonFace() {
    if (task_ != nullptr) {
        // Let a picture in progress finish before its buffer is freed: the
        // LVGL task (this one) gives no new job meanwhile. A picture takes
        // a few ms; give up waiting after 500 ms.
        for (int i = 0; i < 500 && busy_.load(std::memory_order_acquire); ++i) vTaskDelay(pdMS_TO_TICKS(1));
        vTaskDeleteWithCaps(task_);
        task_ = nullptr;
    }
    if (job_ready_ != nullptr) vSemaphoreDelete(job_ready_);
    if (root_ != nullptr) lv_obj_delete(root_);
    heap_caps_free(buffers_[0]);
    heap_caps_free(buffers_[1]);
}

bool NeonFace::Initialize(lv_obj_t* parent, int parent_width, int parent_height, int width) {
    if (parent == nullptr || width <= 0) return false;
    if (buffers_[0] != nullptr) return true;
    width_ = width;
    height_ = width * neon::kHeight / neon::kWidth;
    const size_t bytes = static_cast<size_t>(width_) * height_ * 2;
    for (auto& buffer : buffers_) {
        buffer = static_cast<uint16_t*>(heap_caps_aligned_alloc(64, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    }
    if (buffers_[0] == nullptr || buffers_[1] == nullptr) {
        ESP_LOGE(kTag, "No PSRAM for the neon face (2 x %u bytes)", static_cast<unsigned>(bytes));
        heap_caps_free(buffers_[0]);
        heap_caps_free(buffers_[1]);
        buffers_[0] = buffers_[1] = nullptr;
        return false;
    }
    animator_.Reset(esp_random());
    root_ = lv_obj_create(parent);
    lv_obj_remove_style_all(root_);
    lv_obj_set_size(root_, parent_width, parent_height);
    lv_obj_center(root_);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_CLICKABLE);
    const neon::Pose& first = animator_.Step(lv_tick_get());
    for (int i = 0; i < 2; ++i) {
        dsc_[i].header.magic = LV_IMAGE_HEADER_MAGIC;
        dsc_[i].header.cf = LV_COLOR_FORMAT_RGB565;
        dsc_[i].header.w = width_;
        dsc_[i].header.h = height_;
        dsc_[i].header.stride = width_ * 2;
        dsc_[i].data_size = bytes;
        dsc_[i].data = reinterpret_cast<const uint8_t*>(buffers_[i]);
        neon::Render(first, FaceColours(), buffers_[i], width_, height_);
    }
    image_ = lv_image_create(root_);
    lv_image_set_src(image_, &dsc_[front_]);
    lv_obj_center(image_);
    // Rendering on core 0, below the audio and network tasks. Its stack is in
    // PSRAM: the renderer only does arithmetic on PSRAM buffers (no flash).
    job_ready_ = xSemaphoreCreateBinary();
    if (job_ready_ == nullptr ||
        xTaskCreatePinnedToCoreWithCaps(RenderTask, "neon_render", 6144, this, 2, &task_, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        task_ = nullptr;
        ESP_LOGW(kTag, "No render task: drawing on the LVGL task");
    }
    dirty_ = true;
    ESP_LOGI(kTag, "NEON_FACE %dx%d render_task=%d", width_, height_, task_ != nullptr ? 1 : 0);
    return true;
}

void NeonFace::RenderTask(void* arg) {
    auto* self = static_cast<NeonFace*>(arg);
    while (true) {
        xSemaphoreTake(self->job_ready_, portMAX_DELAY);
        // The LVGL task does not touch the job or the back buffer while busy_.
        const int target = 1 - self->front_;
        neon::Render(self->job_pose_, FaceColours(), self->buffers_[target], self->width_, self->height_);
        self->done_.store(true, std::memory_order_release);
        self->busy_.store(false, std::memory_order_release);
    }
}

void NeonFace::Update(uint32_t now_ms) {
    now_ms_ = now_ms;
    if (buffers_[0] == nullptr) return;
    const neon::Pose& pose = animator_.Step(now_ms);
    if (task_ != nullptr) {
        // The render task finishes busy_ last: once it is clear, done_ is final.
        if (busy_.load(std::memory_order_acquire)) return;
        if (done_.load(std::memory_order_acquire)) {
            done_.store(false, std::memory_order_relaxed);
            front_ = 1 - front_;
            lv_image_set_src(image_, &dsc_[front_]);  // another source: LVGL redraws it
        }
    }
    if (!dirty_ && now_ms - drawn_ms_ < kFrameMs) return;
    const uint32_t fingerprint = neon::Fingerprint(pose);
    if (!dirty_ && fingerprint == fingerprint_) return;
    fingerprint_ = fingerprint;
    drawn_ms_ = now_ms;
    dirty_ = false;
    if (task_ != nullptr) {
        job_pose_ = pose;
        busy_.store(true, std::memory_order_release);
        xSemaphoreGive(job_ready_);
        return;
    }
    neon::Render(pose, FaceColours(), buffers_[front_], width_, height_);
    lv_obj_invalidate(image_);
}

void NeonFace::SetApplicationState(AnimeFace::ApplicationState state) {
    switch (state) {
        case AnimeFace::ApplicationState::Listening: animator_.SetApp(neon::App::Listening); break;
        case AnimeFace::ApplicationState::Thinking: animator_.SetApp(neon::App::Thinking); break;
        case AnimeFace::ApplicationState::Speaking: animator_.SetApp(neon::App::Speaking); break;
        default: animator_.SetApp(neon::App::Idle); break;
    }
}

void NeonFace::SetEmotion(AnimeFace::FaceEmotion emotion) {
    // neon::Emotion lists the emotions in the order of AnimeFace::FaceEmotion.
    if (static_cast<int>(emotion) != animator_.emotion()) animator_.SetEmotion(static_cast<int>(emotion), now_ms_);
}

void NeonFace::PlayWink(bool left_eye, uint32_t duration_ms) { animator_.Wink(left_eye, duration_ms, now_ms_); }

void NeonFace::PlayReaction(FaceReaction, FaceReactionSource) { animator_.Wake(now_ms_); }
