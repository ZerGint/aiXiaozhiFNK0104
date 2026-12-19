// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef MANUAL_RADIO_H
#define MANUAL_RADIO_H

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "internet_radio_player.h"

// The stations the user adds by hand (name and stream address) on the web portal. They live in their own files on
// the SD card, apart from the radio-browser catalog and its favorites:
//   /sdcard/radio_manual.json            the stations, in the order they were added
//   /sdcard/radio_manual_favorites.json  the ids of the favorite ones
// A station has its own id ("manual-<n>"), so it never meets a radio-browser UUID.
struct ManualStation {
    std::string id;
    std::string name;
    std::string url;
};

class ManualRadio {
public:
    static constexpr size_t kMaxStations = 100;
    static constexpr size_t kMaxNameBytes = 64;
    static constexpr size_t kMaxUrlBytes = 400;

    static ManualRadio& GetInstance();
    static bool IsManualId(const std::string& id);

    // The stations in the order of adding. False when the SD card cannot be read.
    bool List(std::vector<ManualStation>& stations);
    bool Get(const std::string& id, ManualStation& station);
    bool GetInfo(const std::string& id, RadioStationInfo& info);  // for the player
    // Empty error: done, and `id` holds the new id. Otherwise a short English reason.
    std::string Add(const std::string& name, const std::string& url, std::string& id);
    std::string Remove(const std::string& id);  // also takes the station out of the favorites

    bool IsFavorite(const std::string& id);
    std::string AddFavorite(const std::string& id);
    std::string RemoveFavorite(const std::string& id);
    std::vector<std::string> Favorites();  // in the order of adding to the favorites

    // Changes with every successful write: the display refreshes its copy when it differs.
    uint32_t Generation();
    // The neighbour of a manual station in the list (wrapping); false when `id` is not in it.
    bool Adjacent(const std::string& id, int delta, ManualStation& station);

private:
    ManualRadio() = default;
    bool LoadLocked(std::string& error);
    bool SaveLocked(std::string& error);
    bool LoadFavoritesLocked();
    bool SaveFavoritesLocked();

    std::mutex mutex_;
    std::vector<ManualStation> stations_;
    std::vector<std::string> favorites_;
    uint32_t next_number_ = 1;
    bool loaded_ = false;
    bool favorites_loaded_ = false;
    uint32_t generation_ = 0;
};

#endif  // MANUAL_RADIO_H
