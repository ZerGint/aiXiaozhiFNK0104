// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "notes_core.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace notes_core {
namespace {

constexpr int64_t kDay = 86400;
// Longer than the main loop ever stalls; a bigger step means the clock was changed.
constexpr int64_t kMaxStep = 120;

int64_t DaysFromCivil(int y, int m, int d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const int yoe = static_cast<int>(y - era * 400);
    const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

std::string Lower(const std::string& value) {
    std::string out;
    for (unsigned char c : value) {
        if (!std::isspace(c))
            out += static_cast<char>(std::tolower(c));
    }
    return out;
}

// One line without control characters, no longer than kMaxTextChars.
std::string CleanText(const std::string& value) {
    std::string out;
    for (unsigned char c : value) {
        if (c < 0x20 || c == 0x7f)
            c = ' ';
        if (c == ' ' && (out.empty() || out.back() == ' '))
            continue;
        out += static_cast<char>(c);
    }
    out = Cut(out, kMaxTextChars);
    while (!out.empty() && out.back() == ' ')
        out.pop_back();
    return out;
}

// "15:40", "15.40", "9" -> the minute of the day, -1 when it is not a time.
int ParseTime(const std::string& value) {
    int hour = 0, minute = 0, used = 0;
    const int length = static_cast<int>(value.size());
    if (length > 5)
        return -1;
    if (std::sscanf(value.c_str(), "%2d%n", &hour, &used) != 1)
        return -1;
    if (used != length) {
        if (value[used] != ':' && value[used] != '.')
            return -1;
        int rest = 0;
        if (std::sscanf(value.c_str() + used + 1, "%2d%n", &minute, &rest) != 1 ||
            used + 1 + rest != length) {
            return -1;
        }
    }
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59)
        return -1;
    return hour * 60 + minute;
}

// The day number of `day`, -1 when it is not understood.
int64_t ParseDay(const std::string& day, int minute, int64_t now) {
    const int64_t today = DayNumber(now);
    if (day == "today")
        return today;
    if (day == "tomorrow")
        return today + 1;
    static constexpr const char* kWeekdays[] = {"sunday",   "monday", "tuesday", "wednesday",
                                                "thursday", "friday", "saturday"};
    for (int i = 0; i < 7; ++i) {
        if (day != kWeekdays[i])
            continue;
        int ahead = (i - ToDateTime(now).weekday + 7) % 7;
        if (ahead == 0 && today * kDay + minute * 60 <= now)
            ahead = 7;
        return today + ahead;
    }
    int y = 0, m = 0, d = 0, used = 0;
    if (std::sscanf(day.c_str(), "%4d-%2d-%2d%n", &y, &m, &d, &used) != 3 ||
        used != static_cast<int>(day.size()) || y < 2000 || y > 2099 || m < 1 || m > 12 || d < 1) {
        return -1;
    }
    const int64_t number = DaysFromCivil(y, m, d);
    // "2027-02-30" would silently become another day.
    const DateTime check = ToDateTime(number * kDay);
    return check.month == m && check.day == d ? number : -1;
}

}  // namespace

std::string Duration(int seconds) {
    seconds = std::max(seconds, 0);
    char text[24];
    if (seconds < 3600) std::snprintf(text, sizeof(text), "%02d:%02d", seconds / 60, seconds % 60);
    else std::snprintf(text, sizeof(text), "%d:%02d:%02d", seconds / 3600, seconds / 60 % 60, seconds % 60);
    return text;
}

std::string Cut(const std::string& text, size_t chars) {
    size_t i = 0;
    for (; i < text.size(); ++i) {
        if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80 && chars-- == 0)
            break;
    }
    return text.substr(0, i);
}

int64_t DayNumber(int64_t local) { return local >= 0 ? local / kDay : -1; }

DateTime ToDateTime(int64_t local) {
    const int64_t days = local / kDay;
    const int seconds = static_cast<int>(local % kDay);
    const int64_t z = days + 719468;
    const int64_t era = z / 146097;
    const int doe = static_cast<int>(z - era * 146097);
    const int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int mp = (5 * doy + 2) / 153;
    DateTime out{};
    out.day = doy - (153 * mp + 2) / 5 + 1;
    out.month = mp < 10 ? mp + 3 : mp - 9;
    out.year = static_cast<int>(yoe + era * 400) + (out.month <= 2 ? 1 : 0);
    out.hour = seconds / 3600;
    out.minute = seconds / 60 % 60;
    out.weekday = static_cast<int>((days + 4) % 7);
    return out;
}

const char* Build(const Request& request, int64_t now, Note& note) {
    note = Note{};
    note.text = CleanText(request.text);
    if (note.text.empty())
        return "text is empty: ask what to write down";
    const std::string time = Lower(request.time);
    std::string day = Lower(request.day);
    if (day == "daily" || day == "everyday")
        day.clear();

    if (request.in_minutes > 0) {
        if (now <= 0)
            return "the clock of the device is not set yet (no internet): try later";
        note.kind = Kind::kOnce;
        note.due = now + static_cast<int64_t>(request.in_minutes) * 60;
        return nullptr;
    }
    if (time.empty()) {
        if (!day.empty())
            return "a day without a time: ask the user at what time to remind";
        note.kind = Kind::kList;
        return nullptr;
    }
    const int minute = ParseTime(time);
    if (minute < 0)
        return "time must be 24-hour HH:MM";
    if (day.empty()) {
        note.kind = Kind::kDaily;
        note.minute = minute;
        return nullptr;
    }
    if (now <= 0)
        return "the clock of the device is not set yet (no internet): try later";
    const int64_t number = ParseDay(day, minute, now);
    if (number < 0)
        return "day must be empty, today, tomorrow, an English weekday or YYYY-MM-DD";
    note.kind = Kind::kOnce;
    note.due = number * kDay + minute * 60;
    if (note.due <= now)
        return "this time has already passed: ask the user for another time or day";
    return nullptr;
}

