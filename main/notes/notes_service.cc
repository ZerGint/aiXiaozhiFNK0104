// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "notes_service.h"

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_timer.h>
#include <cJSON.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <memory>

#include "application.h"
#include "assets/lang_config.h"
#include "mcp_server.h"
#include "media/internet_radio_player.h"
#include "media/media_player.h"
#include "media/sd_music_player.h"
#include "ota.h"
#include "settings.h"
#include "time_offset.h"

using notes_core::Kind;
using notes_core::Note;

namespace {

constexpr char kTag[] = "Notes";
constexpr char kNamespace[] = "notes";
constexpr int64_t kClockSetAfter = 1704067200;  // 2024-01-01

std::string SlotKey(int slot) { return "n" + std::to_string(slot); }

// For the assistant, in English: "2026-12-14 15:40, monday".
std::string Moment(int64_t local) {
    static constexpr const char* kDays[] = {"sunday",   "monday", "tuesday", "wednesday",
                                            "thursday", "friday", "saturday"};
    const auto t = notes_core::ToDateTime(local);
    char text[48];
    std::snprintf(text, sizeof(text), "%04d-%02d-%02d %02d:%02d, %s", t.year, t.month, t.day,
                  t.hour, t.minute, kDays[t.weekday]);
    return text;
}

cJSON* NoteJson(const Note& note, size_t max_chars = notes_core::kMaxTextChars) {
    cJSON* json = cJSON_CreateObject();
    cJSON_AddNumberToObject(json, "id", note.id);
    const std::string text = notes_core::Cut(note.text, max_chars);
    cJSON_AddStringToObject(json, "text", (text.size() < note.text.size() ? text + "..." : text).c_str());
    if (note.kind == Kind::kDaily) {
        char text[32];
        std::snprintf(text, sizeof(text), "every day at %02d:%02d", note.minute / 60,
                      note.minute % 60);
        cJSON_AddStringToObject(json, "when", text);
    } else if (note.kind == Kind::kOnce) {
        cJSON_AddStringToObject(json, "when", ("once, " + Moment(note.due)).c_str());
        if (note.done)
            cJSON_AddBoolToObject(json, "done", true);
    } else {
        cJSON_AddStringToObject(json, "when", "no reminder");
    }
    return json;
}

void AddNow(cJSON* json) {
    const int64_t now = NotesService::LocalNow();
    cJSON_AddStringToObject(json, "now", now > 0 ? Moment(now).c_str() : "clock not set");
}

// The explanation of notes_core::Build() for the assistant as a code for the page.
const char* WebCode(const char* error) {
    const std::string text = error;
    if (text.find("text") == 0) return "text";
    if (text.find("clock") != std::string::npos) return "clock";
    if (text.find("passed") != std::string::npos) return "past";
    if (text.find("day must") == 0) return "day";
    return "time";
}

// Runs `work` on the main task and waits for its answer; "busy" when the main
// task does not get to it in time (it still runs later, on its own state).
template <typename Work>
const char* OnMainTask(Work work) {
    struct State {
        SemaphoreHandle_t done = xSemaphoreCreateBinary();
        const char* result = nullptr;
        ~State() {
            if (done) vSemaphoreDelete(done);
        }
    };
    auto state = std::make_shared<State>();
    if (state->done == nullptr) return "busy";
    Application::GetInstance().Schedule([state, work]() mutable {
        state->result = work();
        xSemaphoreGive(state->done);
    });
    return xSemaphoreTake(state->done, pdMS_TO_TICKS(3000)) == pdTRUE ? state->result : "busy";
}

cJSON* Error(const char* message) {
    cJSON* json = cJSON_CreateObject();
    cJSON_AddStringToObject(json, "error", message);
    AddNow(json);
    return json;
}

}  // namespace

NotesService& NotesService::GetInstance() {
    static NotesService instance;
    return instance;
}

int64_t NotesService::LocalNow() {
    const time_t now = time(nullptr);
    return now >= kClockSetAfter ? static_cast<int64_t>(now) + TimeOffset::GetHours() * 3600 : 0;
}

