// Copyright (c) 2026 Zhiyi IME Linux port contributors. GPL-3.0-only.
#pragma once

#include <ctime>
#include <string>
#include <string_view>
#include <vector>

namespace zhiyi {

struct PhraseEntry {
    std::string code;
    int position = 1;  // 1..9
    std::string text;
    std::size_t order = 0;
};

class CustomPhrases {
public:
    // Reads <user_dir>/phrases/phrases.ini (Sogou format), plus
    // <user_dir>/phrases.ini and Rime custom_phrase.txt if present.
    void load(const std::string& user_dir);
    // Reload when one of the phrase files changed on disk.
    void refresh_if_changed();
    bool enabled() const { return loaded_; }
    const std::string& user_dir() const { return user_dir_; }

    std::vector<PhraseEntry> lookup(const std::string& code) const;

    static std::string decode_bytes(std::string_view bytes);
    static std::string expand_variables(std::string_view raw, std::time_t now);

    static std::vector<std::string> builtin_date(std::time_t now);
    static std::vector<std::string> builtin_time(std::time_t now);
    static std::vector<std::string> builtin_week(std::time_t now);

private:
    std::string user_dir_;
    bool loaded_ = false;
    std::vector<PhraseEntry> entries_;
    long long last_mtime_ = -1;

    void load_file(const std::string& path, bool rime);
    void remember_mtime(const std::string& path);
};

// Convert Sogou phrase file bytes (UTF-8 / UTF-16 / GBK) to UTF-8.
std::string decode_text_file(std::string_view bytes);

}  // namespace zhiyi
