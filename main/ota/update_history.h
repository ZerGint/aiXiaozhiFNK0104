// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef UPDATE_HISTORY_H
#define UPDATE_HISTORY_H

#include <cstddef>
#include <string>
#include <string_view>

// The history of changes of the update channel: update/<board>/changes-<LANG>.txt
// in the flasher repository. Newest first; a line with a version alone starts
// its section, the lines under it are shown as they are:
//
//   1.3.12
//   - What is new.
//
//   1.3.11
//   - ...
//
// Plain C++ without ESP-IDF, so it can be checked on a computer.
namespace update_history {

// The sections after `current` up to `offered`, whole ones, at most max_bytes
// (the newest always). Empty when the file does not know the offered version
// (an old copy from a cache): the caller then shows the notes of the manifest.
inline std::string Select(std::string_view file, const char* current, const char* offered, size_t max_bytes,
                          bool (*is_version)(const char*), int (*compare)(const char*, const char*)) {
    std::string result;
    std::string section;
    bool wanted = false;
    bool offered_seen = false;
    bool full = false;
    auto finish = [&]() {
        while (!section.empty() && section.back() == '\n') section.pop_back();
        if (!section.empty() && !full) {
            if (!result.empty() && result.size() + 2 + section.size() > max_bytes) {
                full = true;  // no older ones either: no holes in the list
            } else {
                if (!result.empty()) result += "\n\n";
                result += section;
            }
        }
        section.clear();
    };
    while (!file.empty()) {
        const size_t end = file.find('\n');
        std::string line(file.substr(0, end));
        file.remove_prefix(end == std::string_view::npos ? file.size() : end + 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (is_version(line.c_str())) {
            finish();
            wanted = compare(line.c_str(), current) > 0 && compare(line.c_str(), offered) <= 0;
            offered_seen = offered_seen || compare(line.c_str(), offered) == 0;
        }
        if (wanted) section += line + "\n";
    }
    finish();
    return offered_seen ? result : std::string();
}

}  // namespace update_history

#endif
