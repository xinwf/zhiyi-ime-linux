// Copyright (c) 2026 Zhiyi IME Linux port contributors. GPL-3.0-only.
#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace zhiyi {

// Result quality of matching typed keys against a candidate's readings.
enum class MatchQuality : int {
    kNone = 0,
    kCompletion = 1,  // last syllable only begun
    kAbbrev = 2,      // initials only
    kMixed = 3,       // full syllables and initials mixed
    kFuzzy = 4,       // matched through fuzzy spellings
    kExact = 5,       // every syllable typed in full
};

MatchQuality max_quality(MatchQuality a, MatchQuality b);

// Legal syllables come from the upstream `spellings` table (exported by
// scripts/build_dictionary.py into zhiyi.syllables).
class PinyinTable {
public:
    bool load(const std::string& path);
    bool empty() const { return syllables_.empty(); }

    // Dynamic-programming segmentation, longest syllable first.
    std::vector<std::string> split(const std::string& input) const;
    // Alternative complete segmentations, best (fewest syllables) first.
    std::vector<std::vector<std::string>> split_paths(const std::string& input,
                                                      std::size_t limit = 8) const;
    std::vector<std::vector<std::string>> split_paths_with_fuzzy(
        const std::string& input, std::uint32_t fuzzy_mask, std::size_t limit = 8) const;
    // First letters of the segmented syllables ("nihao" -> "nh").
    std::string initials(const std::string& input) const;

    bool is_syllable(const std::string& value) const {
        return syllables_.count(value) != 0;
    }
    const std::set<std::string>& syllables() const { return syllables_; }

    // Fuzzy variants of one syllable (original first), capped.
    static std::vector<std::string> fuzzy_syllable_variants(const std::string& syllable,
                                                            std::uint32_t mask);
    // Fuzzy variants of a whole spelled string (split into syllables first).
    std::vector<std::string> fuzzy_variants(const std::string& input,
                                            std::uint32_t mask) const;
    // Short-index keys for a typed full-pinyin string: initials of every
    // tokenisation into full syllables and single-letter initials.
    std::vector<std::string> short_keys(const std::string& typed) const;

    // Match typed full-pinyin keys against colon separated readings.
    MatchQuality match_typed(const std::string& typed, const std::string& syllables,
                             const std::string& text, std::uint32_t fuzzy_mask) const;

private:
    std::set<std::string> syllables_;
    std::size_t max_len_ = 6;
};

// Shuangpin (double pinyin) uses the upstream schema JSON directly. Both the
// old `speller` schemas and the new `scheme.json` (`shuangpin` object) load.
class ShuangpinTable {
public:
    bool load(const std::string& schema_path);
    bool valid() const { return loaded_; }

    // Legacy conversion used by the CLI/tests: keys -> one full-pinyin reading.
    std::string convert(const std::string& keys) const;
    // All full-pinyin readings the keys can spell (pairs, zero initials and
    // single letter keys). Capped, longest-match first.
    std::vector<std::string> readings_for_keys(const std::string& keys,
                                               const PinyinTable& pinyin) const;
    // Candidate short-index keys (all-initials / mixed) derived from the keys.
    std::vector<std::string> short_keys_for(const std::string& keys,
                                            const PinyinTable& pinyin) const;
    // Match typed keys against colon separated readings.
    MatchQuality match(const std::string& keys, const std::string& syllables,
                       const std::string& text) const;
    // Match typed keys against a prefix of the reading (unfinished last
    // syllable or longer word).
    MatchQuality match_prefix(const std::string& keys, const std::string& syllables,
                              const std::string& text) const;
    // All full key spellings of one syllable.
    std::vector<std::string> syllable_keys(const std::string& syllable) const;

private:
    void ensure_pair_map(const PinyinTable& pinyin) const;

    bool loaded_ = false;
    std::unordered_map<char, std::string> initial_by_key_;
    std::unordered_map<char, std::string> final_by_key_;
    std::unordered_map<std::string, std::vector<std::string>> zero_initials_;
    std::unordered_map<std::string, std::vector<std::string>> initial_keys_;  // zh/ch/sh/letter
    std::unordered_map<std::string, std::string> final_key_;                  // final -> key
    std::unordered_map<std::string,
                       std::unordered_map<std::string, std::vector<std::string>>>
        aliases_by_initial_;
    mutable std::unordered_map<std::string, std::vector<std::string>> pair_syllables_;
    mutable std::unordered_map<std::string, std::vector<std::string>> single_syllables_;
    mutable const PinyinTable* pair_pinyin_ = nullptr;
};

}  // namespace zhiyi
