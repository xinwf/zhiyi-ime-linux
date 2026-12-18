// Copyright (c) 2026 Zhiyi IME Linux port contributors. GPL-3.0-only.
#pragma once

#include <map>
#include <string>
#include <vector>

namespace zhiyi {

// Next-word prediction data source. The offline build ships no model: if
// <data_dir>/next_words.tsv is present it is used as a lightweight
// context -> next words table; otherwise predictions are simply disabled.
// Lines are either `prev<TAB>next<TAB>score` or `prev<TAB>next1<TAB>next2...`.
class NextWords {
public:
    bool load(const std::string& data_dir);
    bool loaded() const { return !table_.empty(); }
    std::vector<std::string> lookup(const std::string& context,
                                    std::size_t limit = 5) const;

private:
    std::map<std::string, std::vector<std::string>> table_;
};

}  // namespace zhiyi
