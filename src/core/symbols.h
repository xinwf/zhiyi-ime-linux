// Copyright (c) 2026 Zhiyi IME Linux port contributors. GPL-3.0-only.
#pragma once

#include <map>
#include <string>
#include <vector>

namespace zhiyi {

struct SymbolCategory {
    std::string code;
    std::string name;
    std::vector<std::string> candidates;
};

// Symbol / emoji menu table (data/symbols.json) and word followers
// (symbol_words, emoji_words).
class Symbols {
public:
    bool load(const std::string& path);
    bool loaded() const { return !categories_.empty(); }

    const std::vector<SymbolCategory>& categories() const { return categories_; }
    const SymbolCategory* find_category(const std::string& code) const;

    // Categories whose code starts with `prefix` (empty: all categories).
    std::vector<const SymbolCategory*> categories_for(const std::string& prefix) const;

    // Followers of a word: symbols first, then emoji (deduplicated).
    std::vector<std::string> followers(const std::string& word, bool include_emoji) const;

private:
    std::vector<SymbolCategory> categories_;
    std::map<std::string, size_t> index_;
    std::map<std::string, std::vector<std::string>> symbol_words_;
    std::map<std::string, std::vector<std::string>> emoji_words_;
};

}  // namespace zhiyi
