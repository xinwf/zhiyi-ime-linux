// Copyright (c) 2026 Zhiyi IME Linux port contributors. GPL-3.0-only.
#include "pinyin.h"

#include "config.h"

#include <algorithm>
#include <fstream>
#include <functional>
#include <json.hpp>
#include <set>
#include <unordered_set>

namespace zhiyi {
namespace {

std::string strip_apostrophes(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    for (char c : input) {
        if (c != '\'') out.push_back(c);
    }
    return out;
}

std::vector<std::string> split_colon(const std::string& value) {
    std::vector<std::string> parts;
    std::size_t begin = 0;
    while (begin <= value.size()) {
        const std::size_t end = value.find(':', begin);
        const std::size_t stop = end == std::string::npos ? value.size() : end;
        if (stop > begin) parts.push_back(value.substr(begin, stop - begin));
        if (end == std::string::npos) break;
        begin = end + 1;
    }
    return parts;
}

bool is_starts_with(const std::string& value, const std::string& prefix) {
    return value.size() >= prefix.size() &&
           value.compare(0, prefix.size(), prefix) == 0;
}

std::string apply_fuzzy_rule(const std::string& syllable, const std::string& rule) {
    // Rules mirror data/schemas/pinyin.full-pinyin.schema.json.
    if (rule == "z_zh") {
        if (is_starts_with(syllable, "zh")) return "z" + syllable.substr(2);
        if (!syllable.empty() && syllable[0] == 'z' &&
            !is_starts_with(syllable, "zh")) {
            return "zh" + syllable.substr(1);
        }
    } else if (rule == "c_ch") {
        if (is_starts_with(syllable, "ch")) return "c" + syllable.substr(2);
        if (!syllable.empty() && syllable[0] == 'c' &&
            !is_starts_with(syllable, "ch")) {
            return "ch" + syllable.substr(1);
        }
    } else if (rule == "s_sh") {
        if (is_starts_with(syllable, "sh")) return "s" + syllable.substr(2);
        if (!syllable.empty() && syllable[0] == 's' &&
            !is_starts_with(syllable, "sh")) {
            return "sh" + syllable.substr(1);
        }
    } else if (rule == "n_l") {
        if (!syllable.empty() && syllable[0] == 'n') return "l" + syllable.substr(1);
        if (!syllable.empty() && syllable[0] == 'l') return "n" + syllable.substr(1);
    } else if (rule == "l_r") {
        if (!syllable.empty() && syllable[0] == 'l') return "r" + syllable.substr(1);
        if (!syllable.empty() && syllable[0] == 'r') return "l" + syllable.substr(1);
    } else if (rule == "f_h") {
        if (!syllable.empty() && syllable[0] == 'f') return "h" + syllable.substr(1);
        if (!syllable.empty() && syllable[0] == 'h') return "f" + syllable.substr(1);
    } else if (rule == "an_ang") {
        if (syllable.size() >= 3 &&
            syllable.compare(syllable.size() - 3, 3, "ang") == 0) {
            return syllable.substr(0, syllable.size() - 3) + "an";
        }
        if (syllable.size() >= 2 &&
            syllable.compare(syllable.size() - 2, 2, "an") == 0) {
            return syllable.substr(0, syllable.size() - 2) + "ang";
        }
    } else if (rule == "en_eng") {
        if (syllable.size() >= 3 &&
            syllable.compare(syllable.size() - 3, 3, "eng") == 0) {
            return syllable.substr(0, syllable.size() - 3) + "en";
        }
        if (syllable.size() >= 2 &&
            syllable.compare(syllable.size() - 2, 2, "en") == 0) {
            return syllable.substr(0, syllable.size() - 2) + "eng";
        }
    } else if (rule == "in_ing") {
        if (syllable.size() >= 3 &&
            syllable.compare(syllable.size() - 3, 3, "ing") == 0) {
            return syllable.substr(0, syllable.size() - 3) + "in";
        }
        if (syllable.size() >= 2 &&
            syllable.compare(syllable.size() - 2, 2, "in") == 0) {
            return syllable.substr(0, syllable.size() - 2) + "ing";
        }
    } else if (rule == "wang_huang") {
        if (syllable == "wang") return "huang";
        if (syllable == "huang") return "wang";
    }
    return syllable;
}

const char* kFuzzyRules[] = {
    "z_zh", "c_ch", "s_sh", "n_l", "l_r", "f_h",
    "an_ang", "en_eng", "in_ing", "wang_huang",
};

MatchQuality combine_quality(bool used_full, bool used_abbr, bool used_completion,
                             bool used_fuzzy) {
    if (used_completion) return MatchQuality::kCompletion;
    if (used_abbr) return used_full ? MatchQuality::kMixed : MatchQuality::kAbbrev;
    if (used_fuzzy) return MatchQuality::kFuzzy;
    return MatchQuality::kExact;
}

}  // namespace

MatchQuality max_quality(MatchQuality a, MatchQuality b) {
    return static_cast<int>(a) >= static_cast<int>(b) ? a : b;
}

bool PinyinTable::load(const std::string& path) {
    std::ifstream in(path);
    if (!in) return false;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        syllables_.insert(line);
        max_len_ = std::max(max_len_, line.size());
    }
    return !syllables_.empty();
}

