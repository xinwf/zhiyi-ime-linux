// Copyright (c) 2026 Zhiyi IME Linux port contributors. GPL-3.0-only.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace zhiyi {

char32_t utf8_code_point_at(std::string_view text, std::size_t* i);
std::string utf8_encode(char32_t cp);
std::size_t utf8_length(std::string_view text);
std::string utf8_first_char(std::string_view text);
std::string utf8_last_char(std::string_view text);
char32_t utf8_first_codepoint(std::string_view text);
char32_t utf8_last_codepoint(std::string_view text);

bool is_han(char32_t c);
bool is_latin_letter(char32_t c);
bool is_ascii_alnum(char32_t c);
bool is_word_unit(char32_t c);
std::string to_lower_ascii(std::string_view text);
std::string fullwidth_ascii(char32_t ch);

bool starts_with(std::string_view text, std::string_view prefix);
bool ends_with(std::string_view text, std::string_view suffix);

// Paired symbols (docs/punctuation.md, #63). With the caret surrounded by text,
// an opening symbol types its closing one and moves the caret back; typing the
// closer right before the same closer steps over it.
struct AutoPair {
    std::string open;
    std::string close;
    int caret_shift = 0;  // UTF-16 units
};
std::string closing_symbol(std::string_view open);
bool is_closing_symbol(std::string_view text);
std::optional<AutoPair> auto_pair_symbol(std::string_view value,
                                         std::string_view entry_close,
                                         bool word_before, char32_t after);

// Automatic space between English words and Chinese characters / Latin words.
struct TextEdge {
    char32_t ch = 0;
    bool english = false;
};
TextEdge first_edge(std::string_view text, bool english);
TextEdge last_edge(std::string_view text, bool english);
bool word_gap(TextEdge left, TextEdge right);

// Reusable spaced output buffer for one commit sequence.
class SpacedText {
public:
    void append(std::string_view piece, bool english_start, bool english_end);
    void append_as_typed(std::string_view piece);
    const std::string& text() const { return text_; }
    std::string take() {
        std::string result = std::move(text_);
        text_.clear();
        spaced_ = false;
        last_ = {};
        return result;
    }

private:
    std::string text_;
    TextEdge last_;
    bool spaced_ = false;
};

}  // namespace zhiyi