void NotesService::Load() {
    std::lock_guard<std::mutex> lock(mutex_);
    Settings settings(kNamespace);
    for (int slot = 0; slot < static_cast<int>(notes_core::kMaxNotes); ++slot) {
        const std::string value = settings.GetString(SlotKey(slot));
        if (value.empty())
            continue;
        Note note;
        if (!notes_core::Deserialize(value, note)) {
            ESP_LOGW(kTag, "NOTE_SKIPPED slot=%d", slot);
            continue;
        }
        note.slot = slot;
        last_id_ = std::max(last_id_, note.id);
        notes_.push_back(std::move(note));
    }
    ESP_LOGI(kTag, "NOTES_LOADED count=%u", static_cast<unsigned>(notes_.size()));
}

bool NotesService::StoreLocked(const Note& note) {
    Settings settings(kNamespace, true);
    return settings.TrySetString(SlotKey(note.slot), notes_core::Serialize(note)) &&
           settings.Commit();
}

Note* NotesService::FindLocked(int id) {
    for (auto& note : notes_) {
        if (note.id == id)
            return &note;
    }
    return nullptr;
}

void NotesService::LeaveQueueLocked(int id) {
    const bool shown = !queue_.empty() && queue_.front().id == id;
    queue_.erase(
        std::remove_if(queue_.begin(), queue_.end(), [id](const Shown& s) { return s.id == id; }),
        queue_.end());
    // Someone is at the screen: the next one, if any, is seen without a signal.
    if (shown || queue_.empty())
        ringer_.Stop();
}

bool NotesService::RemoveLocked(int id, std::string* text) {
    Note* note = FindLocked(id);
    if (note == nullptr)
        return false;
    if (text != nullptr)
        *text = note->text;
    Settings(kNamespace, true).EraseKey(SlotKey(note->slot));
    notes_.erase(notes_.begin() + (note - notes_.data()));
    LeaveQueueLocked(id);
    generation_.fetch_add(1, std::memory_order_acq_rel);
    ESP_LOGI(kTag, "NOTE_DELETED id=%d left=%u", id, static_cast<unsigned>(notes_.size()));
    return true;
}

void NotesService::DismissLocked(int id) {
    Note* note = FindLocked(id);
    if (note != nullptr && note->kind == Kind::kOnce && !note->done) {
        note->done = true;
        if (!StoreLocked(*note))
            ESP_LOGE(kTag, "NOTE_STORE_FAILED id=%d", id);
    }
    LeaveQueueLocked(id);
    generation_.fetch_add(1, std::memory_order_acq_rel);
    ESP_LOGI(kTag, "NOTE_DISMISSED id=%d", id);
}

void NotesService::DismissAsync(int id) {
    Application::GetInstance().Schedule([this, id]() {
        std::lock_guard<std::mutex> lock(mutex_);
        DismissLocked(id);
    });
}

void NotesService::RemoveAsync(int id) {
    Application::GetInstance().Schedule([this, id]() {
        std::lock_guard<std::mutex> lock(mutex_);
        RemoveLocked(id);
    });
}

const char* NotesService::SaveFromWeb(int id, const notes_core::Request& request) {
    Note note;
    if (const char* error = notes_core::Build(request, LocalNow(), note)) return WebCode(error);
    return OnMainTask([this, id, note]() mutable -> const char* {
        std::lock_guard<std::mutex> lock(mutex_);
        if (id != 0) {
            Note* old = FindLocked(id);
            if (old == nullptr) return "not_found";
            note.id = id;
            note.slot = old->slot;
            if (!StoreLocked(note)) return "store";
            *old = note;
            LeaveQueueLocked(id);  // an open reminder of the old text closes
        } else {
            if (notes_.size() >= notes_core::kMaxNotes) return "full";
            for (note.slot = 0; std::any_of(notes_.begin(), notes_.end(),
                                            [&](const Note& other) { return other.slot == note.slot; });) {
                ++note.slot;
            }
            note.id = last_id_ + 1;
            if (!StoreLocked(note)) return "store";
            last_id_ = note.id;
            notes_.push_back(note);
        }
        generation_.fetch_add(1, std::memory_order_acq_rel);
        ESP_LOGI(kTag, "NOTE_WEB_SAVED id=%d kind=%d", note.id, static_cast<int>(note.kind));
        return nullptr;
    });
}

const char* NotesService::RemoveFromWeb(int id) {
    return OnMainTask([this, id]() -> const char* {
        std::lock_guard<std::mutex> lock(mutex_);
        return RemoveLocked(id) ? nullptr : "not_found";
    });
}

std::vector<Note> NotesService::GetNotes() const {
    std::vector<Note> notes;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        notes = notes_;
    }
    notes_core::Sort(notes, LocalNow());
    return notes;
}