std::vector<std::string> PinyinTable::split(const std::string& input) const {
    const std::size_t n = input.size();
    std::vector<int> choice(n + 1, -1);
    std::vector<int> parts(n + 1, 0);
    if (n == 0) return {};
    choice[0] = 0;
    parts[0] = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (choice[i] < 0) continue;
        const std::size_t limit = std::min(max_len_, n - i);
        for (std::size_t len = limit; len > 0; --len) {
            const std::string piece = input.substr(i, len);
            if (syllables_.count(piece) == 0) continue;
            if (choice[i + len] < 0 || parts[i] + 1 < parts[i + len]) {
                choice[i + len] = static_cast<int>(len);
                parts[i + len] = parts[i] + 1;
            }
        }
    }
    std::vector<std::string> result;
    if (choice[n] < 0) {
        // Incomplete trailing syllable: keep the leading complete ones.
        std::size_t i = 0;
        while (i < n && choice[i] >= 0) {
            const int len = choice[i];
            if (len <= 0) break;
            result.push_back(input.substr(i, len));
            i += len;
        }
        if (i < n) result.push_back(input.substr(i));
        return result;
    }
    std::size_t i = n;
    while (i > 0) {
        const int len = choice[i];
        result.push_back(input.substr(i - len, len));
        i -= len;
    }
    std::reverse(result.begin(), result.end());
    return result;
}

std::vector<std::vector<std::string>> PinyinTable::split_paths(
    const std::string& input, std::size_t limit) const {
    std::vector<std::vector<std::string>> paths;
    if (input.empty()) return paths;
    std::vector<std::string> current;
    std::function<void(std::size_t)> dfs = [&](std::size_t pos) {
        if (paths.size() >= limit) return;
        if (pos == input.size()) {
            paths.push_back(current);
            return;
        }
        const std::size_t max_len = std::min(max_len_, input.size() - pos);
        for (std::size_t len = max_len; len > 0; --len) {
            const std::string piece = input.substr(pos, len);
            if (syllables_.count(piece) == 0) continue;
            current.push_back(piece);
            dfs(pos + len);
            current.pop_back();
            if (paths.size() >= limit) return;
        }
    };
    dfs(0);
    if (paths.empty()) {
        auto partial = split(input);
        if (!partial.empty()) paths.push_back(std::move(partial));
    }
    return paths;
}

