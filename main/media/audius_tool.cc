// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "audius_music.h"

#if CONFIG_FNK_AUDIUS_MUSIC

#include "mcp_server.h"
#include "media_player.h"
#include "sd_music_player.h"

#include <cJSON.h>
#include <esp_netif.h>
#include <esp_random.h>

#include <algorithm>
#include <cctype>
#include <string_view>
#include <strings.h>
#include <vector>

namespace {

// Lower case (Latin and Russian letters), punctuation as single spaces: the form names are compared in.
std::string Normalize(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    bool space = true;
    for (size_t i = 0; i < text.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        if (c < 0x80 && !std::isalnum(c)) {
            if (!space) out.push_back(' ');
            space = true;
            continue;
        }
        space = false;
        if ((c == 0xD0 || c == 0xD1) && i + 1 < text.size()) {
            unsigned char d = static_cast<unsigned char>(text[++i]);
            if (c == 0xD0 && d >= 0x90 && d <= 0x9F) d += 0x20;                  // А-П
            else if (c == 0xD0 && d >= 0xA0 && d <= 0xAF) c = 0xD1, d -= 0x20;   // Р-Я
            else if ((c == 0xD0 && d == 0x81) || (c == 0xD1 && d == 0x91)) c = 0xD0, d = 0xB5;  // Ё, ё -> е
            out.push_back(static_cast<char>(c));
            out.push_back(static_cast<char>(d));
            continue;
        }
        out.push_back(static_cast<char>(c < 0x80 ? std::tolower(c) : c));
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

std::vector<std::string> Words(const std::string& text) {
    std::vector<std::string> words;
    const std::string normalized = Normalize(text);
    size_t begin = 0;
    while (begin < normalized.size()) {
        size_t end = normalized.find(' ', begin);
        if (end == std::string::npos) end = normalized.size();
        words.push_back(normalized.substr(begin, end - begin));
        begin = end + 1;
    }
    return words;
}

bool HasAllWords(const std::string& name, const std::vector<std::string>& words) {
    return std::all_of(words.begin(), words.end(),
                       [&](const std::string& word) { return name.find(word) != std::string::npos; });
}

std::string FileTitle(std::string_view path) {
    const size_t slash = path.find_last_of('/');
    if (slash != std::string_view::npos) path.remove_prefix(slash + 1);
    const size_t dot = path.find_last_of('.');
    return std::string(dot != std::string_view::npos && dot > 0 ? path.substr(0, dot) : path);
}

std::string Json(cJSON* root) {
    char* text = cJSON_PrintUnformatted(root);
    std::string result = text != nullptr ? text : "{\"success\":false}";
    cJSON_free(text);
    cJSON_Delete(root);
    return result;
}

std::string Started(const char* source, const std::string& title, const std::string& artist) {
    cJSON* root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "success", true);
    cJSON_AddStringToObject(root, "source", source);
    cJSON_AddStringToObject(root, "title", title.c_str());
    cJSON_AddStringToObject(root, "artist", artist.c_str());
    return Json(root);
}

std::string Failed(const char* message, const std::vector<std::string>& alternatives = {}) {
    cJSON* root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "success", false);
    cJSON_AddStringToObject(root, "message", message);
    if (!alternatives.empty()) {
        cJSON* list = cJSON_AddArrayToObject(root, "alternatives");
        for (const auto& name : alternatives) cJSON_AddItemToArray(list, cJSON_CreateString(name.c_str()));
    }
    return Json(root);
}

// A track of the card whose file name holds every word asked for; one of them at random when only a performer was named.
bool PlayFromCard(const std::vector<std::string>& words, bool any_of_them, std::string* title) {
    auto& sd = SdMusicPlayer::GetInstance();
    sd.EnsurePlaylist(SdMusicPlayer::PlaylistSource::Normal);
    int chosen = -1;
    uint32_t matches = 0;
    sd.ForEachTrack([&](int index, std::string_view path) {
        const std::string name = FileTitle(path);
        if (!HasAllWords(Normalize(name), words)) return true;
        // each match so far has the same chance to stay chosen
        if (++matches == 1 || (any_of_them && esp_random() % matches == 0)) {
            chosen = index;
            *title = name;
        }
        return any_of_them;
    });
    if (chosen < 0) return false;
    sd.SetSelectedTrackIndex(chosen);
    MediaPlayer::GetInstance().PlaySd(chosen);
    return true;
}

// The spelling Audius knows for a genre or a mood given in any letter case; empty when it is not one of them.
std::string KnownName(const std::string& value, const std::vector<const char*>& names) {
    for (const char* name : names) {
        if (strcasecmp(value.c_str(), name) == 0) return name;
    }
    return "";
}

std::string PlayFromAudius(const std::string& song, const std::string& artist, const std::string& mood,
                           const std::string& genre) {
    esp_netif_t* netif = esp_netif_get_default_netif();
    if (netif == nullptr || !esp_netif_is_netif_up(netif)) return Failed("Network not available");
    std::string asked = artist;
    if (!song.empty()) asked += (asked.empty() ? "" : " ") + song;
    auto& audius = AudiusMusic::GetInstance();
    std::vector<AudiusTrack> tracks;
    if (!audius.Search(asked, mood, genre, &tracks) || tracks.empty())
        return Failed("Nothing was found in Audius or it did not answer");
    const AudiusTrack* pick = asked.empty() ? &tracks.front() : nullptr;
    std::vector<std::string> alternatives;
    const std::vector<std::string> words = Words(asked);
    for (size_t i = 0; pick == nullptr && i < tracks.size(); ++i) {  // every word has to be in the artist or the title
        if (HasAllWords(Normalize(tracks[i].artist + " " + tracks[i].title), words)) pick = &tracks[i];
        else if (alternatives.size() < 6) alternatives.push_back(tracks[i].title + " - " + tracks[i].artist);
    }
    if (pick == nullptr) {
        return Failed("No track in Audius matches that title and artist. Audius holds free music of independent artists: "
                      "tell the user the song is not there and offer the alternatives or music by genre or mood.",
                      alternatives);
    }
    audius.PlayId(pick->id);
    return Started("audius", pick->title, pick->artist);
}

}  // namespace

