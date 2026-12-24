// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef NOTES_SERVICE_H
#define NOTES_SERVICE_H

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "notes_core.h"

class PropertyList;
struct cJSON;

// Notes and reminders set by voice (MCP notes.*), kept in NVS "notes". The
// device watches its own clock, so a reminder needs neither the assistant nor
// the internet at its time. Notes change only on the main task; the display
// polls Generation() and reads the snapshots.
class NotesService {
public:
    static NotesService& GetInstance();

    // Loads the notes and registers the tools (board initialization).
    void RegisterMcpTools();
    // Once a second on the main task.
    void Tick();

    struct Reminder {
        int id = 0;  // 0: nothing to show, kTimerId: the timer has run out
        std::string text;
        int minute = 0;  // minute of the day it was set for
        bool daily = false;
        bool missed = false;
        int more = 0;  // others waiting behind this one
        int duration = 0;  // the timer: how long it was, seconds
    };
    static constexpr int kTimerId = -1;

    // The countdown set by voice (MCP timer.*), one at a time. It runs on the
    // uptime, so it needs no clock; a restart ends it.
    struct Timer {
        int remaining = 0;  // seconds, 0: no timer runs
        int total = 0;
        std::string name;
    };
    Timer GetTimer() const;
    void StopTimerAsync();

    // Changes with every change of the list or of the open reminder.
    uint32_t Generation() const { return generation_.load(std::memory_order_acquire); }
    // Changes with every signal: the screen wakes up again.
    uint32_t RingCount() const { return ring_count_.load(std::memory_order_acquire); }
    std::vector<notes_core::Note> GetNotes() const;  // sorted for the list
    Reminder GetReminder() const;

    // The buttons; any task, done on the main task.
    void DismissAsync(int id);
    void RemoveAsync(int id);

    // Local seconds with the user's correction, 0 while the clock is not set.
    static int64_t LocalNow();

    // The web portal (its own task): the change is made on the main task and
    // waited for. id 0 adds a note, another id replaces that note (its id stays).
    // Returns nullptr, or a code for the page: text, time, day, past, clock,
    // full, not_found, store, busy.
    const char* SaveFromWeb(int id, const notes_core::Request& request);
    const char* RemoveFromWeb(int id);

private:
    struct Shown {
        int id;
        bool missed;
    };

    NotesService() = default;
    void Load();
    // All under mutex_, on the main task.
    bool StoreLocked(const notes_core::Note& note);
    bool RemoveLocked(int id, std::string* text = nullptr);
    void DismissLocked(int id);
    void LeaveQueueLocked(int id);
    notes_core::Note* FindLocked(int id);
    void StopTimerLocked();
    void RegisterTimerTools();
    // The actions of the "timer" and "notes" tools; the caller owns the answer.
    cJSON* StartTimer(int total, const std::string& name);
    cJSON* AddNote(const PropertyList& properties);
    cJSON* ListNotes();
    cJSON* DeleteNote(int id);
    void Ring();
    void SyncClock(int64_t now);

    mutable std::mutex mutex_;
    std::vector<notes_core::Note> notes_;
    std::vector<Shown> queue_;  // open reminders, the first one is on screen
    int last_id_ = 0;
    int64_t timer_end_us_ = 0;  // 0: no timer runs
    int timer_total_ = 0;
    std::string timer_name_;
    notes_core::Watcher watcher_;
    notes_core::Ringer ringer_;
    bool ready_ = false;  // the device has been idle once after the start
    int64_t synced_day_ = -1;
    int64_t sync_retry_at_ = 0;
    std::atomic<uint32_t> generation_{1};
    std::atomic<uint32_t> ring_count_{0};
};

#endif  // NOTES_SERVICE_H
