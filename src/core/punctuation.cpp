// Copyright (c) 2026 Zhiyi IME Linux port contributors. GPL-3.0-only.
#include "punctuation.h"

#include <fstream>
#include <json.hpp>

namespace zhiyi {
namespace {

void parse_table(const nlohmann::json& root, std::map<char, Punctuation::Entry>* entries) {
    const nlohmann::json* table = &root;
    if (root.contains("half_shape") && root["half_shape"].is_object()) {
        table = &root["half_shape"];
    }
    if (!table->is_object()) return;
    for (auto it = table->begin(); it != table->end(); ++it) {
        if (it.key().size() != 1) continue;
        const char key = it.key()[0];
        Punctuation::Entry entry;
        if (it.value().is_string()) {
            entry.kind = Punctuation::Entry::Kind::kCommit;
            entry.commit = it.value().get<std::string>();
        } else if (it.value().is_object()) {
            const auto& value = it.value();
            if (value.contains("pair") && value["pair"].is_array() &&
                value["pair"].size() >= 2) {
                entry.kind = Punctuation::Entry::Kind::kPair;
                entry.left = value["pair"][0].get<std::string>();
                entry.right = value["pair"][1].get<std::string>();
            } else if (value.contains("commit") && value["commit"].is_string()) {
                entry.kind = Punctuation::Entry::Kind::kCommit;
                entry.commit = value["commit"].get<std::string>();
            } else {
                continue;
            }
        } else {
            continue;
        }
        (*entries)[key] = std::move(entry);
    }
}

}  // namespace

bool Punctuation::load(const std::string& base_path, const std::string& user_path) {
    entries_.clear();
    pair_open_.clear();
    bool loaded = false;
    for (const std::string& path : {base_path, user_path}) {
        if (path.empty()) continue;
        std::ifstream in(path);
        if (!in) continue;
        try {
            nlohmann::json j;
            in >> j;
            parse_table(j, &entries_);
            loaded = true;
        } catch (const std::exception&) {
            continue;
        }
    }
    return loaded;
}

void Punctuation::reset() { pair_open_.clear(); }

std::string Punctuation::translate(char key, bool* is_pair, std::string* pair_close) {
    if (is_pair) *is_pair = false;
    if (pair_close) pair_close->clear();
    const Entry* entry = find(key);
    if (!entry) return std::string(1, key);
    if (entry->kind == Entry::Kind::kCommit) return entry->commit;
    if (is_pair) *is_pair = true;
    if (pair_close) *pair_close = entry->right;
    auto state = pair_open_.find(key);
    const bool next_is_right = state != pair_open_.end() && state->second;
    pair_open_[key] = !next_is_right;
    return next_is_right ? entry->right : entry->left;
}

}  // namespace zhiyi
