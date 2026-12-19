// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "manual_radio.h"

#include "radio_binary_io.h"

#include <esp_log.h>
#include <cJSON.h>

#include <sys/stat.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#define TAG "ManualRadio"

namespace {
constexpr const char* kStationsPath = "/sdcard/radio_manual.json";
constexpr const char* kStationsTmpPath = "/sdcard/radio_manual.json.tmp";
constexpr const char* kFavoritesPath = "/sdcard/radio_manual_favorites.json";
constexpr const char* kFavoritesTmpPath = "/sdcard/radio_manual_favorites.json.tmp";
constexpr const char kPrefix[] = "manual-";
constexpr long kMaxFileBytes = 96 * 1024;

std::string Trim(const std::string& text) {
    size_t begin = 0, end = text.size();
    while (begin < end && (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\r' || text[begin] == '\n')) ++begin;
    while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r' || text[end - 1] == '\n')) --end;
    return text.substr(begin, end - begin);
}

bool HasControlCharacter(const std::string& text) {
    return std::any_of(text.begin(), text.end(), [](unsigned char c) { return c < 0x20 || c == 0x7F; });
}

// http:// or https:// followed by a host; no spaces.
bool IsStreamUrl(const std::string& url) {
    const bool http = url.rfind("http://", 0) == 0;
    const bool https = url.rfind("https://", 0) == 0;
    if (!http && !https) return false;
    const size_t host = url.find("://") + 3;
    if (host >= url.size() || url[host] == '/' || url[host] == '?') return false;
    return url.find(' ') == std::string::npos;
}

bool ReadFile(const char* path, std::string& text) {
    struct stat st;
    if (stat(path, &st) != 0) {
        text.clear();
        return true;  // no file yet: empty
    }
    if (st.st_size <= 0 || st.st_size > kMaxFileBytes) return false;
    std::unique_ptr<FILE, decltype(&fclose)> file(fopen(path, "rb"), &fclose);
    if (!file) return false;
    text.resize(static_cast<size_t>(st.st_size));
    return fread(text.data(), 1, text.size(), file.get()) == text.size();
}

bool WriteFileAtomic(const char* tmp, const char* target, const std::string& text) {
    {
        std::unique_ptr<FILE, decltype(&fclose)> file(fopen(tmp, "wb"), &fclose);
        if (!file) return false;
        if (fwrite(text.data(), 1, text.size(), file.get()) != text.size()) {
            file.reset();
            remove(tmp);
            return false;
        }
        fflush(file.get());
    }
    return RadioBinaryIO::ReplaceTarget(tmp, target);
}

std::string Render(cJSON* root) {
    char* text = cJSON_PrintUnformatted(root);
    std::string out = text != nullptr ? text : "";
    if (text != nullptr) cJSON_free(text);
    cJSON_Delete(root);
    return out;
}
}  // namespace

ManualRadio& ManualRadio::GetInstance() {
    static ManualRadio instance;
    return instance;
}

bool ManualRadio::IsManualId(const std::string& id) {
    return id.rfind(kPrefix, 0) == 0;
}

bool ManualRadio::LoadLocked(std::string& error) {
    if (loaded_) return true;
    std::string text;
    if (!ReadFile(kStationsPath, text)) {
        error = "Could not read the station file";
        return false;
    }
    std::vector<ManualStation> stations;
    uint32_t next = 1;
    if (!text.empty()) {
        std::unique_ptr<cJSON, decltype(&cJSON_Delete)> root(cJSON_Parse(text.c_str()), &cJSON_Delete);
        cJSON* list = root ? cJSON_GetObjectItemCaseSensitive(root.get(), "stations") : nullptr;
        if (!cJSON_IsArray(list)) {
            error = "The station file is damaged";
            return false;
        }
        cJSON* number = cJSON_GetObjectItemCaseSensitive(root.get(), "next");
        if (cJSON_IsNumber(number) && number->valuedouble >= 1) next = static_cast<uint32_t>(number->valuedouble);
        cJSON* item = nullptr;
        cJSON_ArrayForEach(item, list) {
            cJSON* id = cJSON_GetObjectItemCaseSensitive(item, "id");
            cJSON* name = cJSON_GetObjectItemCaseSensitive(item, "name");
            cJSON* url = cJSON_GetObjectItemCaseSensitive(item, "url");
            if (!cJSON_IsString(id) || !cJSON_IsString(name) || !cJSON_IsString(url)) continue;
            ManualStation station{id->valuestring, name->valuestring, url->valuestring};
            if (!IsManualId(station.id) || station.name.empty() || !IsStreamUrl(station.url)) continue;
            stations.push_back(std::move(station));
            const uint32_t used = static_cast<uint32_t>(strtoul(stations.back().id.c_str() + sizeof(kPrefix) - 1, nullptr, 10));
            if (used >= next) next = used + 1;
        }
    }
    stations_ = std::move(stations);
    next_number_ = next;
    loaded_ = true;
    return true;
}

bool ManualRadio::SaveLocked(std::string& error) {
    cJSON* root = cJSON_CreateObject();
    cJSON* list = cJSON_AddArrayToObject(root, "stations");
    cJSON_AddNumberToObject(root, "next", next_number_);
    for (const auto& station : stations_) {
        cJSON* item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "id", station.id.c_str());
        cJSON_AddStringToObject(item, "name", station.name.c_str());
        cJSON_AddStringToObject(item, "url", station.url.c_str());
        cJSON_AddItemToArray(list, item);
    }
    if (!WriteFileAtomic(kStationsTmpPath, kStationsPath, Render(root))) {
        error = "Could not write the station file";
        return false;
    }
    ++generation_;
    return true;
}

bool ManualRadio::LoadFavoritesLocked() {
    if (favorites_loaded_) return true;
    std::string text;
    if (!ReadFile(kFavoritesPath, text)) return false;
    std::vector<std::string> ids;
    if (!text.empty()) {
        std::unique_ptr<cJSON, decltype(&cJSON_Delete)> root(cJSON_Parse(text.c_str()), &cJSON_Delete);
        cJSON* list = root ? cJSON_GetObjectItemCaseSensitive(root.get(), "ids") : nullptr;
        if (!cJSON_IsArray(list)) return false;
        cJSON* item = nullptr;
        cJSON_ArrayForEach(item, list) {
            if (cJSON_IsString(item) && IsManualId(item->valuestring)) ids.emplace_back(item->valuestring);
        }
    }
    favorites_ = std::move(ids);
    favorites_loaded_ = true;
    return true;
}

bool ManualRadio::SaveFavoritesLocked() {
    cJSON* root = cJSON_CreateObject();
    cJSON* list = cJSON_AddArrayToObject(root, "ids");
    for (const auto& id : favorites_) cJSON_AddItemToArray(list, cJSON_CreateString(id.c_str()));
    if (!WriteFileAtomic(kFavoritesTmpPath, kFavoritesPath, Render(root))) return false;
    ++generation_;
    return true;
}

bool ManualRadio::List(std::vector<ManualStation>& stations) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string error;
    if (!LoadLocked(error)) {
        ESP_LOGW(TAG, "%s", error.c_str());
        stations.clear();
        return false;
    }
    stations = stations_;
    return true;
}