std::vector<std::string> PinyinTable::fuzzy_syllable_variants(
    const std::string& syllable, std::uint32_t mask) {
    std::vector<std::string> out{syllable};
    if (mask == 0) return out;
    auto add_variant = [&](const std::string& value) {
        if (value.empty() || value == syllable) return;
        if (std::find(out.begin(), out.end(), value) == out.end()) {
            out.push_back(value);
        }
    };
    for (const char* rule : kFuzzyRules) {
        std::uint32_t bit = 0;
        if (std::string(rule) == "z_zh") bit = kFuzzyZZh;
        else if (std::string(rule) == "c_ch") bit = kFuzzyCCh;
        else if (std::string(rule) == "s_sh") bit = kFuzzySSh;
        else if (std::string(rule) == "n_l") bit = kFuzzyNL;
        else if (std::string(rule) == "l_r") bit = kFuzzyLR;
        else if (std::string(rule) == "f_h") bit = kFuzzyFH;
        else if (std::string(rule) == "an_ang") bit = kFuzzyAnAng;
        else if (std::string(rule) == "en_eng") bit = kFuzzyEnEng;
        else if (std::string(rule) == "in_ing") bit = kFuzzyInIng;
        else if (std::string(rule) == "wang_huang") bit = kFuzzyWangHuang;
        if ((mask & bit) == 0) continue;
        // Apply the rule to the original syllable and already produced variants.
        const std::size_t count = out.size();
        for (std::size_t i = 0; i < count && out.size() < 16; ++i) {
            const std::string changed = apply_fuzzy_rule(out[i], rule);
            if (changed != out[i]) add_variant(changed);
        }
    }
    return out;
}

std::vector<std::string> PinyinTable::fuzzy_variants(const std::string& input,
                                                     std::uint32_t mask) const {
    std::vector<std::string> results{input};
    if (mask == 0 || syllables_.empty()) return results;
    const auto paths = split_paths(input, 4);
    for (const auto& path : paths) {
        if (path.empty()) continue;
        bool has_partial = false;
        for (const auto& s : path) {
            if (!is_syllable(s)) has_partial = true;
        }
        if (has_partial) continue;
        std::vector<std::string> variants{""};
        for (const auto& syllable : path) {
            const auto options = fuzzy_syllable_variants(syllable, mask);
            std::vector<std::string> next;
            for (const auto& prefix : variants) {
                for (const auto& option : options) {
                    if (next.size() >= 16) break;
                    const std::string value = prefix + option;
                    if (is_syllable(option) || option == syllable) next.push_back(value);
                }
            }
            if (next.empty()) {
                variants.clear();
                break;
            }
            variants = std::move(next);
            if (variants.size() >= 16) break;
        }
        for (auto& variant : variants) {
            if (variant.empty()) continue;
            if (std::find(results.begin(), results.end(), variant) == results.end()) {
                results.push_back(std::move(variant));
            }
        }
    }
    return results;
}

std::vector<std::string> PinyinTable::short_keys(const std::string& input) const {
    // Tokenise into full syllables and single-letter initials, collect the
    // initials strings. Prefer longer syllables so "zgren" yields "zgr".
    std::vector<std::string> keys;
    if (input.empty()) return keys;
    std::function<void(std::size_t, std::string)> dfs =
        [&](std::size_t pos, std::string current) {
            if (keys.size() >= 24 || current.size() >= 32) return;
            if (pos == input.size()) {
                if (!current.empty() &&
                    std::find(keys.begin(), keys.end(), current) == keys.end()) {
                    keys.push_back(current);
                }
                return;
            }
            const std::size_t max_len = std::min(max_len_, input.size() - pos);
            for (std::size_t len = max_len; len >= 2; --len) {
                const std::string piece = input.substr(pos, len);
                if (syllables_.count(piece) == 0) continue;
                dfs(pos + len, current + piece[0]);
                if (keys.size() >= 24) return;
            }
            // Single-letter initial (zh/ch/sh also via two-letter initial).
            dfs(pos + 1, current + input[pos]);
        };
    dfs(0, "");
    return keys;
}

std::string PinyinTable::initials(const std::string& input) const {
    std::string out;
    for (const auto& syllable : split(input)) {
        if (!syllable.empty()) out.push_back(syllable[0]);
    }
    return out;
}