std::string Serialize(const Note& note) {
    char head[64];
    std::snprintf(head, sizeof(head), "1|%d|%d|%d|%lld|%d|", note.id, static_cast<int>(note.kind),
                  note.minute, static_cast<long long>(note.due), note.done ? 1 : 0);
    return head + note.text;
}

bool Deserialize(const std::string& value, Note& note) {
    int id = 0, kind = 0, minute = 0, done = 0, used = 0;
    long long due = 0;
    if (std::sscanf(value.c_str(), "1|%d|%d|%d|%lld|%d|%n", &id, &kind, &minute, &due, &done,
                    &used) != 5 ||
        used <= 0 || id <= 0 || kind < 0 || kind > 2 || minute < 0 || minute >= 1440 ||
        used >= static_cast<int>(value.size())) {
        return false;
    }
    note = Note{};
    note.id = id;
    note.kind = static_cast<Kind>(kind);
    note.minute = minute;
    note.due = due;
    note.done = done != 0;
    note.text = value.substr(used);
    return true;
}

int64_t NextTime(const Note& note, int64_t now) {
    if (note.kind == Kind::kOnce)
        return note.due;
    if (note.kind == Kind::kList)
        return 0;
    const int64_t today = DayNumber(now) * kDay + note.minute * 60;
    return today > now ? today : today + kDay;
}

void Sort(std::vector<Note>& notes, int64_t now) {
    auto group = [](const Note& note) { return note.done ? 2 : note.kind == Kind::kList ? 1 : 0; };
    std::sort(notes.begin(), notes.end(), [&](const Note& a, const Note& b) {
        if (group(a) != group(b))
            return group(a) < group(b);
        const int64_t ta = NextTime(a, now), tb = NextTime(b, now);
        if (ta != tb)
            return group(a) == 2 ? ta > tb : ta < tb;
        return a.id < b.id;
    });
}

std::vector<Due> Watcher::Check(const std::vector<Note>& notes, int64_t now) {
    std::vector<Due> out;
    // Set back a little by a re-sync: the minutes already checked are not checked again.
    const bool stepped_back = last_ != 0 && now < last_ && last_ - now <= kMaxStep;
    if (!stepped_back && (last_ == 0 || now < last_ || now - last_ > kMaxStep))
        last_ = now;
    for (const Note& note : notes) {
        if (note.kind == Kind::kOnce && !note.done && note.due <= now) {
            out.push_back({note.id, now - note.due > kMaxStep});
        } else if (note.kind == Kind::kDaily && now > last_) {
            // The moment in (last_, now], also when midnight is in between.
            const int64_t at = DayNumber(now) * kDay + note.minute * 60;
            const int64_t before = at <= now ? at : at - kDay;
            if (before > last_)
                out.push_back({note.id, false});
        }
    }
    if (!stepped_back)
        last_ = now;
    return out;
}

void Ringer::Start(int64_t now) {
    rounds_left_ = kRounds;
    round_at_ = now;
}

void Ringer::Stop() {
    rounds_left_ = 0;
    beeps_left_ = 0;
}

Ringer::Action Ringer::Tick(const Input& in) {
    // A conversation goes first; one that just listens on is not waited for longer than a minute.
    const bool may_beep = in.idle || (in.listening && in.now - round_at_ >= kListeningSeconds);
    if (beeps_left_ == 0 && !media_paused_) {
        if (rounds_left_ == 0 || in.now < round_at_ || !may_beep)
            return Action::kNone;
        --rounds_left_;
        beeps_left_ = kBeeps;
        beep_at_ = in.now;
        round_at_ = in.now + kRoundSeconds;
    } else if (!in.idle && !in.listening) {
        // Speech began: it owns the sound now, and its end resumes the media.
        beeps_left_ = 0;
        media_paused_ = false;
        return Action::kNone;
    }
    if (beeps_left_ > 0) {
        if (in.media_playing && !media_paused_) {
            media_paused_ = true;
            quiet_until_ = in.now + 5;
            return Action::kPauseMedia;
        }
        if (in.media_playing || !in.output_idle) {
            // Never queue a sound behind a running stream: it would wait for its end.
            if (in.now >= beep_at_ + 10 && in.now >= quiet_until_)
                beeps_left_ = 0;
            return Action::kNone;
        }
        if (in.now < beep_at_)
            return Action::kNone;
        --beeps_left_;
        beep_at_ = in.now + kBeepSeconds;
        return Action::kBeep;
    }
    if (media_paused_ && in.now >= beep_at_) {
        media_paused_ = false;
        return Action::kResumeMedia;
    }
    return Action::kNone;
}

}  // namespace notes_core
