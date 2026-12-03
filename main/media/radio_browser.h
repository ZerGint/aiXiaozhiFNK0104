// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef RADIO_BROWSER_H
#define RADIO_BROWSER_H

#include <mutex>
#include <string>
#include <vector>

#include "internet_radio_player.h"

class RadioBrowser {
public:
    static RadioBrowser& GetInstance();

    void RegisterMcpTools();
    // TEMPORARY: diagnostic online-search hook for the radio UI.
    void TestOnlineSearch();
    std::string SearchStations(const std::string& query = "",
                               const std::string& countrycode = "",
                               const std::string& language = "",
                               const std::string& tag = "",
                               int limit = 5,
                               bool force_online = false);
    bool GetStationByUuid(const std::string& stationuuid,
                          RadioStationInfo& station,
                          std::string& err_msg);
    std::string PlayStation(const std::string& url = "",
                            const std::string& title = "",
                            const std::string& station_uuid = "");
    bool GetFirstCatalogStation(RadioStationInfo& station) const;
    void SetSelectedStationUuid(const std::string& station_uuid);
    std::string GetSelectedStationUuid() const;
    bool GetSelectedStation(RadioStationInfo& station) const;
    bool MoveSelectedStation(int delta);
    bool MoveActiveStation(int delta);
    // Catalog neighbour of station_uuid (wrapping). Does not start playback.
    bool GetAdjacentCatalogStation(const std::string& station_uuid, int delta,
                                   RadioStationInfo& station) const;
    std::string AddFavoriteStation(const std::string& station_uuid);
    std::string AddFavorite();
    std::string ListFavorites() const;
    std::string PlayFavorite(const std::string& station_uuid);
    std::string RemoveFavorite(const std::string& station_uuid);

private:
    RadioBrowser() = default;
    std::string PerformRequest(const std::string& path);
    std::string PerformOnlineSearch(const std::string& query,
                                    const std::string& countrycode,
                                    const std::string& language,
                                    const std::string& tag,
                                    int limit);
    std::string UrlEncode(const std::string& value) const;
    const std::vector<std::string> mirrors_ = {
        "http://de1.api.radio-browser.info",
        "http://nl1.api.radio-browser.info",
        "http://at1.api.radio-browser.info",
        "http://fi1.api.radio-browser.info"
    };
    // Accessed from the LVGL task, the media control task and the MCP worker.
    mutable std::mutex state_mutex_;
    size_t current_mirror_index_ = 0;   // guarded by state_mutex_
    std::string selected_station_uuid_;  // guarded by state_mutex_
};

#endif
