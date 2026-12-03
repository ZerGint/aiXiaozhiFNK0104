// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#pragma once
// "Neon eyes": two glowing lens eyes, light bars for brows and a drawn mouth. This file is the portable part (no LVGL,
// no ESP-IDF): the behaviour (what the face does) and the software renderer (how it looks) into an RGB565 picture.
// Original work of the espP4_AI project, ported to FNK0104: the face is laid
// out on a kWidth x kHeight canvas and drawn at any smaller size (Render()).

#include <cstdint>

namespace neon {

constexpr int kWidth = 456;
constexpr int kHeight = 336;

enum class App : uint8_t { Idle, Listening, Thinking, Speaking };

// The same order as AnimeFace::FaceEmotion.
enum Emotion : int {
    kNeutral, kHappy, kSad, kAngry, kSurprised, kSleepy, kCrying, kWorried, kScared, kFocused, kConfused, kShy, kExhausted,
    kLaughing, kLove, kNervous, kPlayful, kYawn, kEmotionCount
};

// The shape of one eye. The sizes are multiples of the base eye.
struct Eye {
    float width = 1, height = 1;
    float open = 1;          // 0 closed .. 1 open (blinks, sleep)
    float lid = 0;           // the upper lid, share of the height it covers
    float tilt = 0;          // the slope of the upper lid: > 0 lower at the nose (angry), < 0 lower outside (sad)
    float smile = 0;         // the lower lid pushed up as a bow (a smiling eye)
};

// Everything that is on the screen in one frame.
struct Pose {
    Eye eye[2];                          // left, right (as seen)
    float pupil = 0.42f;                 // the iris, share of the smaller side of the eye
    float look_x = 0, look_y = 0;        // the iris moves, pixels
    float brow_y[2] = {0, 0};            // pixels from the rest place (negative: raised)
    float brow_tilt[2] = {0, 0};         // > 0: lower at the nose
    float brow_alpha = 0;
    float mouth_width = 90, mouth_curve = 0.25f, mouth_open = 0, mouth_skew = 0;
    float dx = 0, dy = 0;                // the whole face moves
    float blush = 0;
    float hearts = 0;                    // 0..1: the irises become hearts
    bool tears = false, sweat = false, zzz = false, dots = false, notes = false, waves = false;
    uint32_t clock_ms = 0;               // the time of the animated effects
};

struct Colours {
    uint32_t background = 0x10161F;      // RGB888
    uint32_t light = 0x35D6FF;           // the neon of the eyes
};

class Animator {
public:
    void Reset(uint32_t seed);
    void SetEmotion(int emotion, uint32_t now_ms);
    void SetApp(App app) { app_ = app; }
    void SetSpeech(uint8_t level, uint32_t now_ms);          // 0..100
    void SetMusic(bool playing) { music_ = playing; }
    void Beat(uint32_t now_ms, uint8_t strength);
    void SetIdleSeconds(uint32_t seconds) { idle_s_ = seconds; }
    void Blink(uint32_t now_ms);
    void Wink(bool left, uint32_t duration_ms, uint32_t now_ms);
    void Wake(uint32_t now_ms);                              // attention: a touch or the wake word
    // Advances to `now_ms` and returns the frame to draw.
    const Pose& Step(uint32_t now_ms);
    int emotion() const { return emotion_; }

private:
    Pose Target(uint32_t now_ms);
    uint32_t Random(uint32_t n);

    Pose pose_;
    Pose frame_;             // pose_ with the blink laid over it: what Step() returns
    App app_ = App::Idle;
    int emotion_ = kNeutral;
    uint32_t emotion_since_ = 0, last_ms_ = 0, idle_s_ = 0;
    uint32_t blink_at_ = 0, blink_start_ = 0, look_at_ = 0, wink_until_ = 0, wake_until_ = 0, speech_ms_ = 0;
    uint32_t beat_ms_ = 0, beat_period_ = 600, rng_ = 1;
    uint8_t speech_ = 0;
    float look_target_x_ = 0, look_target_y_ = 0;
    bool blinking_ = false, double_blink_ = false, wink_left_ = false, music_ = false, started_ = false;
};

// Draws the frame into `pixels` (width x height, RGB565): the kWidth x
// kHeight layout scaled by width / kWidth, edges anti-aliased in output pixels.
void Render(const Pose& pose, const Colours& colours, uint16_t* pixels, int width, int height);

// A number that changes only when the picture would change: equal numbers need no new frame.
uint32_t Fingerprint(const Pose& pose);

}  // namespace neon
