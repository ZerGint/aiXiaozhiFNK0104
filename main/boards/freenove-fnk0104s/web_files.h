// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef FNK_WEB_FILES_H
#define FNK_WEB_FILES_H

// The music page of the web portal: browse the music folder of the SD card,
// upload, download, delete files, create folders. Playlists are .m3u files in
// music/playlists, written by the page through the same calls. The same calls
// read and write the texts folder (the files the assistant reads): the page
// shows them, edits them and saves them. The notes of the device (NVS) have
// their own calls: /api/notes.

#include <esp_http_server.h>

namespace fnk_web_files {

// Number of URI handlers Register() adds (the page and eight API calls).
constexpr int kHandlers = 9;

bool Register(httpd_handle_t server);

}  // namespace fnk_web_files

#endif  // FNK_WEB_FILES_H