NotesService::Reminder NotesService::GetReminder() const {
    std::lock_guard<std::mutex> lock(mutex_);
    Reminder out;
    if (queue_.empty())
        return out;
    if (queue_.front().id == kTimerId) {
        out.id = kTimerId;
        out.text = timer_name_;
        out.duration = timer_total_;
        out.more = static_cast<int>(queue_.size()) - 1;
        return out;
    }
    for (const auto& note : notes_) {
        if (note.id != queue_.front().id)
            continue;
        out.id = note.id;
        out.text = note.text;
        out.daily = note.kind == Kind::kDaily;
        out.minute = out.daily ? note.minute : static_cast<int>(note.due / 60 % 1440);
        out.missed = queue_.front().missed;
        out.more = static_cast<int>(queue_.size()) - 1;
    }
    return out;
}

NotesService::Timer NotesService::GetTimer() const {
    std::lock_guard<std::mutex> lock(mutex_);
    Timer out;
    if (timer_end_us_ == 0) return out;
    // Rounded up: the full time is seen at the start and 00:01 in the last second.
    out.remaining = std::max<int>(1, static_cast<int>((timer_end_us_ - esp_timer_get_time() + 999999) / 1000000));
    out.total = timer_total_;
    out.name = timer_name_;
    return out;
}

void NotesService::StopTimerLocked() {
    timer_end_us_ = 0;
    LeaveQueueLocked(kTimerId);
    generation_.fetch_add(1, std::memory_order_acq_rel);
    ESP_LOGI(kTag, "TIMER_STOPPED");
}

void NotesService::StopTimerAsync() {
    Application::GetInstance().Schedule([this]() {
        std::lock_guard<std::mutex> lock(mutex_);
        StopTimerLocked();
    });
}

void NotesService::Tick() {
    const auto state = Application::GetInstance().GetDeviceState();
    if (!ready_) {
        if (state != kDeviceStateIdle)
            return;
        ready_ = true;
    }
    const int64_t now = LocalNow();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        bool added = false;
        if (timer_end_us_ != 0 && esp_timer_get_time() >= timer_end_us_) {
            timer_end_us_ = 0;
            queue_.insert(queue_.begin(), {kTimerId, false});  // it is wanted at this very moment
            added = true;
            ESP_LOGI(kTag, "TIMER_DONE total=%d", timer_total_);
        }
        if (now > 0) {
            for (const auto& due : watcher_.Check(notes_, now)) {
                const bool open =
                    std::any_of(queue_.begin(), queue_.end(), [&](const Shown& s) { return s.id == due.id; });
                if (open && FindLocked(due.id)->kind == Kind::kOnce) continue;
                // A daily one still open since yesterday signals again.
                if (!open) queue_.push_back({due.id, due.missed});
                added = true;
                ESP_LOGI(kTag, "NOTE_DUE id=%d missed=%d", due.id, due.missed ? 1 : 0);
            }
        }
        if (added) {
            ringer_.Start(esp_timer_get_time() / 1000000);
            ring_count_.fetch_add(1, std::memory_order_acq_rel);
            generation_.fetch_add(1, std::memory_order_acq_rel);
        }
    }
    Ring();
    if (now > 0 && state == kDeviceStateIdle)
        SyncClock(now);
}

void NotesService::Ring() {
    if (!ringer_.Active())
        return;
    auto& app = Application::GetInstance();
    const auto state = app.GetDeviceState();
    notes_core::Ringer::Input input;
    input.now = esp_timer_get_time() / 1000000;
    input.idle = state == kDeviceStateIdle;
    input.listening = state == kDeviceStateListening;
    input.media_playing =
        SdMusicPlayer::GetInstance().IsPlaying() || InternetRadioPlayer::GetInstance().IsActive();
    input.output_idle = app.GetAudioService().IsPlaybackIdle();
    switch (ringer_.Tick(input)) {
        case notes_core::Ringer::Action::kPauseMedia:
            // The same pause as for a conversation with the assistant.
            ESP_LOGI(kTag, "NOTE_RING pause media");
            MediaPlayer::GetInstance().PauseForVoice();
            break;
        case notes_core::Ringer::Action::kBeep:
            ESP_LOGI(kTag, "NOTE_RING beep");
            ring_count_.fetch_add(1, std::memory_order_acq_rel);
            app.PlaySound(GetReminder().id == kTimerId ? Lang::Sounds::OGG_TIMER
                                                       : Lang::Sounds::OGG_REMINDER);
            break;
        case notes_core::Ringer::Action::kResumeMedia:
            // In a conversation its end resumes the media.
            ESP_LOGI(kTag, "NOTE_RING resume media idle=%d", input.idle ? 1 : 0);
            if (input.idle)
                MediaPlayer::GetInstance().PlayForVoice();
            break;
        case notes_core::Ringer::Action::kNone:
            break;
    }
}

