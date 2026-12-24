// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "web_files.h"

#include <cJSON.h>
#include <dirent.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_vfs_fat.h>
#include <fcntl.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

#include "media/sd_music_player.h"
#include "notes/notes_service.h"
#include "storage_manager.h"

extern const char kMusicPortalHtml[] asm("_binary_music_portal_html_start");

namespace fnk_web_files {
namespace {

constexpr char kTag[] = "WebFiles";
constexpr char kRoot[] = "/sdcard";
constexpr char kMusic[] = "/sdcard/music";
// The folders of the page: the music and the texts the assistant reads (media/text_files.cc).
constexpr const char* kFolders[] = {"/music", "/texts"};
constexpr char kPartSuffix[] = ".upload";
// PSRAM: the SD driver copies it through its own DMA buffer.
constexpr size_t kChunk = 16 * 1024;

using Buffer = std::unique_ptr<char, void (*)(void*)>;

Buffer MakeBuffer() {
    return Buffer(static_cast<char*>(heap_caps_aligned_alloc(64, kChunk, MALLOC_CAP_SPIRAM)), heap_caps_free);
}

esp_err_t Reply(httpd_req_t* request, const char* error = nullptr, const char* status = "400 Bad Request") {
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    if (error == nullptr) return httpd_resp_sendstr(request, "{\"success\":true}");
    httpd_resp_set_status(request, status);
    const std::string json = std::string("{\"success\":false,\"error\":\"") + error + "\"}";
    return httpd_resp_sendstr(request, json.c_str());
}

int HexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c |= 0x20;
    return (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
}

// "?path=%2Fmusic%2Fa.mp3" -> "/sdcard/music/a.mp3". Only the folders of kFolders and
// what is in them; false for anything else.
bool CardPath(httpd_req_t* request, std::string& path) {
    const size_t length = httpd_req_get_url_query_len(request);
    if (length == 0 || length > 1500) return false;
    std::string query(length + 1, '\0'), raw(length + 1, '\0');
    if (httpd_req_get_url_query_str(request, query.data(), query.size()) != ESP_OK ||
        httpd_query_key_value(query.c_str(), "path", raw.data(), raw.size()) != ESP_OK) {
        return false;
    }
    std::string text;
    for (size_t i = 0; raw[i] != '\0'; ++i) {
        char c = raw[i];
        if (c == '%') {
            const int high = HexDigit(raw[i + 1]);
            const int low = high < 0 ? -1 : HexDigit(raw[i + 2]);
            if (low < 0) return false;
            c = static_cast<char>(high * 16 + low);
            i += 2;
        }
        // Control characters and what FAT does not allow in a name.
        if (static_cast<unsigned char>(c) < 0x20 || std::strchr("\\:*?\"<>|", c) != nullptr) return false;
        text += c;
    }
    if (text.empty() || text[0] != '/' || text.size() > 400) return false;
    while (!text.empty() && text.back() == '/') text.pop_back();
    // No empty, "." or ".." parts (FAT also drops trailing dots, so no part may end with one).
    for (size_t start = 1; start <= text.size() && !text.empty();) {
        size_t end = text.find('/', start);
        if (end == std::string::npos) end = text.size();
        if (end == start || text[end - 1] == '.') return false;
        start = end + 1;
    }
    for (const char* folder : kFolders) {
        const size_t length = std::strlen(folder);
        if (strncasecmp(text.c_str(), folder, length) == 0 && (text.size() == length || text[length] == '/')) {
            path = kRoot + text;
            return true;
        }
    }
    return false;
}

// One of the folders of kFolders itself: it is not removed or written over.
bool IsRoot(const std::string& path) {
    for (const char* folder : kFolders) {
        if (strcasecmp(path.c_str(), (std::string(kRoot) + folder).c_str()) == 0) return true;
    }
    return false;
}

bool IsMusic(const std::string& path) {
    return strncasecmp(path.c_str(), kMusic, sizeof(kMusic) - 1) == 0;
}

bool Mounted() { return StorageManager::GetInstance().IsSdCardMounted(); }

// The card is opened without file locks: removing a file that is being played would damage it.
bool InUse(const std::string& path) {
    return strcasecmp(SdMusicPlayer::GetInstance().GetActiveTrackPath().c_str(), path.c_str()) == 0;
}

// The player reads the folder again the next time its list is shown.
void RefreshLibrary(const std::string& path) {
    if (IsMusic(path)) SdMusicPlayer::GetInstance().MarkPlaylistDirty(SdMusicPlayer::PlaylistSource::Normal);
}

// GET /music
esp_err_t HandlePage(httpd_req_t* request) {
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_send(request, kMusicPortalHtml, HTTPD_RESP_USE_STRLEN);
}

// GET /api/files?path=/music
esp_err_t HandleList(httpd_req_t* request) {
    std::string path;
    if (!Mounted()) return Reply(request, "sd_card");
    if (!CardPath(request, path)) return Reply(request, "path");
    if (IsRoot(path)) StorageManager::GetInstance().EnsureDirectory(path.c_str());
    DIR* dir = opendir(path.c_str());
    if (dir == nullptr) return Reply(request, "not_found", "404 Not Found");
    uint64_t total = 0, free_bytes = 0;
    (void)esp_vfs_fat_info(kRoot, &total, &free_bytes);
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    char head[96];
    std::snprintf(head, sizeof(head), "{\"success\":true,\"total\":%llu,\"free\":%llu,\"items\":[",
                  static_cast<unsigned long long>(total), static_cast<unsigned long long>(free_bytes));
    esp_err_t err = httpd_resp_sendstr_chunk(request, head);
    bool first = true;
    while (err == ESP_OK) {
        const dirent* entry = readdir(dir);
        if (entry == nullptr) break;
        if (entry->d_name[0] == '.' || std::strcmp(entry->d_name, "System Volume Information") == 0) continue;
        const bool is_dir = entry->d_type == DT_DIR;
        struct stat info = {};
        if (!is_dir) (void)stat((path + "/" + entry->d_name).c_str(), &info);
        cJSON* item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "name", entry->d_name);
        cJSON_AddBoolToObject(item, "dir", is_dir);
        cJSON_AddNumberToObject(item, "size", static_cast<double>(info.st_size));
        char* printed = cJSON_PrintUnformatted(item);
        cJSON_Delete(item);
        if (printed == nullptr) continue;
        if (!first) err = httpd_resp_sendstr_chunk(request, ",");
        if (err == ESP_OK) err = httpd_resp_sendstr_chunk(request, printed);
        cJSON_free(printed);
        first = false;
    }
    closedir(dir);
    if (err == ESP_OK) err = httpd_resp_sendstr_chunk(request, "]}");
    if (err == ESP_OK) err = httpd_resp_sendstr_chunk(request, nullptr);
    return err;
}

// PUT /api/files?path=/music/a.mp3 with the file as the body. A page of another site cannot send a PUT here:
// the browser asks for a permission first, and this server never gives it.
esp_err_t HandleUpload(httpd_req_t* request) {
    std::string path;
    // An error reply before the body is read leaves it on the socket: ESP_FAIL closes the connection.
    if (!Mounted()) { Reply(request, "sd_card"); return ESP_FAIL; }
    if (!CardPath(request, path) || IsRoot(path)) { Reply(request, "path"); return ESP_FAIL; }
    if (InUse(path)) { Reply(request, "busy", "409 Conflict"); return ESP_FAIL; }
    struct stat info = {};
    const bool exists = stat(path.c_str(), &info) == 0;
    if (exists && S_ISDIR(info.st_mode)) { Reply(request, "path"); return ESP_FAIL; }
    uint64_t total = 0, free_bytes = 0;
    if (esp_vfs_fat_info(kRoot, &total, &free_bytes) == ESP_OK && request->content_len > free_bytes) {
        Reply(request, "full", "507 Insufficient Storage");
        return ESP_FAIL;
    }
    Buffer buffer = MakeBuffer();
    const std::string part = path + kPartSuffix;
    const int file = buffer ? open(part.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666) : -1;
    if (file < 0) { Reply(request, "write", "500 Internal Server Error"); return ESP_FAIL; }
    size_t left = request->content_len;
    int timeouts = 0;
    bool ok = true;
    while (ok && left > 0) {
        // Fill the whole buffer: the card is much faster with large writes than with network-sized ones.
        size_t filled = 0;
        while (filled < kChunk && left > 0) {
            const int got = httpd_req_recv(request, buffer.get() + filled, std::min(left, kChunk - filled));
            if (got == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 6) continue;
            if (got <= 0) { ok = false; break; }
            timeouts = 0;
            filled += static_cast<size_t>(got);
            left -= static_cast<size_t>(got);
        }
        if (ok && write(file, buffer.get(), filled) != static_cast<ssize_t>(filled)) ok = false;
    }
    if (close(file) != 0) ok = false;
    // FAT does not rename over an existing file.
    if (ok && exists) ok = !InUse(path) && unlink(path.c_str()) == 0;
    if (ok) ok = rename(part.c_str(), path.c_str()) == 0;
    if (!ok) {
        unlink(part.c_str());
        ESP_LOGW(kTag, "upload failed: %s", path.c_str());
        Reply(request, "write", "500 Internal Server Error");
        return ESP_FAIL;
    }
    ESP_LOGI(kTag, "uploaded %s (%u bytes)", path.c_str(), static_cast<unsigned>(request->content_len));
    RefreshLibrary(path);
    return Reply(request);
}

// GET /api/files/get?path=/music/a.mp3
esp_err_t HandleDownload(httpd_req_t* request) {
    std::string path;
    if (!Mounted() || !CardPath(request, path)) return Reply(request, "path");
    Buffer buffer = MakeBuffer();
    const int file = buffer ? open(path.c_str(), O_RDONLY) : -1;
    if (file < 0) return Reply(request, "not_found", "404 Not Found");
    httpd_resp_set_type(request, "application/octet-stream");
    // The page names the saved file itself (the link's "download" attribute), any alphabet works there.
    httpd_resp_set_hdr(request, "Content-Disposition", "attachment");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    esp_err_t err = ESP_OK;
    ssize_t got = 0;
    while (err == ESP_OK && (got = read(file, buffer.get(), kChunk)) > 0) {
        err = httpd_resp_send_chunk(request, buffer.get(), got);
    }
    close(file);
    if (got < 0) err = ESP_FAIL;
    return err == ESP_OK ? httpd_resp_send_chunk(request, nullptr, 0) : ESP_FAIL;
}

// DELETE /api/files?path=... : a file, or a folder that is empty.
esp_err_t HandleDelete(httpd_req_t* request) {
    std::string path;
    if (!Mounted()) return Reply(request, "sd_card");
    if (!CardPath(request, path) || IsRoot(path)) return Reply(request, "path");
    if (InUse(path)) return Reply(request, "busy", "409 Conflict");
    struct stat info = {};
    if (stat(path.c_str(), &info) != 0) return Reply(request, "not_found", "404 Not Found");
    if (S_ISDIR(info.st_mode)) {
        if (rmdir(path.c_str()) != 0) return Reply(request, "not_empty", "409 Conflict");
    } else if (unlink(path.c_str()) != 0) {
        return Reply(request, "write", "500 Internal Server Error");
    }
    ESP_LOGI(kTag, "deleted %s", path.c_str());
    RefreshLibrary(path);
    return Reply(request);
}

// POST /api/files/mkdir?path=/music/new (JSON content type: a plain form of another site cannot send it).
esp_err_t HandleMakeFolder(httpd_req_t* request) {
    char type[40] = {};
    if (httpd_req_get_hdr_value_str(request, "Content-Type", type, sizeof(type)) != ESP_OK ||
        std::strncmp(type, "application/json", 16) != 0) {
        return Reply(request, "path");
    }
    std::string path;
    if (!Mounted()) return Reply(request, "sd_card");
    if (!CardPath(request, path)) return Reply(request, "path");
    if (IsRoot(path)) {
        return StorageManager::GetInstance().EnsureDirectory(path.c_str()) ? Reply(request) : Reply(request, "write");
    }
    if (mkdir(path.c_str(), 0777) != 0) return Reply(request, "exists", "409 Conflict");
    return Reply(request);
}

// The notes of the device (NVS, notes/notes_service.cc): the page lists, adds, edits and deletes them.

// GET /api/notes
esp_err_t HandleNotesList(httpd_req_t* request) {
    cJSON* json = cJSON_CreateObject();
    cJSON_AddBoolToObject(json, "success", true);
    char text[24] = "";
    if (const int64_t now = NotesService::LocalNow(); now > 0) {
        const auto t = notes_core::ToDateTime(now);
        std::snprintf(text, sizeof(text), "%04d-%02d-%02d %02d:%02d", t.year, t.month, t.day, t.hour, t.minute);
    }
    cJSON_AddStringToObject(json, "now", text);
    cJSON_AddNumberToObject(json, "max", notes_core::kMaxNotes);
    cJSON* list = cJSON_AddArrayToObject(json, "notes");
    for (const auto& note : NotesService::GetInstance().GetNotes()) {
        cJSON* item = cJSON_CreateObject();
        cJSON_AddNumberToObject(item, "id", note.id);
        cJSON_AddStringToObject(item, "text", note.text.c_str());
        const char* kind = "list";
        text[0] = '\0';
        char date[12] = "";
        if (note.kind == notes_core::Kind::kDaily) {
            kind = "daily";
            std::snprintf(text, sizeof(text), "%02d:%02d", note.minute / 60, note.minute % 60);
        } else if (note.kind == notes_core::Kind::kOnce) {
            kind = "once";
            const auto t = notes_core::ToDateTime(note.due);
            std::snprintf(text, sizeof(text), "%02d:%02d", t.hour, t.minute);
            std::snprintf(date, sizeof(date), "%04d-%02d-%02d", t.year, t.month, t.day);
        }
        cJSON_AddStringToObject(item, "kind", kind);
        cJSON_AddStringToObject(item, "time", text);
        cJSON_AddStringToObject(item, "date", date);
        cJSON_AddBoolToObject(item, "done", note.done);
        cJSON_AddItemToArray(list, item);
    }
    char* printed = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    if (printed == nullptr) return Reply(request, "store", "500 Internal Server Error");
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    const esp_err_t err = httpd_resp_sendstr(request, printed);
    cJSON_free(printed);
    return err;
}

// POST /api/notes {"id":0,"text":"...","time":"HH:MM","day":"YYYY-MM-DD"}: id 0 adds a note.
// JSON only: a plain form of another site cannot send it.
esp_err_t HandleNotesSave(httpd_req_t* request) {
    char type[40] = {};
    if (httpd_req_get_hdr_value_str(request, "Content-Type", type, sizeof(type)) != ESP_OK ||
        std::strncmp(type, "application/json", 16) != 0 || request->content_len == 0 ||
        request->content_len > 2048) {
        Reply(request, "text");
        return ESP_FAIL;
    }
    std::string body(request->content_len, '\0');
    for (size_t got = 0; got < body.size();) {
        const int part = httpd_req_recv(request, body.data() + got, body.size() - got);
        if (part == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (part <= 0) return ESP_FAIL;
        got += static_cast<size_t>(part);
    }
    cJSON* json = cJSON_ParseWithLength(body.data(), body.size());
    if (json == nullptr) return Reply(request, "text");
    auto text_of = [json](const char* key) {
        const cJSON* item = cJSON_GetObjectItem(json, key);
        return cJSON_IsString(item) ? std::string(item->valuestring) : std::string();
    };
    const cJSON* id = cJSON_GetObjectItem(json, "id");
    const int note_id = cJSON_IsNumber(id) ? id->valueint : 0;
    notes_core::Request note{text_of("text"), text_of("time"), text_of("day"), 0};
    cJSON_Delete(json);
    if (note_id < 0) return Reply(request, "not_found", "404 Not Found");
    const char* error = NotesService::GetInstance().SaveFromWeb(note_id, note);
    return error == nullptr ? Reply(request) : Reply(request, error);
}

// DELETE /api/notes?id=3
esp_err_t HandleNotesDelete(httpd_req_t* request) {
    char query[32] = {}, value[12] = {};
    if (httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "id", value, sizeof(value)) != ESP_OK) {
        return Reply(request, "not_found", "404 Not Found");
    }
    const int id = std::atoi(value);
    const char* error = id > 0 ? NotesService::GetInstance().RemoveFromWeb(id) : "not_found";
    return error == nullptr ? Reply(request) : Reply(request, error);
}

}  // namespace