MatchQuality PinyinTable::match_typed(const std::string& typed_in,
                                      const std::string& syllables_in,
                                      const std::string& text,
                                      std::uint32_t fuzzy_mask) const {
    const std::string typed = strip_apostrophes(typed_in);
    const auto parts = split_colon(syllables_in);
    if (typed.empty() || parts.empty()) return MatchQuality::kNone;
    const bool ends_erhua = text.size() >= 3 &&
                            text.compare(text.size() - 3, 3, "儿") == 0;
    MatchQuality best = MatchQuality::kNone;
    std::function<void(std::size_t, std::size_t, bool, bool, bool, bool)> dfs =
        [&](std::size_t pos, std::size_t idx, bool used_full, bool used_abbr,
            bool used_completion, bool used_fuzzy) {
            if (idx == parts.size()) {
                if (pos == typed.size()) {
                    best = max_quality(best, combine_quality(used_full, used_abbr,
                                                             used_completion, used_fuzzy));
                }
                return;
            }
            const std::string& syllable = parts[idx];
            if (syllable.empty() || pos >= typed.size()) return;
            const bool last = idx + 1 == parts.size();
            // Full syllable, original spelling and fuzzy spellings.
            std::vector<std::string> spellings{syllable};
            if (fuzzy_mask != 0) {
                const auto fuzzy = fuzzy_syllable_variants(syllable, fuzzy_mask);
                for (const auto& f : fuzzy) {
                    if (f != syllable) spellings.push_back(f);
                }
            }
            for (const auto& spelling : spellings) {
                if (typed.size() - pos >= spelling.size() &&
                    typed.compare(pos, spelling.size(), spelling) == 0) {
                    dfs(pos + spelling.size(), idx + 1, true, used_abbr,
                        used_completion, used_fuzzy || spelling != syllable);
                }
            }
            // Erhua: trailing 儿 typed as r.
            if (last && ends_erhua && syllable == "er" && typed[pos] == 'r') {
                dfs(pos + 1, idx + 1, true, used_abbr, used_completion, used_fuzzy);
            }
            // Initial abbreviation: one letter, or zh/ch/sh.
            if (syllable.size() > 1 && typed[pos] == syllable[0]) {
                dfs(pos + 1, idx + 1, used_full, true, used_completion, used_fuzzy);
            }
            if (syllable.size() > 2 &&
                (is_starts_with(syllable, "zh") || is_starts_with(syllable, "ch") ||
                 is_starts_with(syllable, "sh"))) {
                if (typed.size() - pos >= 2 &&
                    typed.compare(pos, 2, syllable.substr(0, 2)) == 0) {
                    dfs(pos + 2, idx + 1, used_full, true, used_completion,
                        used_fuzzy);
                }
            }
            // Unfinished last syllable: the remaining keys are a prefix.
            if (last && pos < typed.size()) {
                const std::string rest = typed.substr(pos);
                if (!rest.empty()) {
                    for (const auto& spelling : spellings) {
                        if (rest.size() < spelling.size() &&
                            spelling.compare(0, rest.size(), rest) == 0) {
                            dfs(typed.size(), idx + 1, used_full, used_abbr, true,
                                used_fuzzy || spelling != syllable);
                            break;
                        }
                    }
                }
            }
        };
    dfs(0, 0, false, false, false, false);
    // A single letter typed for a longer syllable is an abbreviation/completion;
    // keep the best quality computed above.
    return best;
}

