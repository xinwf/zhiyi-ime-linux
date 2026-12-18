// Copyright (c) 2026 Zhiyi IME Linux port contributors. GPL-3.0-only.
#include "config.h"

#include <fstream>
#include <json.hpp>

namespace zhiyi {
namespace {

template <typename T>
void get_if(const nlohmann::json& j, const char* key, T& out) {
    if (j.contains(key)) {
        try {
            out = j.at(key).get<T>();
        } catch (const std::exception&) {
            // Keep the default on malformed user config.
        }
    }
}

}  // namespace

bool Config::load(const std::string& path) {
    std::ifstream in(path);
    if (!in) return false;
    try {
        nlohmann::json j;
        in >> j;
        get_if(j, "page_size", page_size);
        get_if(j, "chinese_punctuation", chinese_punctuation);
        get_if(j, "full_shape", full_shape);
        get_if(j, "enable_initials", enable_initials);
        get_if(j, "enable_sentence", enable_sentence);
        get_if(j, "default_english", default_english);
        get_if(j, "fuzzy", fuzzy);
        get_if(j, "shuangpin", shuangpin);
        get_if(j, "layout", layout);
        get_if(j, "typo_correction", typo_correction);
        get_if(j, "page_up_keys", page_up_keys);
        get_if(j, "page_down_keys", page_down_keys);
        get_if(j, "phrase_enable", phrase_enable);
        get_if(j, "phrase_builtin_time", phrase_builtin_time);
        get_if(j, "slash_symbols", slash_symbols);
        get_if(j, "backspace_hold_guard", backspace_hold_guard);
        get_if(j, "u_mode", u_mode);
        get_if(j, "v_mode", v_mode);
        get_if(j, "emoji_candidates", emoji_candidates);
        get_if(j, "symbol_follow", symbol_follow);
        get_if(j, "user_learning", user_learning);
        get_if(j, "user_dict_enable", user_dict_enable);
        get_if(j, "auto_pair", auto_pair);
        get_if(j, "auto_space", auto_space);
        get_if(j, "next_words", next_words);
        get_if(j, "learning_chinese_target", learning_chinese_target);
        get_if(j, "learning_english_target", learning_english_target);
    } catch (const std::exception&) {
        return false;
    }
    if (page_size < 1 || page_size > 10) page_size = 9;
    if (layout != "horizontal") layout = "vertical";
    if (page_up_keys.empty()) page_up_keys = "-";
    if (page_down_keys.empty()) page_down_keys = "=";
    fuzzy &= 0x3ffu;
    return true;
}

bool Config::save(const std::string& path) const {
    nlohmann::json j = {
        {"page_size", page_size},
        {"chinese_punctuation", chinese_punctuation},
        {"full_shape", full_shape},
        {"enable_initials", enable_initials},
        {"enable_sentence", enable_sentence},
        {"default_english", default_english},
        {"fuzzy", fuzzy},
        {"shuangpin", shuangpin},
        {"layout", layout},
        {"typo_correction", typo_correction},
        {"page_up_keys", page_up_keys},
        {"page_down_keys", page_down_keys},
        {"phrase_enable", phrase_enable},
        {"phrase_builtin_time", phrase_builtin_time},
        {"slash_symbols", slash_symbols},
        {"backspace_hold_guard", backspace_hold_guard},
        {"u_mode", u_mode},
        {"v_mode", v_mode},
        {"emoji_candidates", emoji_candidates},
        {"symbol_follow", symbol_follow},
        {"user_learning", user_learning},
        {"user_dict_enable", user_dict_enable},
        {"auto_pair", auto_pair},
        {"auto_space", auto_space},
        {"next_words", next_words},
        {"learning_chinese_target", learning_chinese_target},
        {"learning_english_target", learning_english_target},
    };
    std::ofstream out(path);
    if (!out) return false;
    out << j.dump(4) << "\n";
    return true;
}

}  // namespace zhiyi