bool Register(httpd_handle_t server) {
    const httpd_uri_t handlers[kHandlers] = {
        {.uri = "/music", .method = HTTP_GET, .handler = HandlePage, .user_ctx = nullptr},
        {.uri = "/api/files", .method = HTTP_GET, .handler = HandleList, .user_ctx = nullptr},
        {.uri = "/api/files", .method = HTTP_PUT, .handler = HandleUpload, .user_ctx = nullptr},
        {.uri = "/api/files", .method = HTTP_DELETE, .handler = HandleDelete, .user_ctx = nullptr},
        {.uri = "/api/files/get", .method = HTTP_GET, .handler = HandleDownload, .user_ctx = nullptr},
        {.uri = "/api/files/mkdir", .method = HTTP_POST, .handler = HandleMakeFolder, .user_ctx = nullptr},
        {.uri = "/api/notes", .method = HTTP_GET, .handler = HandleNotesList, .user_ctx = nullptr},
        {.uri = "/api/notes", .method = HTTP_POST, .handler = HandleNotesSave, .user_ctx = nullptr},
        {.uri = "/api/notes", .method = HTTP_DELETE, .handler = HandleNotesDelete, .user_ctx = nullptr},
    };
    for (const auto& handler : handlers) {
        if (httpd_register_uri_handler(server, &handler) != ESP_OK) return false;
    }
    return true;
}

}  // namespace fnk_web_files