bool ShuangpinTable::load(const std::string& schema_path) {
    loaded_ = false;
    initial_by_key_.clear();
    final_by_key_.clear();
    zero_initials_.clear();
    initial_keys_.clear();
    final_key_.clear();
    aliases_by_initial_.clear();
    pair_syllables_.clear();
    single_syllables_.clear();
    pair_pinyin_ = nullptr;

    std::ifstream in(schema_path);
    if (!in) return false;
    try {
        nlohmann::json j;
        in >> j;
        const nlohmann::json* speller = nullptr;
        if (j.contains("speller")) speller = &j.at("speller");
        else if (j.contains("shuangpin")) speller = &j.at("shuangpin");
        if (!speller) return false;
        const bool new_format = !j.contains("speller");

        if (speller->contains("initials") && (*speller)["initials"].is_object()) {
            for (auto it = (*speller)["initials"].begin();
                 it != (*speller)["initials"].end(); ++it) {
                const std::string key = it.value().get<std::string>();
                if (key.size() == 1) {
                    initial_keys_[it.key()] = {key};
                    initial_by_key_[key[0]] = it.key();
                }
            }
        }
        if (new_format) {
            // New scheme.json lists only zh/ch/sh overrides; single consonant
            // initials use their own letter key.
            for (const std::string& ini : {"b", "p", "m", "f", "d", "t", "n", "l",
                                           "g", "k", "h", "j", "q", "x", "r", "z",
                                           "c", "s", "y", "w"}) {
                if (initial_keys_.find(ini) == initial_keys_.end()) {
                    initial_keys_[ini] = {ini};
                    initial_by_key_[ini[0]] = ini;
                }
            }
        }
        if (speller->contains("finals") && (*speller)["finals"].is_object()) {
            for (auto it = (*speller)["finals"].begin();
                 it != (*speller)["finals"].end(); ++it) {
                const std::string key = it.value().get<std::string>();
                if (!key.empty()) {
                    final_key_[it.key()] = key;
                    final_by_key_[key[0]] = it.key();
                }
            }
        }
        if (speller->contains("zero_initials") &&
            (*speller)["zero_initials"].is_object()) {
            for (auto it = (*speller)["zero_initials"].begin();
                 it != (*speller)["zero_initials"].end(); ++it) {
                std::vector<std::string> codes;
                const auto& value = it.value();
                if (value.is_string()) {
                    codes.push_back(value.get<std::string>());
                } else if (value.is_array()) {
                    for (const auto& item : value) {
                        if (item.is_string()) codes.push_back(item.get<std::string>());
                    }
                }
                if (!codes.empty()) zero_initials_[it.key()] = std::move(codes);
            }
        }
        if (speller->contains("final_aliases_by_initial") &&
            (*speller)["final_aliases_by_initial"].is_object()) {
            for (auto it = (*speller)["final_aliases_by_initial"].begin();
                 it != (*speller)["final_aliases_by_initial"].end(); ++it) {
                const auto& aliases = it.value();
                if (!aliases.is_object()) continue;
                for (auto alias_it = aliases.begin(); alias_it != aliases.end();
                     ++alias_it) {
                    std::vector<std::string> values;
                    if (alias_it.value().is_string()) {
                        values.push_back(alias_it.value().get<std::string>());
                    } else if (alias_it.value().is_array()) {
                        for (const auto& v : alias_it.value()) {
                            if (v.is_string()) values.push_back(v.get<std::string>());
                        }
                    }
                    if (!values.empty()) {
                        aliases_by_initial_[it.key()][alias_it.key()] = std::move(values);
                    }
                }
            }
        }
        if (speller->contains("passthrough_syllables") &&
            (*speller)["passthrough_syllables"].is_array()) {
            for (const auto& item : (*speller)["passthrough_syllables"]) {
                if (!item.is_string()) continue;
                const std::string s = item.get<std::string>();
                if (s.size() == 1) {
                    single_syllables_[s].push_back(s);
                }
            }
        }
        loaded_ = !initial_keys_.empty() && !final_key_.empty();
    } catch (const std::exception&) {
        return false;
    }
    return loaded_;
}

