// Copyright (c) 2026 Zhiyi IME Linux port contributors. GPL-3.0-only.
#include "text_util.h"

#include <algorithm>
#include <array>

namespace zhiyi {

char32_t utf8_code_point_at(std::string_view text, std::size_t* i) {
    const auto byte = [&](std::size_t k) {
        return static_cast<unsigned char>(text[k]);
    };
    const unsigned char lead = byte(*i);
    std::size_t length = 0;
    char32_t value = 0;
    if (lead < 0x80) {
        ++*i;
        return lead;
    } else if ((lead & 0xE0) == 0xC0) {
        length = 2;
        value = lead & 0x1F;
    } else if ((lead & 0xF0) == 0xE0) {
        length = 3;
        value = lead & 0x0F;
    } else if ((lead & 0xF8) == 0xF0) {
        length = 4;
        value = lead & 0x07;
    } else {
        ++*i;
        return 0xFFFD;
    }
    if (*i + length > text.size()) {
        ++*i;
        return 0xFFFD;
    }
    for (std::size_t k = 1; k < length; ++k) {
        const unsigned char c = byte(*i + k);
        if ((c & 0xC0) != 0x80) {
            ++*i;
            return 0xFFFD;
        }
        value = (value << 6) | (c & 0x3F);
    }
    static constexpr char32_t kMinimum[] = {0, 0, 0x80, 0x800, 0x10000};
    if (value < kMinimum[length] || value > 0x10FFFF ||
        (value >= 0xD800 && value <= 0xDFFF)) {
        ++*i;
        return 0xFFFD;
    }
    *i += length;
    return value;
}

std::string utf8_encode(char32_t cp) {
    std::string out;
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
    return out;
}

std::size_t utf8_length(std::string_view text) {
    std::size_t count = 0;
    for (char c : text) {
        if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) ++count;
    }
    return count;
}

std::string utf8_first_char(std::string_view text) {
    if (text.empty()) return {};
    std::size_t i = 0;
    utf8_code_point_at(text, &i);
    return std::string(text.substr(0, i));
}

std::string utf8_last_char(std::string_view text) {
    if (text.empty()) return {};
    std::size_t start = text.size() - 1;
    while (start > 0 && text.size() - start < 4 &&
           (static_cast<unsigned char>(text[start]) & 0xC0) == 0x80) {
        --start;
    }
    return std::string(text.substr(start));
}

char32_t utf8_first_codepoint(std::string_view text) {
    if (text.empty()) return 0;
    std::size_t i = 0;
    return utf8_code_point_at(text, &i);
}

char32_t utf8_last_codepoint(std::string_view text) {
    const std::string last = utf8_last_char(text);
    return utf8_first_codepoint(last);
}

bool is_han(char32_t c) {
    return c == 0x3007 || (c >= 0x3400 && c <= 0x4DBF) ||
           (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) ||
           (c >= 0x20000 && c <= 0x2FA1F) || (c >= 0x30000 && c <= 0x323AF);
}

bool is_latin_letter(char32_t c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool is_ascii_alnum(char32_t c) {
    return (c >= '0' && c <= '9') || is_latin_letter(c);
}

bool is_word_unit(char32_t unit) {
    if (unit < 0x80) return is_ascii_alnum(unit);
    return (unit >= 0x00C0 && unit <= 0x024F && unit != 0x00D7 && unit != 0x00F7) ||
           (unit >= 0x0370 && unit <= 0x052F) ||
           (unit >= 0x3040 && unit <= 0x30FF) ||
           (unit >= 0x3400 && unit <= 0x4DBF) || (unit >= 0x4E00 && unit <= 0x9FFF) ||
           (unit >= 0xAC00 && unit <= 0xD7AF) ||
           (unit >= 0xF900 && unit <= 0xFAFF);
}

std::string to_lower_ascii(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

std::string fullwidth_ascii(char32_t ch) {
    if (ch >= 0x21 && ch <= 0x7E) return utf8_encode(ch + 0xFEE0);
    if (ch == ' ') return "\u3000";
    return utf8_encode(ch);
}

bool starts_with(std::string_view text, std::string_view prefix) {
    return text.size() >= prefix.size() &&
           text.compare(0, prefix.size(), prefix) == 0;
}

bool ends_with(std::string_view text, std::string_view suffix) {
    return text.size() >= suffix.size() &&
           text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

namespace {

struct SymbolPair {
    std::string_view open;
    std::string_view close;
};

constexpr std::array<SymbolPair, 17> kPairs = {{
    {"“", "”"}, {"‘", "’"}, {"《", "》"}, {"〈", "〉"}, {"（", "）"}, {"【", "】"},
    {"「", "」"}, {"『", "』"}, {"〔", "〕"}, {"〖", "〗"}, {"｛", "｝"}, {"［", "］"},
    {"(", ")"}, {"[", "]"}, {"{", "}"}, {"\"", "\""}, {"'", "'"},
}};

}  // namespace

std::string closing_symbol(std::string_view open) {
    for (const auto& pair : kPairs) {
        if (pair.open == open) return std::string(pair.close);
    }
    return {};
}

bool is_closing_symbol(std::string_view text) {
    for (const auto& pair : kPairs) {
        if (pair.close == text) return true;
    }
    return false;
}

std::optional<AutoPair> auto_pair_symbol(std::string_view value,
                                         std::string_view entry_close,
                                         bool word_before, char32_t after) {
    const std::string closer = !entry_close.empty()
                                   ? std::string(entry_close)
                                   : (is_closing_symbol(value) ? std::string(value)
                                                               : std::string());
    if (after != 0 && closer.size() > 0 && utf8_first_codepoint(closer) == after) {
        AutoPair step;
        step.caret_shift = 1;
        return step;
    }
    const std::string close = !entry_close.empty()
                                  ? (value != entry_close ? std::string(entry_close)
                                                          : std::string())
                                  : closing_symbol(value);
    if (close.empty() || is_word_unit(after) ||
        (close == value && word_before)) {
        return std::nullopt;
    }
    AutoPair pair;
    pair.open = std::string(value);
    pair.close = close;
    pair.caret_shift = -static_cast<int>(utf8_length(close));
    return pair;
}

TextEdge first_edge(std::string_view text, bool english) {
    if (text.empty()) return {};
    return TextEdge{utf8_first_codepoint(text), english};
}

TextEdge last_edge(std::string_view text, bool english) {
    if (text.empty()) return {};
    return TextEdge{utf8_last_codepoint(text), english};
}

bool word_gap(TextEdge left, TextEdge right) {
    return (left.english && (is_han(right.ch) || is_latin_letter(right.ch))) ||
           (right.english && (is_han(left.ch) || is_latin_letter(left.ch)));
}

void SpacedText::append(std::string_view piece, bool english_start, bool english_end) {
    if (piece.empty()) return;
    if (spaced_ && word_gap(last_, first_edge(piece, english_start))) text_ += ' ';
    text_ += piece;
    last_ = last_edge(piece, english_end);
    spaced_ = true;
}

void SpacedText::append_as_typed(std::string_view piece) {
    if (piece.empty()) return;
    text_ += piece;
    last_ = {};
    spaced_ = true;
}

}  // namespace zhiyi