bool ManualRadio::Get(const std::string& id, ManualStation& station) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string error;
    if (!LoadLocked(error)) return false;
    for (const auto& item : stations_) {
        if (item.id == id) {
            station = item;
            return true;
        }
    }
    return false;
}

bool ManualRadio::GetInfo(const std::string& id, RadioStationInfo& info) {
    ManualStation station;
    if (!Get(id, station)) return false;
    info = RadioStationInfo{};
    info.stationuuid = station.id;
    info.name = station.name;
    info.url_resolved = station.url;  // the codec stays empty: the player takes it from the stream
    return true;
}

std::string ManualRadio::Add(const std::string& raw_name, const std::string& raw_url, std::string& id) {
    const std::string name = Trim(raw_name);
    const std::string url = Trim(raw_url);
    if (name.empty()) return "The name is empty";
    if (name.size() > kMaxNameBytes) return "The name is too long";
    if (HasControlCharacter(name) || HasControlCharacter(url)) return "The text has control characters";
    if (!IsStreamUrl(url)) return "The address must start with http:// or https://";
    if (url.size() > kMaxUrlBytes) return "The address is too long";
    std::lock_guard<std::mutex> lock(mutex_);
    std::string error;
    if (!LoadLocked(error)) return error;
    if (stations_.size() >= kMaxStations) return "The list is full";
    for (const auto& item : stations_) {
        if (item.url == url) return "This address is already in the list";
    }
    ManualStation station{std::string(kPrefix) + std::to_string(next_number_), name, url};
    stations_.push_back(station);
    ++next_number_;
    if (!SaveLocked(error)) {
        stations_.pop_back();
        --next_number_;
        return error;
    }
    id = station.id;
    return "";
}

