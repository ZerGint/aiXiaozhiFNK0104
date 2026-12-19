// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef NOTES_CORE_H
#define NOTES_CORE_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Logic of the notes and reminders without ESP-IDF, so it is tested on the
// host. All times are local seconds: the system clock plus the user's clock
// correction, counted as if the local time were UTC.
namespace notes_core {

constexpr size_t kMaxNotes = 30;
constexpr size_t kMaxTextChars = 200;

enum class Kind {
    kList,   // no time: only stands in the list
    kDaily,  // every day at `minute` until it is deleted
    kOnce,   // once at `due`, then done
};

struct Note {
    int id = 0;
    int slot = -1;  // storage place, not part of the stored text
    Kind kind = Kind::kList;
    int minute = 0;   // kDaily: minute of the day
    int64_t due = 0;  // kOnce: local seconds
    bool done = false;
    std::string text;
};

struct Request {
    std::string text;
    std::string time;  // "HH:MM", empty for none
    std::string day;   // "", "daily", "today", "tomorrow", a weekday, "YYYY-MM-DD"
    int in_minutes = 0;
};

// Fills `note` from the request; `now` is 0 while the clock is not set.
// Returns nullptr, or an explanation for the assistant.
const char* Build(const Request& request, int64_t now, Note& note);

std::string Serialize(const Note& note);
bool Deserialize(const std::string& value, Note& note);

// The next moment of a note, 0 when it has none.
int64_t NextTime(const Note& note, int64_t now);
// Active ones by their next time, then those without a time, then the done ones.
void Sort(std::vector<Note>& notes, int64_t now);

struct DateTime {
    int year, month, day, hour, minute, weekday;  // weekday 0 = Sunday
};
DateTime ToDateTime(int64_t local);
int64_t DayNumber(int64_t local);

// "04:59", or "1:04:59" from an hour on.
std::string Duration(int seconds);

// The first `chars` characters of a UTF-8 text.
std::string Cut(const std::string& text, size_t chars);

struct Due {
    int id;
    bool missed;  // its time passed while the device was off
};

// Finds the notes whose time has come since the previous check. A daily note
// is reported once at its time; a one-off one on every check until it is done.
class Watcher {
public:
    std::vector<Due> Check(const std::vector<Note>& notes, int64_t now);

private:
    int64_t last_ = 0;
};

// The signal of an open reminder: kRounds rounds a minute apart, kBeeps sounds
// each. Media is paused for a round (one playback queue) and resumed after it.
// Ticked once a second.
class Ringer {
public:
    static constexpr int kRounds = 5;
    static constexpr int kRoundSeconds = 60;
    static constexpr int kBeeps = 3;
    static constexpr int kBeepSeconds = 2;
    static constexpr int kListeningSeconds = 5;

    enum class Action { kNone, kPauseMedia, kBeep, kResumeMedia };
    struct Input {
        int64_t now = 0;  // monotonic seconds
        bool idle = false;
        bool listening = false;
        bool media_playing = false;
        bool output_idle = true;
    };

    void Start(int64_t now);
    void Stop();
    // Once a second while true (a paused source still has to be resumed after Stop).
    bool Active() const { return rounds_left_ > 0 || beeps_left_ > 0 || media_paused_; }
    Action Tick(const Input& input);

private:
    int rounds_left_ = 0;
    int beeps_left_ = 0;
    int64_t round_at_ = 0;
    int64_t beep_at_ = 0;
    int64_t quiet_until_ = 0;
    bool media_paused_ = false;
};

}  // namespace notes_core

#endif  // NOTES_CORE_H
