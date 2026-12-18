// Copyright (c) 2026 Zhiyi IME Linux port contributors. GPL-3.0-only.
#include "symbols.h"

#include <algorithm>
#include <fstream>
#include <json.hpp>

namespace zhiyi {

bool Symbols::load(const std::string& path) {
    categories_.clear();
    index_.clear();
    symbol_words_.clear();
    emoji_words_.clear();
    std::ifstream in(path);
    if (!in) return false;
    try {
        nlohmann::json j;
        in >> j;
        if (j.contains("categories") && j["categories"].is_array()) {
            for (const auto& item : j["categories"]) {
                if (!item.is_object()) continue;
                SymbolCategory category;
                category.code = item.value("code", std::string());
                category.name = item.value("name", std::string());
                if (item.contains("candidates") && item["candidates"].is_array()) {
                    for (const auto& value : item["candidates"]) {
                        if (value.is_string()) {
                            category.candidates.push_back(value.get<std::string>());
                        }
                    }
                }
                if (category.code.empty() || category.candidates.empty()) continue;
                // If a newer catalog format groups candidates, flatten groups.
                if (item.contains("groups") && item["groups"].is_array()) {
                    for (const auto& group : item["groups"]) {
                        if (group.contains("candidates") && group["candidates"].is_array()) {
                            for (const auto& value : group["candidates"]) {
                                if (value.is_string()) {
                                    category.candidates.push_back(value.get<std::string>());
                                }
                            }
                        }
                    }
                }
                index_[category.code] = categories_.size();
                categories_.push_back(std::move(category));
            }
        }
        auto read_words = [](const nlohmann::json& obj,
                             std::map<std::string, std::vector<std::string>>* out) {
            if (!obj.is_object()) return;
            for (auto it = obj.begin(); it != obj.end(); ++it) {
                std::vector<std::string> values;
                if (it.value().is_string()) {
                    values.push_back(it.value().get<std::string>());
                } else if (it.value().is_array()) {
                    for (const auto& item : it.value()) {
                        if (item.is_string()) values.push_back(item.get<std::string>());
                    }
                }
                if (!values.empty()) (*out)[it.key()] = std::move(values);
            }
        };
        if (j.contains("symbol_words")) read_words(j["symbol_words"], &symbol_words_);
        if (j.contains("emoji_words")) read_words(j["emoji_words"], &emoji_words_);
    } catch (const std::exception&) {
        return false;
    }
    return !categories_.empty();
}

const SymbolCategory* Symbols::find_category(const std::string& code) const {
    auto it = index_.find(code);
    if (it == index_.end()) return nullptr;
    return &categories_[it->second];
}

std::vector<const SymbolCategory*> Symbols::categories_for(const std::string& prefix) const {
    std::vector<const SymbolCategory*> out;
    for (const auto& category : categories_) {
        if (prefix.empty() || category.code.compare(0, prefix.size(), prefix) == 0) {
            out.push_back(&category);
        }
    }
    return out;
}

std::vector<std::string> Symbols::followers(const std::string& word,
                                            bool include_emoji) const {
    std::vector<std::string> out;
    auto append = [&](const std::map<std::string, std::vector<std::string>>& table) {
        auto it = table.find(word);
        if (it == table.end()) return;
        for (const auto& item : it->second) {
            if (item.empty()) continue;
            if (std::find(out.begin(), out.end(), item) == out.end()) {
                out.push_back(item);
            }
        }
    };
    append(symbol_words_);
    if (include_emoji) append(emoji_words_);
    return out;
}

}  // namespace zhiyi