std::string ManualRadio::Remove(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string error;
    if (!LoadLocked(error)) return error;
    auto position = std::find_if(stations_.begin(), stations_.end(), [&](const ManualStation& s) { return s.id == id; });
    if (position == stations_.end()) return "The station is not in the list";
    const ManualStation removed = *position;
    const auto index = position - stations_.begin();
    stations_.erase(position);
    if (!SaveLocked(error)) {
        stations_.insert(stations_.begin() + index, removed);  // the card still holds the old file
        return error;
    }
    // a favorite of a station that is gone would hang in the list: drop it with the station
    if (LoadFavoritesLocked()) {
        auto favorite = std::find(favorites_.begin(), favorites_.end(), id);
        if (favorite != favorites_.end()) {
            favorites_.erase(favorite);
            SaveFavoritesLocked();
        }
    }
    return "";
}

bool ManualRadio::IsFavorite(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!LoadFavoritesLocked()) return false;
    return std::find(favorites_.begin(), favorites_.end(), id) != favorites_.end();
}

std::string ManualRadio::AddFavorite(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string error;
    if (!LoadLocked(error)) return error;
    if (std::none_of(stations_.begin(), stations_.end(), [&](const ManualStation& s) { return s.id == id; }))
        return "The station is not in the list";
    if (!LoadFavoritesLocked()) return "Could not read the favorites file";
    if (std::find(favorites_.begin(), favorites_.end(), id) != favorites_.end()) return "Station is already in favorites";
    favorites_.push_back(id);
    if (!SaveFavoritesLocked()) {
        favorites_.pop_back();
        return "Failed to save favorite station";
    }
    return "Station added to favorites";
}

std::string ManualRadio::RemoveFavorite(const std::string& id) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!LoadFavoritesLocked()) return "Could not read the favorites file";
    auto position = std::find(favorites_.begin(), favorites_.end(), id);
    if (position == favorites_.end()) return "Favorite station not found";
    const std::string removed = *position;
    favorites_.erase(position);
    if (!SaveFavoritesLocked()) {
        favorites_.push_back(removed);
        return "Failed to save favorites";
    }
    return "Station removed from favorites";
}

std::vector<std::string> ManualRadio::Favorites() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!LoadFavoritesLocked()) return {};
    return favorites_;
}

uint32_t ManualRadio::Generation() {
    std::lock_guard<std::mutex> lock(mutex_);
    return generation_;
}

bool ManualRadio::Adjacent(const std::string& id, int delta, ManualStation& station) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string error;
    if (!LoadLocked(error) || stations_.empty()) return false;
    auto position = std::find_if(stations_.begin(), stations_.end(), [&](const ManualStation& s) { return s.id == id; });
    if (position == stations_.end()) return false;
    const int count = static_cast<int>(stations_.size());
    const int index = static_cast<int>(position - stations_.begin());
    station = stations_[((index + delta) % count + count) % count];
    return true;
}
