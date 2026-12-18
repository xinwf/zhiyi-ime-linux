// Copyright (c) 2026 Zhiyi IME Linux port contributors. GPL-3.0-only.
#pragma once

#include <map>
#include <string>

namespace zhiyi {

// Learning-mode glossaries. Language packs are plain UTF-8 TSV files under
// <data_dir>/glossary/, e.g. zh-en.tsv / en-zh.tsv, with lines
//     word<TAB>translation[<TAB>comment]
// Missing packs simply disable the feature (offline graceful degradation).
class Glossary {
public:
    void load(const std::string& data_dir, const std::string& zh_target,
              const std::string& en_target);
    bool has_chinese() const { return !zh_.empty(); }
    bool has_english() const { return !en_.empty(); }
    std::string chinese_target() const { return zh_target_; }
    std::string english_target() const { return en_target_; }

    std::string lookup_chinese(const std::string& word) const;
    std::string lookup_english(const std::string& word) const;

    bool load_file(const std::string& path, std::map<std::string, std::string>* out);

private:
    std::string zh_target_;
    std::string en_target_;
    std::map<std::string, std::string> zh_;
    std::map<std::string, std::string> en_;
};

}  // namespace zhiyi
