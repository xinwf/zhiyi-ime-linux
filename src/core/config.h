// Copyright (c) 2026 Zhiyi IME Linux port contributors. GPL-3.0-only.
#pragma once

#include <cstdint>
#include <string>

namespace zhiyi {

// Fuzzy pinyin groups, same bits as the upstream schema's fuzzy_groups.
enum FuzzyBit : std::uint32_t {
    kFuzzyZZh = 1u << 0,
    kFuzzyCCh = 1u << 1,
    kFuzzySSh = 1u << 2,
    kFuzzyNL = 1u << 3,
    kFuzzyAnAng = 1u << 4,
    kFuzzyEnEng = 1u << 5,
    kFuzzyInIng = 1u << 6,
    kFuzzyLR = 1u << 7,
    kFuzzyFH = 1u << 8,
    kFuzzyWangHuang = 1u << 9,
};

struct Config {
    int page_size = 9;
    bool chinese_punctuation = true;
    bool full_shape = false;
    bool enable_initials = true;
    bool enable_sentence = true;
    bool default_english = false;
    std::uint32_t fuzzy = 0;
    // "", "xiaohe", "ziranma", "microsoft", "sogou", "abc", "shoudao"
    std::string shuangpin;
    // Candidate window layout: "vertical" (rows) or "horizontal" (one line)
    std::string layout = "vertical";

    // Batch 1
    bool typo_correction = true;
    std::string page_up_keys = "-";
    std::string page_down_keys = "=";
    bool phrase_enable = true;
    bool phrase_builtin_time = true;
    bool slash_symbols = true;
    bool backspace_hold_guard = true;

    // Batch 2
    bool u_mode = true;
    bool v_mode = true;
    bool emoji_candidates = true;
    bool symbol_follow = true;
    bool user_learning = true;
    bool user_dict_enable = true;

    // Batch 3
    bool auto_pair = false;
    bool auto_space = true;
    bool next_words = true;
    // Empty means disabled. Target language pack file:
    // <data_dir>/glossary/<src>-<target>.tsv
    std::string learning_chinese_target;
    std::string learning_english_target;

    bool load(const std::string& path);
    bool save(const std::string& path) const;
};

}  // namespace zhiyi
