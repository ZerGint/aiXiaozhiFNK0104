// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef TEXT_FILES_H
#define TEXT_FILES_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// The assistant finds and reads text files from /texts on the SD card: three
// MCP tools, read only, nothing outside that folder. The text goes to the
// server of the assistant, so the owner puts there only what may leave the
// device.
//
// When a text is read aloud, the device itself remembers the place in
// /text_bookmarks.json and the next texts.read_aloud tells the assistant about it.
void RegisterTextFileMcpTools();

// The list of the files for the screen: read on the background worker (the card
// may be slow) and kept until the next request.
struct TextFileList {
    enum class State { kLoading, kNoCard, kReady };
    struct File {
        std::string name;
        size_t bytes = 0;
    };
    State state = State::kLoading;
    std::vector<File> files;
};
// False when the worker is busy: ask again later.
bool RequestTextFileList();
TextFileList GetTextFileList();
// Changes with every new list.
uint32_t TextFileListGeneration();

// A sentence the assistant starts to say (subtitle of the server). Any task.
void TextFilesOnSpoken(const char* sentence);
// The user said something: reading aloud may have been interrupted. Any task.
void TextFilesOnUserSpoke();

#endif
