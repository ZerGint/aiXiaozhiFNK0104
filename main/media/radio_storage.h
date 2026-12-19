// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef RADIO_STORAGE_H
#define RADIO_STORAGE_H

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "internet_radio_player.h"

namespace RadioSearchRanking {
constexpr bool Enabled = true;
constexpr int NameWeight = 100;
constexpr int StateWeight = 20;
constexpr int MetadataWeight = 5;
constexpr int FullNameBonus = 1000;
}

class RadioStorage {
public:
    static RadioStorage& GetInstance();

    // Favorites API (/sdcard/radio_favorites.json)
    bool LoadFavorites(std::vector<RadioStationInfo>& favorites, std::string& err_msg);
    bool SaveFavorites(const std::vector<RadioStationInfo>& favorites, std::string& err_msg);
    std::string AddFavoriteUuid(const std::string& uuid);
    std::string RemoveFavoriteUuid(const std::string& uuid);
    bool ContainsFavoriteUuid(const std::string& uuid);
    std::string ListFavorites();
    bool GetFavorites(std::vector<RadioStationInfo>& favorites);
    // Size and mtime of the favorites file (one stat(), 0 when missing), so
    // the UI can tell whether its favorites snapshot is stale.
    uint64_t GetFavoritesStamp();
    // Grows when a station is added to or removed from the favorites, by touch or
    // by voice. No SD card access and no lock: the UI reads it on every update.
    uint32_t GetFavoritesRevision() const { return favorites_revision_.load(); }

    // Catalog API (/sdcard/radio_catalog.json)
    bool LoadCatalog(std::vector<RadioStationInfo>& stations, std::string& err_msg);
    bool SaveCatalog(const std::vector<RadioStationInfo>& stations, std::string& err_msg);
    bool AddOrUpdateCatalogStation(const RadioStationInfo& station, std::string& err_msg);
    bool AddOrUpdateCatalogStations(const std::vector<RadioStationInfo>& stations, std::string& err_msg);
    bool GetCatalog(std::vector<RadioStationInfo>& stations);
    // Changes only when a catalog write succeeds. UI code can use this cheap
    // counter to refresh an in-memory snapshot without touching the SD card.
    uint32_t GetCatalogGeneration();
    std::vector<RadioStationInfo> SearchCatalog(const std::string& query = "",
                                                const std::string& countrycode = "",
                                                const std::string& language = "",
                                                const std::string& tag = "",
                                                int limit = 5);
    bool GetCatalogStationByUuid(const std::string& station_uuid, RadioStationInfo& station);

private:
    RadioStorage() = default;
    ~RadioStorage() = default;
    RadioStorage(const RadioStorage&) = delete;
    RadioStorage& operator=(const RadioStorage&) = delete;

    std::vector<RadioStationInfo> SearchCatalogOnly(const std::string& query, const std::string& countrycode,
                                                    const std::string& language, const std::string& tag, int limit);
    bool LoadJsonFile(const char* path, std::vector<RadioStationInfo>& stations, std::string& err_msg);
    bool SaveJsonFileAtomic(const char* target_path, const char* tmp_path, const std::vector<RadioStationInfo>& stations, std::string& err_msg);

    bool LoadCatalogInternal(std::vector<RadioStationInfo>& stations, std::string& err_msg);
    bool SaveCatalogInternal(const std::vector<RadioStationInfo>& stations, std::string& err_msg);
    bool EnsureCatalogCacheLocked(std::string& err_msg);

    std::mutex mutex_;
    std::vector<RadioStationInfo> catalog_cache_;
    bool catalog_cache_loaded_ = false;
    uint32_t catalog_generation_ = 0;
    std::atomic<uint32_t> favorites_revision_{0};

    std::string AddFavoriteToFile(const std::string& uuid);
    std::string RemoveFavoriteFromFile(const std::string& uuid);
};

#endif // RADIO_STORAGE_H