std::vector<std::string> ShuangpinTable::syllable_keys(
    const std::string& syllable) const {
    std::vector<std::string> keys;
    if (!loaded_ || syllable.empty()) return keys;
    // Letter unit or single-key passthrough.
    if (syllable.size() == 1 && syllable[0] >= 'a' && syllable[0] <= 'z') {
        keys.push_back(syllable);
        return keys;
    }
    const auto zero = zero_initials_.find(syllable);
    if (zero != zero_initials_.end()) {
        for (const auto& code : zero->second) {
            if (code.size() == 2) keys.push_back(code);
        }
    }
    // Initial and final.
    std::string initial;
    std::string rest;
    if (syllable.size() >= 2 && (is_starts_with(syllable, "zh") ||
                                 is_starts_with(syllable, "ch") ||
                                 is_starts_with(syllable, "sh"))) {
        initial = syllable.substr(0, 2);
        rest = syllable.substr(2);
    } else {
        initial = syllable.substr(0, 1);
        rest = syllable.substr(1);
    }
    auto initial_it = initial_keys_.find(initial);
    if (initial_it == initial_keys_.end() || rest.empty()) {
        return keys;
    }
    std::vector<std::string> final_spellings{rest};
    if (!initial.empty() && (initial == "j" || initial == "q" || initial == "x" ||
                             initial == "y") &&
        !rest.empty() && rest[0] == 'u') {
        final_spellings.push_back("v" + rest.substr(1));
        if (is_starts_with(rest, "ue")) {
            final_spellings.push_back("ve" + rest.substr(2));
        } else if (is_starts_with(rest, "un")) {
            final_spellings.push_back("vn" + rest.substr(2));
        } else if (is_starts_with(rest, "uan")) {
            final_spellings.push_back("van" + rest.substr(3));
        }
    }
    const auto alias_it = aliases_by_initial_.find(initial);
    if (alias_it != aliases_by_initial_.end()) {
        const auto base_it = alias_it->second.find(rest);
        if (base_it != alias_it->second.end()) {
            for (const auto& alias : base_it->second) {
                final_spellings.push_back(alias);
            }
        }
    }
    for (const auto& final_spelling : final_spellings) {
        const auto final_it = final_key_.find(final_spelling);
        if (final_it == final_key_.end()) continue;
        for (const auto& initial_key : initial_it->second) {
            const std::string code = initial_key + final_it->second;
            if (code.size() == 2 &&
                std::find(keys.begin(), keys.end(), code) == keys.end()) {
                keys.push_back(code);
            }
        }
    }
    return keys;
}

void ShuangpinTable::ensure_pair_map(const PinyinTable& pinyin) const {
    if (pair_pinyin_ == &pinyin && !pair_syllables_.empty()) return;
    pair_syllables_.clear();
    single_syllables_.clear();
    for (const auto& syllable : pinyin.syllables()) {
        for (const auto& code : syllable_keys(syllable)) {
            if (code.size() == 2) {
                auto& list = pair_syllables_[code];
                if (std::find(list.begin(), list.end(), syllable) == list.end()) {
                    list.push_back(syllable);
                }
            } else if (code.size() == 1) {
                auto& list = single_syllables_[code];
                if (std::find(list.begin(), list.end(), syllable) == list.end()) {
                    list.push_back(syllable);
                }
            }
        }
    }
    pair_pinyin_ = &pinyin;
}

std::string ShuangpinTable::convert(const std::string& keys) const {
    if (!loaded_) return keys;
    std::string out;
    std::size_t i = 0;
    for (; i + 1 < keys.size(); i += 2) {
        const char first = keys[i];
        const char second = keys[i + 1];
        auto initial = initial_by_key_.find(first);
        auto final = final_by_key_.find(second);
        const bool zero = initial == initial_by_key_.end();
        if (zero) {
            const std::string pair = keys.substr(i, 2);
            bool found = false;
            for (const auto& entry : zero_initials_) {
                for (const auto& code : entry.second) {
                    if (code == pair) {
                        out += entry.first;
                        found = true;
                        break;
                    }
                }
                if (found) break;
            }
            if (found) continue;
            if (final != final_by_key_.end()) {
                out += final->second;
                continue;
            }
            out += pair;
            continue;
        }
        if (final == final_by_key_.end()) {
            out += initial->second;
            continue;
        }
        out += initial->second + final->second;
    }
    if (i < keys.size()) out += keys.substr(i);
    return out;
}

