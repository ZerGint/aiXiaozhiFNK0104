// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#pragma once
// Which WakeNet model of the image listens (ported from espP4_AI): the user's
// choice, stored in NVS as a key that is part of the model name. Applied when
// the audio engine starts, so a change needs a restart. Only the models that
// are really in the model list (the assets partition) can be chosen; with
// one model nothing changes.

#include <cstdint>
#include <cstring>
#include <string>

#include <model_path.h>

#include "settings.h"

namespace wake_choice {

constexpr char kNamespace[] = "wake_word";
constexpr char kKey[] = "model";
// Keys found in the model names ("wn9_heykira_tts3", "wn9l_heygigi"...) and
// the names shown in the settings, in list order.
inline const char* const kKeys[] = {"heykira", "alexa", "jarvis", "heywanda", "hijason", "hiandy", "heygigi",
                                    "sophia", "heynova", "heybuddy", "privetesp"};
inline const char* const kNames[] = {"Hey Kira", "Alexa", "Jarvis", "Hey Wanda", "Hi Jason", "Hi Andy", "Hey GiGi",
                                     "Sophia", "Hey Nova", "Hey Buddy", "Привет ESP"};
constexpr int kCount = sizeof(kKeys) / sizeof(kKeys[0]);

inline int IndexOfKey(const std::string& key) {
    for (int i = 0; i < kCount; ++i)
        if (key == kKeys[i]) return i;
    return -1;
}

// The stored choice; the first word (Hey Kira) when nothing is stored.
inline int StoredIndex() {
    Settings settings(kNamespace, false);
    const int index = IndexOfKey(settings.GetString(kKey, kKeys[0]));
    return index < 0 ? 0 : index;
}

inline void Store(int index) {
    if (index < 0 || index >= kCount) return;
    Settings settings(kNamespace, true);
    settings.SetString(kKey, kKeys[index]);
}

// Set by Pick(): the word that listens now (-1 before the engine started or
// for a model outside the list) and a bit per word whose model is present.
inline int& ActiveIndexRef() {
    static int active = -1;
    return active;
}
inline uint32_t& AvailableMaskRef() {
    static uint32_t mask = 0;
    return mask;
}
inline int ActiveIndex() { return ActiveIndexRef(); }
inline uint32_t AvailableMask() { return AvailableMaskRef(); }

inline int IndexInName(const char* name) {
    for (int i = 0; i < kCount; ++i)
        if (std::strstr(name, kKeys[i]) != nullptr) return i;
    return -1;
}

// The WakeNet model matching the stored word; the first WakeNet model when
// it is not in the list (the behaviour before the choice existed).
inline char* Pick(srmodel_list_t* models) {
    if (models == nullptr || models->num <= 0) return nullptr;
    const int wanted = StoredIndex();
    char* first = nullptr;
    char* match = nullptr;
    uint32_t mask = 0;
    for (int i = 0; i < models->num; ++i) {
        char* name = models->model_name[i];
        if (name == nullptr || std::strncmp(name, "wn", 2) != 0) continue;
        if (first == nullptr) first = name;
        const int index = IndexInName(name);
        if (index < 0) continue;
        mask |= 1u << index;
        if (index == wanted && match == nullptr) match = name;
    }
    AvailableMaskRef() = mask;
    char* chosen = match != nullptr ? match : first;
    ActiveIndexRef() = chosen != nullptr ? IndexInName(chosen) : -1;
    return chosen;
}

}  // namespace wake_choice