void RegisterAudiusMcpTools() {
    std::string genre_list, mood_list;
    for (const char* name : AudiusMusic::Genres()) genre_list += std::string(genre_list.empty() ? "" : ", ") + name;
    for (const char* name : AudiusMusic::Moods()) mood_list += std::string(mood_list.empty() ? "" : ", ") + name;
    McpServer::GetInstance().AddBackgroundTool(
        "music.play",
        "THE tool for any request to play, put on or find music (not radio stations and not generated songs). Call it "
        "at once, say nothing before calling it. "
        "For a named song or artist pass `song_name` and/or `artist_name`: it looks on the SD card and then in Audius "
        "(an online catalog of free music by independent artists; famous hits are mostly not there). "
        "For a request by mood, style or occasion (\"something calm\", \"rock for training\", \"any music\") leave both "
        "names empty and choose `genre` and/or `mood` yourself from the lists: a queue of such tracks from Audius starts. "
        "The music starts after the conversation closes; say in one short sentence what you start and where it comes "
        "from, or that it was not found.\n"
        "Args:\n"
        "  `song_name`: the song title; empty when not named\n"
        "  `artist_name`: the performer; empty when not named\n"
        "  `genre`: empty, or one of: " + genre_list + "\n"
        "  `mood`: empty, or one of: " + mood_list,
        PropertyList({Property("song_name", kPropertyTypeString, std::string("")),
                      Property("artist_name", kPropertyTypeString, std::string("")),
                      Property("genre", kPropertyTypeString, std::string("")),
                      Property("mood", kPropertyTypeString, std::string(""))}),
        [](const PropertyList& properties) -> ReturnValue {
            const std::string song = properties["song_name"].value<std::string>();
            const std::string artist = properties["artist_name"].value<std::string>();
            const std::string genre_asked = properties["genre"].value<std::string>();
            const std::string mood_asked = properties["mood"].value<std::string>();
            const std::string genre = KnownName(genre_asked, AudiusMusic::Genres());
            const std::string mood = KnownName(mood_asked, AudiusMusic::Moods());
            if ((!genre_asked.empty() && genre.empty()) || (!mood_asked.empty() && mood.empty()))
                return Failed("Unknown genre or mood. Call again with a genre and a mood from the lists.");
            if (!song.empty() || !artist.empty()) {
                const std::vector<std::string> words = Words(artist + " " + song);
                std::string title;
                if (!words.empty() && PlayFromCard(words, song.empty(), &title)) return Started("sd", title, "");
            }
            return PlayFromAudius(song, artist, mood, genre);
        });
}

#endif  // CONFIG_FNK_AUDIUS_MUSIC
