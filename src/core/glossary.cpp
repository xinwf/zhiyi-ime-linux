// Copyright (c) 2026 Zhiyi IME Linux port contributors. GPL-3.0-only.
#include "glossary.h"

#include "text_util.h"

#include <fstream>
#include <sstream>

namespace zhiyi {

bool Glossary::load_file(const std::string& path,
                         std::map<std::string, std::string>* out) {
    if (!out) return false;
    std::ifstream in(path);
    if (!in) return false;
    std::string line;
    bool added = false;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        const std::size_t tab = line.find('\t');
        if (tab == std::string::npos) continue;
        const std::string word = to_lower_ascii(line.substr(0, tab));
        std::string rest = line.substr(tab + 1);
        const std::size_t tab2 = rest.find('\t');
        if (tab2 != std::string::npos) rest = rest.substr(0, tab2);
        if (word.empty() || rest.empty()) continue;
        (*out)[word] = rest;
        added = true;
    }
    return added;
}

void Glossary::load(const std::string& data_dir, const std::string& zh_target,
                    const std::string& en_target) {
    zh_.clear();
    en_.clear();
    zh_target_ = zh_target;
    en_target_ = en_target;
    std::string base = data_dir;
    while (base.size() > 1 && base.back() == '/') base.pop_back();
    if (!zh_target_.empty()) {
        std::string target = to_lower_ascii(zh_target_);
        load_file(base + "/glossary/zh-" + target + ".tsv", &zh_);
    }
    if (!en_target_.empty()) {
        std::string target = to_lower_ascii(en_target_);
        load_file(base + "/glossary/en-" + target + ".tsv", &en_);
    }
}

std::string Glossary::lookup_chinese(const std::string& word) const {
    auto it = zh_.find(word);
    return it == zh_.end() ? std::string() : it->second;
}

std::string Glossary::lookup_english(const std::string& word) const {
    auto it = en_.find(to_lower_ascii(word));
    return it == en_.end() ? std::string() : it->second;
}

}  // namespace zhiyi
