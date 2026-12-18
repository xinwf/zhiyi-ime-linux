// Copyright (c) 2026 Zhiyi IME Linux port contributors. GPL-3.0-only.
#pragma once

#include <map>
#include <string>

namespace zhiyi {

// Custom punctuation table loaded from data/punctuation.json and optionally
// overridden by <user_dir>/punctuation.json.
class Punctuation {
public:
    struct Entry {
        enum class Kind { kCommit, kPair };
        Kind kind = Kind::kCommit;
        std::string commit;
        std::string left;
        std::string right;
    };

    bool load(const std::string& base_path, const std::string& user_path);

    bool has(char key) const { return entries_.count(key) != 0; }
    const Entry* find(char key) const {
        auto it = entries_.find(key);
        return it == entries_.end() ? nullptr : &it->second;
    }

    // What key currently types in Chinese punctuation mode. Pair entries toggle
    // between left and right half on each call. `is_pair` is set when the entry
    // is a pair; `pair_close` is the right half.
    std::string translate(char key, bool* is_pair = nullptr, std::string* pair_close = nullptr);
    void reset();

private:
    std::map<char, Entry> entries_;
    std::map<char, bool> pair_open_;
};

}  // namespace zhiyi
