// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#ifndef TEXT_CORE_H
#define TEXT_CORE_H

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// Text work for the files the assistant reads (media/text_files.cc). Plain
// C++ without ESP-IDF, so it can be checked on a computer.
namespace text_core {

// The bytes of a file as UTF-8. Understands UTF-8, UTF-16 with a byte order
// mark and Windows-1251 (anything that is not valid UTF-8). Line ends become
// "\n", control characters are dropped.
std::string ToUtf8(const std::string& bytes);

// Lower case for Latin and Cyrillic, "ё" as "е". Every character keeps its
// length in bytes: a position in the result is a position in the source.
std::string Fold(std::string_view text);

// Words of a request, folded, without their endings ("борща" finds "борщ").
std::vector<std::string> QueryStems(std::string_view query);

// How many of the stems are in an already folded text; first = position of
// the earliest one, npos if none.
int CountStems(std::string_view folded, const std::vector<std::string>& stems, size_t* first);

// About `bytes` bytes of the text around `position`, on one line.
std::string Snippet(std::string_view text, size_t position, size_t bytes);

// At most `bytes` bytes of the text from `position`, whole characters.
std::string Phrase(std::string_view text, size_t position, size_t bytes);

// Part number `part` (from 1) of a text cut into pieces of at most max_bytes
// as they are sent (in JSON a quote or a line end takes two bytes), at the end of a line, a
// sentence or a word. *parts = how many there are. Empty when there is no such part.
std::string_view Part(std::string_view text, size_t max_bytes, int part, int* parts);

// Where a sentence starts in a text, both folded; only letters and digits are
// compared, because the server changes the punctuation of what it says.
// npos if it is not there. *end = position after it.
size_t FindSpoken(std::string_view folded, size_t from, std::string_view sentence, size_t* end);

// Follows reading aloud: gets the sentences the assistant says and finds them
// in the text. Single quotes in an answer are not reading: several sentences
// have to follow one another as they do in the text.
class ReadingTracker {
public:
    enum class Result { kNothing, kMoved, kFinished };

    void Start(std::string folded_text);
    // Reading goes on from here: look for the next sentence after this place first.
    void Seek(size_t position) {
        position_ = end_ = run_start_ = position;
        run_ = 0;
    }
    Result OnSentence(std::string_view sentence);
    // Start of the sentence said last, after kMoved.
    size_t position() const { return position_; }
    // Where the reading that goes on now began.
    size_t run_start() const { return run_start_; }
    const std::string& text() const { return text_; }

private:
    std::string text_;
    size_t position_ = 0;
    size_t end_ = 0;
    size_t run_start_ = 0;
    int run_ = 0;
};

}  // namespace text_core

#endif