std::vector<std::string> ShuangpinTable::readings_for_keys(
    const std::string& keys_in, const PinyinTable& pinyin) const {
    std::vector<std::string> results;
    if (!loaded_) return results;
    ensure_pair_map(pinyin);
    std::string keys = strip_apostrophes(keys_in);
    if (keys.empty()) return results;
    std::function<void(std::size_t, std::string)> dfs =
        [&](std::size_t pos, std::string reading) {
            if (results.size() >= 32 || reading.size() >= 64) return;
            if (pos == keys.size()) {
                if (!reading.empty() &&
                    std::find(results.begin(), results.end(), reading) == results.end()) {
                    results.push_back(reading);
                }
                return;
            }
            if (pos + 2 <= keys.size()) {
                const std::string pair = keys.substr(pos, 2);
                const auto it = pair_syllables_.find(pair);
                if (it != pair_syllables_.end()) {
                    for (const auto& syllable : it->second) {
                        dfs(pos + 2, reading + syllable);
                        if (results.size() >= 32) return;
                    }
                }
            }
            const char c = keys[pos];
            if (c >= 'a' && c <= 'z') {
                dfs(pos + 1, reading + std::string(1, c));
            }
        };
    dfs(0, "");
    return results;
}

std::vector<std::string> ShuangpinTable::short_keys_for(
    const std::string& keys_in, const PinyinTable& pinyin) const {
    std::vector<std::string> results;
    if (!loaded_) return results;
    ensure_pair_map(pinyin);
    const std::string keys = strip_apostrophes(keys_in);
    if (keys.empty()) return results;
    std::unordered_set<std::string> seen;
    seen.insert(keys);
    results.push_back(keys);
    std::function<void(std::size_t, std::string)> dfs =
        [&](std::size_t pos, std::string current) {
            if (results.size() >= 24 || current.size() >= 32) return;
            if (pos == keys.size()) {
                if (!current.empty() && seen.insert(current).second) {
                    results.push_back(current);
                }
                return;
            }
            if (pos + 2 <= keys.size()) {
                const auto it = pair_syllables_.find(keys.substr(pos, 2));
                if (it != pair_syllables_.end()) {
                    std::set<char> initials;
                    for (const auto& syllable : it->second) {
                        if (!syllable.empty()) initials.insert(syllable[0]);
                    }
                    for (char c : initials) {
                        dfs(pos + 2, current + c);
                        if (results.size() >= 24) return;
                    }
                }
            }
            dfs(pos + 1, current + keys[pos]);
        };
    dfs(0, "");
    return results;
}

MatchQuality ShuangpinTable::match(const std::string& keys_in,
                                   const std::string& syllables_in,
                                   const std::string& text) const {
    if (!loaded_) return MatchQuality::kNone;
    const std::string keys = strip_apostrophes(keys_in);
    const auto parts = split_colon(syllables_in);
    if (keys.empty() || parts.empty()) return MatchQuality::kNone;
    const bool ends_erhua = text.size() >= 3 &&
                            text.compare(text.size() - 3, 3, "儿") == 0;
    MatchQuality best = MatchQuality::kNone;
    std::unordered_map<std::string, std::vector<std::string>> cache;
    auto keys_of = [&](const std::string& syllable) -> const std::vector<std::string>& {
        auto it = cache.find(syllable);
        if (it == cache.end()) {
            it = cache.emplace(syllable, syllable_keys(syllable)).first;
        }
        return it->second;
    };
    (void)ends_erhua;
    std::function<void(std::size_t, std::size_t, bool, bool, bool)> dfs =
        [&](std::size_t pos, std::size_t idx, bool used_full, bool used_abbr,
            bool used_completion) {
            if (idx == parts.size()) {
                if (pos == keys.size()) {
                    best = max_quality(best, combine_quality(used_full, used_abbr,
                                                             used_completion, false));
                }
                return;
            }
            const std::string& syllable = parts[idx];
            if (syllable.empty() || pos >= keys.size()) return;
            const bool last = idx + 1 == parts.size();
            const auto& options = keys_of(syllable);
            for (const auto& code : options) {
                if (code.size() <= keys.size() - pos &&
                    keys.compare(pos, code.size(), code) == 0) {
                    dfs(pos + code.size(), idx + 1, true, used_abbr,
                        used_completion);
                }
            }
            // Initial abbreviation: first letter of the syllable, or its
            // scheme initial key.
            if (syllable.size() > 1 && keys[pos] == syllable[0]) {
                dfs(pos + 1, idx + 1, used_full, true, used_completion);
            }
            const auto init_it = initial_keys_.find(
                syllable.size() >= 2 && (is_starts_with(syllable, "zh") ||
                                         is_starts_with(syllable, "ch") ||
                                         is_starts_with(syllable, "sh"))
                    ? syllable.substr(0, 2)
                    : syllable.substr(0, 1));
            if (syllable.size() > 1 && init_it != initial_keys_.end()) {
                for (const auto& code : init_it->second) {
                    if (code.size() == 1 && keys[pos] == code[0]) {
                        dfs(pos + 1, idx + 1, used_full, true, used_completion);
                    }
                }
            }
            // Unfinished last syllable: remaining keys prefix a full code.
            if (last && pos < keys.size()) {
                const std::string rest = keys.substr(pos);
                for (const auto& code : options) {
                    if (rest.size() < code.size() &&
                        code.compare(0, rest.size(), rest) == 0) {
                        dfs(keys.size(), idx + 1, used_full, used_abbr, true);
                        break;
                    }
                }
            }
        };
    dfs(0, 0, false, false, false);
    return best;
}

