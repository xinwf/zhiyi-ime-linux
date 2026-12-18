// Copyright (c) 2026 Zhiyi IME Linux port contributors. GPL-3.0-only.
#include "next_words.h"

#include "text_util.h"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace zhiyi {
namespace {

bool is_number(const std::string& value) {
    if (value.empty()) return false;
    char* end = nullptr;
    std::strtod(value.c_str(), &end);
    return end && *end == '\0';
}

}  // namespace

bool NextWords::load(const std::string& data_dir) {
    table_.clear();
    std::string base = data_dir;
    while (base.size() > 1 && base.back() == '/') base.pop_back();
    std::ifstream in(base + "/next_words.tsv");
    if (!in) return false;
    struct Row {
        std::string next;
        double score;
        std::size_t order;
    };
    std::map<std::string, std::vector<Row>> rows;
    std::string line;
    std::size_t order = 0;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> fields;
        std::stringstream ss(line);
        std::string field;
        while (std::getline(ss, field, '\t')) fields.push_back(field);
        if (fields.size() < 2) continue;
        const std::string prev = to_lower_ascii(fields[0]);
        if (prev.empty()) continue;
        if (fields.size() == 3 && is_number(fields[2])) {
            rows[prev].push_back({fields[1], std::strtod(fields[2].c_str(), nullptr), order++});
        } else {
            for (std::size_t i = 1; i < fields.size(); ++i) {
                if (!fields[i].empty()) rows[prev].push_back({fields[i], 0.0, order++});
            }
        }
    }
    for (auto& item : rows) {
        auto& list = item.second;
        std::stable_sort(list.begin(), list.end(), [](const Row& a, const Row& b) {
            if (a.score != b.score) return a.score > b.score;
            return a.order < b.order;
        });
        std::vector<std::string> values;
        for (const auto& row : list) {
            if (row.next.empty()) continue;
            if (std::find(values.begin(), values.end(), row.next) == values.end()) {
                values.push_back(row.next);
            }
        }
        if (!values.empty()) table_[item.first] = std::move(values);
    }
    return !table_.empty();
}

std::vector<std::string> NextWords::lookup(const std::string& context,
                                           std::size_t limit) const {
    std::vector<std::string> out;
    if (table_.empty() || context.empty() || limit == 0) return out;
    auto it = table_.find(context);
    if (it == table_.end()) {
        it = table_.find(to_lower_ascii(context));
    }
    if (it == table_.end()) {
        // Also try the last character for a character bigram table.
        const std::string last = utf8_last_char(context);
        if (!last.empty()) it = table_.find(last);
    }
    if (it == table_.end()) return out;
    for (const auto& item : it->second) {
        if (out.size() >= limit) break;
        out.push_back(item);
    }
    return out;
}

}  // namespace zhiyi