// The server gives the time only at the start. Once a day, after the hour the
// daylight saving time changes at, it is asked again: the clock of the chip
// drifts and the time zone may have moved.
void NotesService::SyncClock(int64_t now) {
    static const int minute = [] {
        uint8_t mac[6] = {};
        esp_read_mac(mac, ESP_MAC_WIFI_STA);
        return 4 * 60 + 5 + mac[5] % 40;  // not every device at once
    }();
    const int64_t day = notes_core::DayNumber(now);
    const bool after = now - day * 86400 >= minute * 60;
    if (synced_day_ < 0)
        synced_day_ = after ? day : day - 1;  // the start has just set the clock
    if (!after || day == synced_day_)
        return;
    const int64_t uptime = esp_timer_get_time() / 1000000;
    if (uptime < sync_retry_at_)
        return;
    sync_retry_at_ = uptime + 600;
    // The secure connection needs memory, which a playing stream may be using.
    if (InternetRadioPlayer::GetInstance().IsActive() || SdMusicPlayer::GetInstance().IsPlaying() ||
        heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) < 16 * 1024) {
        return;
    }
    // Internal stack: the request reads NVS.
    xTaskCreate(
        [](void*) {
            const bool ok = std::make_unique<Ota>()->SyncTime();
            ESP_LOGI(kTag, "CLOCK_SYNC ok=%d", ok ? 1 : 0);
            if (ok) {
                Application::GetInstance().Schedule([]() {
                    auto& self = GetInstance();
                    self.synced_day_ = notes_core::DayNumber(LocalNow());
                });
            }
            vTaskDelete(nullptr);
        },
        "clock_sync", 8192, nullptr, 2, nullptr);
}

void NotesService::RegisterTimerTools() {
    auto& server = McpServer::GetInstance();
    server.AddTool(
        "timer",
        "The countdown timer of the device. action=start (\"set a timer for 5 minutes\"): give minutes and/or seconds, "
        "and name: what it is for, in the user's language, if the user said it. It is shown on the screen and the device "
        "plays a sound at the end; one timer at a time, a new one replaces the running one. action=status: how much time "
        "is left. action=stop: stop it, or close its signal. To be reminded of something at a time, use the notes tool.",
        PropertyList({Property("action", kPropertyTypeString),
                      Property("minutes", kPropertyTypeInteger, 0, 0, 1440),
                      Property("seconds", kPropertyTypeInteger, 0, 0, 3600),
                      Property("name", kPropertyTypeString, std::string(""))}),
        [this](const PropertyList& properties) -> ReturnValue {
            const std::string action = properties["action"].value<std::string>();
            if (action == "start") {
                return StartTimer(properties["minutes"].value<int>() * 60 + properties["seconds"].value<int>(),
                                  properties["name"].value<std::string>());
            }
            if (action == "status") {
                const Timer timer = GetTimer();
                if (timer.remaining == 0) return Error("no timer is running");
                cJSON* json = cJSON_CreateObject();
                cJSON_AddStringToObject(json, "left", notes_core::Duration(timer.remaining).c_str());
                cJSON_AddStringToObject(json, "total", notes_core::Duration(timer.total).c_str());
                if (!timer.name.empty()) cJSON_AddStringToObject(json, "name", timer.name.c_str());
                return json;
            }
            if (action == "stop") {
                std::lock_guard<std::mutex> lock(mutex_);
                StopTimerLocked();
                return true;
            }
            return Error("action must be start, status or stop");
        });
}

cJSON* NotesService::StartTimer(int total, const std::string& name) {
    if (total <= 0) return Error("the duration is missing: ask for how long");
    std::lock_guard<std::mutex> lock(mutex_);
    const bool replaced = timer_end_us_ != 0;
    StopTimerLocked();
    timer_total_ = total;
    timer_name_ = notes_core::Cut(name, 60);
    timer_end_us_ = esp_timer_get_time() + static_cast<int64_t>(total) * 1000000;
    ESP_LOGI(kTag, "TIMER_STARTED total=%d", total);
    cJSON* json = cJSON_CreateObject();
    cJSON_AddStringToObject(json, "started", notes_core::Duration(total).c_str());
    if (replaced) cJSON_AddBoolToObject(json, "replaced_previous_timer", true);
    return json;
}