MatchQuality ShuangpinTable::match_prefix(const std::string& keys_in,
                                          const std::string& syllables_in,
                                          const std::string& text) const {
    if (!loaded_) return MatchQuality::kNone;
    const std::string keys = strip_apostrophes(keys_in);
    const auto parts = split_colon(syllables_in);
    if (keys.empty() || parts.empty()) return MatchQuality::kNone;
    MatchQuality best = MatchQuality::kNone;
    std::unordered_map<std::string, std::vector<std::string>> cache;
    auto keys_of = [&](const std::string& syllable) -> const std::vector<std::string>& {
        auto it = cache.find(syllable);
        if (it == cache.end()) {
            it = cache.emplace(syllable, syllable_keys(syllable)).first;
        }
        return it->second;
    };
    std::function<void(std::size_t, std::size_t, bool, bool, bool)> dfs =
        [&](std::size_t pos, std::size_t idx, bool used_full, bool used_abbr,
            bool used_completion) {
            if (idx == parts.size()) {
                if (pos == keys.size()) {
                    best = max_quality(best, combine_quality(used_full, used_abbr,
                                                             used_completion, false));
                }
                return;
            }
            if (pos == keys.size()) {
                if (idx > 0) best = max_quality(best, MatchQuality::kCompletion);
                return;
            }
            const std::string& syllable = parts[idx];
            if (syllable.empty()) return;
            const bool last = idx + 1 == parts.size();
            const auto& options = keys_of(syllable);
            for (const auto& code : options) {
                if (code.size() <= keys.size() - pos &&
                    keys.compare(pos, code.size(), code) == 0) {
                    dfs(pos + code.size(), idx + 1, true, used_abbr, used_completion);
                }
            }
            if (syllable.size() > 1 && keys[pos] == syllable[0]) {
                dfs(pos + 1, idx + 1, used_full, true, used_completion);
            }
            const auto init_it = initial_keys_.find(
                syllable.size() >= 2 && (is_starts_with(syllable, "zh") ||
                                         is_starts_with(syllable, "ch") ||
                                         is_starts_with(syllable, "sh"))
                    ? syllable.substr(0, 2)
                    : syllable.substr(0, 1));
            if (syllable.size() > 1 && init_it != initial_keys_.end()) {
                for (const auto& code : init_it->second) {
                    if (code.size() == 1 && keys[pos] == code[0]) {
                        dfs(pos + 1, idx + 1, used_full, true, used_completion);
                    }
                }
            }
            if (last) {
                const std::string rest = keys.substr(pos);
                for (const auto& code : options) {
                    if (rest.size() < code.size() &&
                        code.compare(0, rest.size(), rest) == 0) {
                        dfs(keys.size(), idx + 1, used_full, used_abbr, true);
                        break;
                    }
                }
            }
        };
    dfs(0, 0, false, false, false);
    return best;
}

}  // namespace zhiyi
