// Copyright (c) 2026 Zhiyi IME Linux port contributors. GPL-3.0-only.
#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "dict_format.h"

namespace zhiyi {

struct DictCandidate {
    std::string text;
    std::string code;
    std::string syllables;  // colon separated, e.g. "ni:hao"
    std::int32_t freq = 0;
    std::uint16_t flags = 0;
    std::uint32_t entry_index = 0;
};

// Read-only mmap'ed view over a generated dictionary file.
class Dictionary {
public:
    Dictionary() = default;
    ~Dictionary();
    Dictionary(const Dictionary&) = delete;
    Dictionary& operator=(const Dictionary&) = delete;

    bool open(const std::string& path);
    void close();
    bool is_open() const { return data_ != nullptr; }
    std::size_t entry_count() const { return count_; }

    // All entries whose code == `code`, ordered by frequency descending.
    std::vector<DictCandidate> exact(const std::string& code, std::size_t limit) const;

    // Highest-frequency entries whose code starts with `prefix`. The range is
    // contiguous because the index is sorted by code; a bounded top-N heap
    // keeps this cheap even for short prefixes.
    std::vector<DictCandidate> prefix(const std::string& prefix, std::size_t limit) const;

    // One specific entry by its main dictionary index (used by the short index).
    bool candidate_at(std::uint32_t index, DictCandidate* out) const;

    // Short index (abbreviation / mixed / prefix keys). Loaded separately via
    // open_short(); postings point into the main dictionary.
    bool open_short(const std::string& path);
    void close_short();
    bool has_short() const { return short_data_ != nullptr; }
    std::vector<DictCandidate> short_lookup(const std::string& key, std::size_t limit) const;
    bool has_code(const std::string& code) const;

private:
    const char* data_ = nullptr;
    std::size_t size_ = 0;
    const DictEntry* entries_ = nullptr;
    const char* strings_ = nullptr;
    std::size_t count_ = 0;
    std::size_t strings_size_ = 0;

    const char* short_data_ = nullptr;
    std::size_t short_size_ = 0;
    const ShortEntry* short_entries_ = nullptr;
    const std::uint32_t* short_postings_ = nullptr;
    const char* short_strings_ = nullptr;
    std::size_t short_count_ = 0;

    std::string code_at(const DictEntry& e) const;
    std::string text_at(const DictEntry& e) const;
    std::string syllables_at(const DictEntry& e) const;
    bool entry_at(const DictEntry& e, std::uint32_t index, DictCandidate* out) const;
    // First entry with code >= key (byte-wise strcmp semantics).
    std::size_t lower_bound(const std::string& key) const;
};

}  // namespace zhiyi