void NotesService::RegisterMcpTools() {
    Load();
    RegisterTimerTools();
    auto& server = McpServer::GetInstance();
    server.AddTool(
        "notes",
        "The user's notes and reminders on the device. action=add: write down a note or set a reminder; at its time the "
        "device itself shows the note and plays a sound. Pass time as 24-hour HH:MM; if morning or evening is unclear, "
        "ask first. day: empty when the user names only a time, the reminder then comes every day until it is deleted; "
        "today, tomorrow, an English weekday (monday) or YYYY-MM-DD for a single reminder. For \"in 20 minutes\" pass "
        "in_minutes and leave time and day empty. Without a time the note is only kept in the list. Chosen weekdays, "
        "weekly and monthly repeats are not supported: say so. Keep the text short, in the user's language, without the "
        "time. Then say aloud what was saved: the text, the time, and whether it is every day or which day. "
        "action=list: all of them with their ids and times, read them out in short. action=delete: delete one by its id "
        "from the list. To change a note, delete it and add it again.",
        PropertyList({Property("action", kPropertyTypeString),
                      Property("text", kPropertyTypeString, std::string("")),
                      Property("time", kPropertyTypeString, std::string("")),
                      Property("day", kPropertyTypeString, std::string("")),
                      Property("in_minutes", kPropertyTypeInteger, 0, 0, 10080),
                      Property("id", kPropertyTypeInteger, 0)}),
        [this](const PropertyList& properties) -> ReturnValue {
            const std::string action = properties["action"].value<std::string>();
            if (action == "add") return AddNote(properties);
            if (action == "list") return ListNotes();
            if (action == "delete") return DeleteNote(properties["id"].value<int>());
            return Error("action must be add, list or delete");
        });
}

cJSON* NotesService::AddNote(const PropertyList& properties) {
    Note note;
    const char* error = notes_core::Build(
        {properties["text"].value<std::string>(), properties["time"].value<std::string>(),
         properties["day"].value<std::string>(), properties["in_minutes"].value<int>()},
        LocalNow(), note);
    if (error != nullptr)
        return Error(error);
    std::lock_guard<std::mutex> lock(mutex_);
    // The same note again (a repeated call): the one that exists.
    for (const auto& old : notes_) {
        if (!old.done && old.kind == note.kind && old.minute == note.minute &&
            old.due == note.due && old.text == note.text) {
            return NoteJson(old);
        }
    }
    if (notes_.size() >= notes_core::kMaxNotes) {
        return Error("the list is full (30 notes): offer to delete some of them");
    }
    for (note.slot = 0; std::any_of(notes_.begin(), notes_.end(), [&](const Note& old) {
             return old.slot == note.slot;
         });) {
        ++note.slot;
    }
    note.id = last_id_ + 1;
    if (!StoreLocked(note))
        return Error("the note could not be saved");
    last_id_ = note.id;
    notes_.push_back(note);
    generation_.fetch_add(1, std::memory_order_acq_rel);
    ESP_LOGI(kTag, "NOTE_ADDED id=%d kind=%d minute=%d due=%lld", note.id,
             static_cast<int>(note.kind), note.minute, static_cast<long long>(note.due));
    cJSON* json = NoteJson(note);
    cJSON_AddBoolToObject(json, "saved", true);
    AddNow(json);
    return json;
}

cJSON* NotesService::ListNotes() {
    cJSON* json = cJSON_CreateObject();
    AddNow(json);
    cJSON* list = cJSON_AddArrayToObject(json, "notes");
    const auto notes = GetNotes();
    // One answer holds about 8 KB: a long list comes with shortened texts.
    size_t bytes = 0;
    for (const auto& note : notes) bytes += note.text.size() + 90;
    for (const auto& note : notes) {
        cJSON_AddItemToArray(list, NoteJson(note, bytes > 6500 ? 40 : notes_core::kMaxTextChars));
    }
    return json;
}

cJSON* NotesService::DeleteNote(int id) {
    std::string text;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!RemoveLocked(id, &text)) {
        return Error("there is no note with this id: call notes with action=list");
    }
    cJSON* json = cJSON_CreateObject();
    cJSON_AddStringToObject(json, "deleted", text.c_str());
    return json;
}
