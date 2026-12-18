// Copyright (c) 2026 Zhiyi IME Linux port contributors. GPL-3.0-only.
#include "engine.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <unordered_set>

namespace zhiyi {
namespace {

std::string join_path(const std::string& dir, const std::string& name) {
    if (dir.empty()) return name;
    return dir.back() == '/' ? dir + name : dir + "/" + name;
}

bool ensure_dir(const std::string& path) {
    if (path.empty()) return false;
    std::string partial;
    for (std::size_t i = 0; i <= path.size(); ++i) {
        if (i == path.size() || path[i] == '/') {
            if (!partial.empty() && ::mkdir(partial.c_str(), 0700) != 0) {
                struct stat st {};
                if (::stat(partial.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
                    return false;
                }
            }
        }
        if (i < path.size()) partial.push_back(path[i]);
    }
    return true;
}

std::string user_data_dir() {
    const char* xdg = std::getenv("XDG_DATA_HOME");
    if (xdg && *xdg) return std::string(xdg) + "/zhiyi";
    const char* home = std::getenv("HOME");
    return std::string(home ? home : ".") + "/.local/share/zhiyi";
}

std::string config_file_path() {
    const char* zhiyi_config_dir = std::getenv("ZHIYI_CONFIG_DIR");
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    std::string dir;
    if (zhiyi_config_dir && *zhiyi_config_dir) {
        dir = zhiyi_config_dir;
    } else if (xdg && *xdg) {
        dir = xdg;
    } else {
        const char* home = std::getenv("HOME");
        dir = std::string(home ? home : ".") + "/.config";
    }
    return dir + "/zhiyi/config.json";
}

std::string strip_apostrophes(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    for (char c : input) {
        if (c != '\'') out.push_back(c);
    }
    return out;
}

bool all_alpha_ascii(const std::string& text) {
    if (text.empty()) return false;
    for (char c : text) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) return false;
    }
    return true;
}

std::vector<std::string> split_tsv(const std::string& line) {
    std::vector<std::string> fields;
    std::size_t start = 0;
    while (start <= line.size()) {
        const std::size_t tab = line.find('\t', start);
        if (tab == std::string::npos) {
            fields.push_back(line.substr(start));
            break;
        }
        fields.push_back(line.substr(start, tab - start));
        start = tab + 1;
    }
    return fields;
}

std::string join_syllables(const std::vector<std::string>& path) {
    std::string out;
    for (const auto& s : path) out += s;
    return out;
}

bool complete_pinyin_path(const PinyinTable& pinyin, const std::string& typed) {
    if (typed.empty()) return false;
    const auto paths = pinyin.split_paths(typed, 2);
    for (const auto& path : paths) {
        if (path.empty()) continue;
        bool all = true;
        for (const auto& s : path) {
            if (!pinyin.is_syllable(s)) all = false;
        }
        if (all && join_syllables(path) == typed) return true;
    }
    return false;
}

std::string phrase_display(const std::string& text) {
    const std::size_t newline = text.find('\n');
    if (newline == std::string::npos) return text;
    return text.substr(0, newline) + "…";
}

const char* qwerty_neighbors(char c) {
    static const char* rows[] = {"qwertyuiop", "asdfghjkl", "zxcvbnm"};
    for (const char* row : rows) {
        for (int i = 0; row[i]; ++i) {
            if (row[i] == c) {
                static char buf[3];
                buf[0] = i > 0 ? row[i - 1] : 0;
                buf[1] = row[i + 1] ? row[i + 1] : 0;
                buf[2] = 0;
                return buf;
            }
        }
    }
    return "";
}

// Top sentences composed from the syllable paths of `variant`.
std::vector<std::pair<std::string, std::int64_t>> compose_sentences(
    const Dictionary& dict, const PinyinTable& pinyin, const std::string& variant,
    std::size_t max_results) {
    struct Item {
        std::string text;
        std::int64_t score;
    };
    std::vector<std::pair<std::string, std::int64_t>> results;
    const auto paths = pinyin.split_paths(variant, 3);
    for (const auto& path : paths) {
        const std::size_t n = path.size();
        if (n < 2) continue;
        bool valid = true;
        for (const auto& s : path) {
            if (!pinyin.is_syllable(s)) {
                valid = false;
                break;
            }
        }
        if (!valid) continue;
        // dp[i] = best items covering syllables [0, i).
        std::vector<std::vector<Item>> dp(n + 1);
        dp[0].push_back({"", 0});
        for (std::size_t i = 0; i < n; ++i) {
            if (dp[i].empty()) continue;
            std::string code;
            for (std::size_t j = i; j < n && j - i < 4; ++j) {
                code += path[j];
                if (j > i + 2) break;
                const auto hits = dict.exact(code, 4);
                for (const auto& hit : hits) {
                    if (hit.flags & kEntryLetterWord) continue;
                    const double w = std::log(static_cast<double>(hit.freq) + 1.0);
                    for (const auto& prefix : dp[i]) {
                        Item item;
                        item.text = prefix.text + hit.text;
                        // Same shape as the upstream Rime/poet sentence score:
                        // each extra word pays a large penalty, so fewer and
                        // more common words win ("在家" beats "在" + "家").
                        item.score = prefix.score + static_cast<std::int64_t>(
                            (w - 28.0) * 10000.0);
                        auto& bucket = dp[j + 1];
                        bool duplicate = false;
                        for (const auto& existing : bucket) {
                            if (existing.text == item.text) {
                                duplicate = true;
                                break;
                            }
                        }
                        if (!duplicate) bucket.push_back(std::move(item));
                    }
                }
            }
        }
        for (auto& item : dp[n]) {
            if (item.text.size() < 3) continue;  // at least two bytes... UTF-8 2 chars = 6
            if (utf8_length(item.text) < 2) continue;
            bool seen = false;
            for (const auto& pair : results) {
                if (pair.first == item.text) {
                    seen = true;
                    break;
                }
            }
            if (!seen) results.emplace_back(std::move(item.text), item.score);
        }
    }
    std::sort(results.begin(), results.end(),
              [](const auto& a, const auto& b) {
                  if (a.second != b.second) return a.second > b.second;
                  return a.first < b.first;
              });
    if (results.size() > max_results) results.resize(max_results);
    return results;
}

}  // namespace

// ---------------------------------------------------------------------------
// Loading and configuration
// ---------------------------------------------------------------------------

void Engine::load_config() {
    config_ = Config();
    config_.load(config_file_path());
    english_ = config_.default_english;
    shuangpin_ = ShuangpinTable();
    if (!config_.shuangpin.empty()) {
        std::string name = config_.shuangpin;
        if (!ends_with(name, "-shuangpin")) name += "-shuangpin";
        const std::string schema_dir = join_path(data_dir_, "schemas");
        const std::string schemas[] = {
            join_path(schema_dir, "pinyin." + name + ".schema.json"),
            join_path(schema_dir, "pinyin." + config_.shuangpin + ".schema.json"),
        };
        for (const auto& path : schemas) {
            if (shuangpin_.load(path)) break;
        }
    }
}

void Engine::load_user_dict() {
    user_freq_.clear();
    user_pref_.clear();
    user_order_.clear();
    user_words_.clear();
    english_learned_.clear();

    {
        std::ifstream in(join_path(user_dir_, "user.tsv"));
        std::string line;
        while (std::getline(in, line)) {
            const std::size_t tab = line.find('\t');
            if (tab == std::string::npos) continue;
            try {
                user_freq_[line.substr(0, tab)] = std::stoi(line.substr(tab + 1));
            } catch (const std::exception&) {
            }
        }
    }
    {
        std::ifstream in(join_path(user_dir_, "user_pref.tsv"));
        std::string line;
        while (std::getline(in, line)) {
            const auto fields = split_tsv(line);
            if (fields.size() < 3) continue;
            try {
                user_pref_[fields[0] + "\t" + fields[1]] = std::stoi(fields[2]);
            } catch (const std::exception&) {
            }
        }
    }
    {
        std::ifstream in(join_path(user_dir_, "user_order.tsv"));
        std::string line;
        while (std::getline(in, line)) {
            const auto fields = split_tsv(line);
            if (fields.size() < 2) continue;
            std::vector<std::string> order(fields.begin() + 1, fields.end());
            user_order_[fields[0]] = std::move(order);
        }
    }
    {
        std::ifstream in(join_path(user_dir_, "user_words.tsv"));
        std::string line;
        while (std::getline(in, line)) {
            const auto fields = split_tsv(line);
            if (fields.size() < 2 || fields[0].empty() || fields[1].empty()) continue;
            int freq = 50000;
            if (fields.size() >= 3) {
                try {
                    freq = std::stoi(fields[2]);
                } catch (const std::exception&) {
                }
            }
            user_words_[fields[0]] = {fields[1], freq};
        }
    }
    {
        std::ifstream in(join_path(user_dir_, "english_user.tsv"));
        std::string line;
        while (std::getline(in, line)) {
            const auto fields = split_tsv(line);
            if (fields.size() < 2) continue;
            try {
                const int count = std::stoi(fields[1]);
                const std::string display = fields[0];
                english_learned_[to_lower_ascii(display)]
                    .emplace_back(display, count);
            } catch (const std::exception&) {
            }
        }
    }
}

void Engine::save_user_dict() const {
    if (user_dir_.empty()) return;
    ensure_dir(user_dir_);
    {
        std::ofstream out(join_path(user_dir_, "user.tsv"), std::ios::trunc);
        if (out) {
            for (const auto& item : user_freq_) {
                if (item.second > 0 && item.first.find('\n') == std::string::npos &&
                    item.first.find('\t') == std::string::npos) {
                    out << item.first << '\t' << item.second << '\n';
                }
            }
        }
    }
    {
        std::ofstream out(join_path(user_dir_, "user_pref.tsv"), std::ios::trunc);
        if (out) {
            for (const auto& item : user_pref_) {
                if (item.second > 0 && item.first.find('\n') == std::string::npos) {
                    out << item.first << '\t' << item.second << '\n';
                }
            }
        }
    }
    {
        std::ofstream out(join_path(user_dir_, "user_order.tsv"), std::ios::trunc);
        if (out) {
            for (const auto& item : user_order_) {
                if (item.second.empty()) continue;
                out << item.first;
                for (const auto& text : item.second) {
                    if (text.find('\t') == std::string::npos &&
                        text.find('\n') == std::string::npos) {
                        out << '\t' << text;
                    }
                }
                out << '\n';
            }
        }
    }
    {
        std::ofstream out(join_path(user_dir_, "user_words.tsv"), std::ios::trunc);
        if (out) {
            for (const auto& item : user_words_) {
                if (item.first.find('\t') != std::string::npos ||
                    item.first.find('\n') != std::string::npos) {
                    continue;
                }
                out << item.first << '\t' << item.second.first << '\t'
                    << item.second.second << '\n';
            }
        }
    }
    {
        std::ofstream out(join_path(user_dir_, "english_user.tsv"), std::ios::trunc);
        if (out) {
            for (const auto& group : english_learned_) {
                for (const auto& item : group.second) {
                    if (item.first.find('\t') == std::string::npos &&
                        item.first.find('\n') == std::string::npos) {
                        out << item.first << '\t' << item.second << '\n';
                    }
                }
            }
        }
    }
}

void Engine::save() { save_user_dict(); }

void Engine::load_english_words() {
    english_words_.clear();
    english_prefix_.clear();
    std::ifstream in(join_path(data_dir_, "english.words.tsv"));
    if (!in) return;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        const auto fields = split_tsv(line);
        if (fields.size() < 2) continue;
        std::string word = to_lower_ascii(fields[0]);
        if (word.empty() || !all_alpha_ascii(word)) continue;
        EnglishEntry entry;
        entry.display = fields[1].empty() ? fields[0] : fields[1];
        if (fields.size() >= 3) {
            try {
                entry.score = std::stoi(fields[2]);
            } catch (const std::exception&) {
                entry.score = 0;
            }
        }
        auto it = english_words_.find(word);
        if (it == english_words_.end() || entry.score > it->second.score) {
            english_words_[word] = std::move(entry);
        }
    }
}

bool Engine::initialize(const std::string& data_dir, const std::string& user_dir) {
    data_dir_ = data_dir;
    user_dir_ = user_dir.empty() ? user_data_dir() : user_dir;
    ensure_dir(user_dir_);
    load_config();
    load_user_dict();
    load_english_words();
    pinyin_.load(join_path(data_dir_, "zhiyi.syllables"));
    if (!dict_.open(join_path(data_dir_, "zhiyi.dict.bin"))) return false;
    dict_.open_short(join_path(data_dir_, "zhiyi.short.bin"));
    punctuation_loaded_ = punctuation_.load(join_path(data_dir_, "punctuation.json"),
                                            join_path(user_dir_, "punctuation.json"));
    phrases_.load(user_dir_);
    symbols_.load(join_path(data_dir_, "symbols.json"));
    u_table_.load(join_path(data_dir_, "uv_chars.tsv"));
    glossary_.load(data_dir_, config_.learning_chinese_target,
                   config_.learning_english_target);
    next_words_.load(data_dir_);
    reset_composition();
    last_edge_ = {};
    has_last_edge_ = false;
    return true;
}

void Engine::reload_data() {
    const std::string data = data_dir_;
    const std::string user = user_dir_;
    initialize(data, user);
}

void Engine::reload_config() {
    load_config();
    glossary_.load(data_dir_, config_.learning_chinese_target,
                   config_.learning_english_target);
    next_words_.load(data_dir_);
    if (!raw_input_.empty()) {
        refresh_candidates();
    }
    if (english_ && !raw_input_.empty()) {
        refresh_candidates();
    }
}

// ---------------------------------------------------------------------------
// State helpers
// ---------------------------------------------------------------------------

std::string Engine::preedit() const {
    if (mode_ == Mode::kIdle && literal_after_.empty()) return {};
    return raw_input_ + literal_after_;
}

std::vector<Candidate> Engine::visible_candidates() const {
    std::vector<Candidate> result;
    const std::size_t begin = static_cast<std::size_t>(page_) * config_.page_size;
    if (begin >= candidates_.size()) return result;
    const std::size_t end = std::min(candidates_.size(), begin + config_.page_size);
    result.assign(candidates_.begin() + begin, candidates_.begin() + end);
    return result;
}

int Engine::page_count() const {
    if (candidates_.empty()) return 0;
    return static_cast<int>((candidates_.size() + config_.page_size - 1) /
                            config_.page_size);
}

void Engine::clear_next_words() {
    if (!next_words_active_) {
        next_highlight_ = -1;
        next_word_list_.clear();
        return;
    }
    next_words_active_ = false;
    next_highlight_ = -1;
    next_word_list_.clear();
    candidates_.clear();
    page_ = 0;
}

void Engine::reset_composition() {
    clear_next_words();
    raw_input_.clear();
    literal_after_.clear();
    english_buffer_.clear();
    candidates_.clear();
    page_ = 0;
    mode_ = Mode::kIdle;
    uv_entered_ = false;
    suppress_next_backspace_ = false;
}

void Engine::reset() {
    reset_composition();
    last_learn_.valid = false;
    last_edge_ = {};
    has_last_edge_ = false;
}

// ---------------------------------------------------------------------------
// Candidate helpers
// ---------------------------------------------------------------------------

MatchQuality Engine::match_reading(const std::string& typed,
                                   const DictCandidate& entry) const {
    if (shuangpin_.valid() && mode_ == Mode::kPinyin) {
        return shuangpin_.match(typed, entry.syllables, entry.text);
    }
    return pinyin_.match_typed(typed, entry.syllables, entry.text, config_.fuzzy);
}

void Engine::push_candidate(Candidate candidate) {
    candidates_.push_back(std::move(candidate));
}

void Engine::push_dict_candidate(const DictCandidate& entry, int kind,
                                 MatchQuality quality, std::size_t consumed_keys,
                                 bool fuzzy_hit, bool english_word) {
    if (entry.text.empty()) return;
    int tier = 50;
    switch (quality) {
        case MatchQuality::kExact:
            tier = fuzzy_hit ? 95 : 100;
            break;
        case MatchQuality::kFuzzy:
            tier = 94;
            break;
        case MatchQuality::kMixed:
            tier = 70;
            break;
        case MatchQuality::kAbbrev:
            tier = 60;
            break;
        case MatchQuality::kCompletion:
            tier = 48;
            break;
        default:
            return;
    }
    if (kind == kLetterWord) tier = 112;
    if (kind == kSingle) tier = 35;

    const std::string pref_key = to_lower_ascii(strip_apostrophes(raw_input_)) +
                                 "\t" + entry.text;
    std::int64_t boost = 0;
    if (config_.user_learning) {
        auto it = user_freq_.find(entry.text);
        if (it != user_freq_.end()) boost += static_cast<std::int64_t>(it->second) * 2000000LL;
        auto pref = user_pref_.find(pref_key);
        if (pref != user_pref_.end()) boost += static_cast<std::int64_t>(pref->second) * 5000000LL;
    }
    Candidate c;
    c.text = entry.text;
    c.kind = kind;
    c.consumed = to_lower_ascii(strip_apostrophes(raw_input_)).size();
    c.consumed_keys = consumed_keys;
    c.score = static_cast<std::int64_t>(tier) * 1000000000LL + entry.freq + boost;
    c.raw_freq = entry.freq;
    c.english_word = english_word;
    if (entry.flags & kEntryLetterWord) {
        c.kind = kLetterWord;
        c.score = 112LL * 1000000000LL + entry.freq + boost;
    }
    push_candidate(std::move(c));
}

bool Engine::is_letter_word_exact(const std::string& typed) const {
    if (typed.empty()) return false;
    const auto hits = dict_.exact(typed, 4);
    for (const auto& entry : hits) {
        if ((entry.flags & kEntryLetterWord) && entry.code == typed) return true;
    }
    return false;
}

void Engine::maybe_add_english_exact(const std::string& typed) {
    if (typed.size() < 2 || !all_alpha_ascii(typed)) return;
    const std::string lower = to_lower_ascii(typed);
    auto it = english_words_.find(lower);
    if (it == english_words_.end()) return;
    int boost = 0;
    auto learned = english_learned_.find(lower);
    if (learned != english_learned_.end()) {
        for (const auto& item : learned->second) boost += item.second * 100000;
    }
    Candidate c;
    c.text = it->second.display;
    c.kind = kEnglish;
    c.english_word = true;
    c.consumed = lower.size();
    c.consumed_keys = raw_input_.size();
    c.score = 78LL * 1000000000LL + it->second.score + boost;
    c.raw_freq = it->second.score;
    push_candidate(std::move(c));
}

// ---------------------------------------------------------------------------
// Normal pinyin candidates
// ---------------------------------------------------------------------------

void Engine::build_normal_candidates() {
    const std::string typed = to_lower_ascii(strip_apostrophes(raw_input_));
    if (typed.empty()) return;
    const bool shuangpin = shuangpin_.valid();
    const std::size_t consumed_keys = raw_input_.size();

    // Letter words: only when the whole spelling is typed.
    if (!shuangpin) {
        const auto letter_hits = dict_.exact(typed, 4);
        for (const auto& entry : letter_hits) {
            if (!(entry.flags & kEntryLetterWord)) continue;
            Candidate c;
            c.text = entry.text;
            c.kind = kLetterWord;
            c.consumed = typed.size();
            c.consumed_keys = consumed_keys;
            c.raw_freq = entry.freq;
            std::int64_t boost = 0;
            if (config_.user_learning) {
                auto it = user_freq_.find(entry.text);
                if (it != user_freq_.end()) {
                    boost += static_cast<std::int64_t>(it->second) * 2000000LL;
                }
            }
            c.score = 115LL * 1000000000LL + entry.freq + boost;
            push_candidate(std::move(c));
        }
    }

    if (shuangpin) {
        // All full-pinyin readings the keys can spell.
        const auto readings = shuangpin_.readings_for_keys(raw_input_, pinyin_);
        for (const auto& reading : readings) {
            for (const auto& entry : dict_.exact(reading, 16)) {
                if (entry.flags & kEntryLetterWord) {
                    // Letter words must be typed in full; accept only when
                    // the shuangpin keys spell every reading exactly.
                    MatchQuality q = shuangpin_.match(raw_input_, entry.syllables,
                                                      entry.text);
                    if (q == MatchQuality::kExact) {
                        Candidate c;
                        c.text = entry.text;
                        c.kind = kLetterWord;
                        c.consumed = reading.size();
                        c.consumed_keys = consumed_keys;
                        c.raw_freq = entry.freq;
                        c.score = 112LL * 1000000000LL + entry.freq;
                        push_candidate(std::move(c));
                    }
                    continue;
                }
                MatchQuality q = shuangpin_.match(raw_input_, entry.syllables, entry.text);
                if (q == MatchQuality::kNone) continue;
                const int kind = (q == MatchQuality::kExact || q == MatchQuality::kFuzzy)
                                     ? kExact
                                     : (q == MatchQuality::kAbbrev ? kInitials : kPrefix);
                push_dict_candidate(entry, kind, q, consumed_keys, false);
            }
            for (const auto& entry : dict_.prefix(reading, 16)) {
                if (entry.flags & kEntryLetterWord) continue;
                MatchQuality q = shuangpin_.match_prefix(raw_input_, entry.syllables,
                                                         entry.text);
                if (q == MatchQuality::kNone) continue;
                if (q > MatchQuality::kCompletion) q = MatchQuality::kCompletion;
                push_dict_candidate(entry, kPrefix, q, consumed_keys, false);
            }
        }
        // Mixed initials / abbreviation keys for shuangpin.
        if (config_.enable_initials && dict_.has_short()) {
            const auto keys = shuangpin_.short_keys_for(raw_input_, pinyin_);
            for (const auto& key : keys) {
                for (const auto& entry : dict_.short_lookup(key, 12)) {
                    if (entry.flags & kEntryLetterWord) continue;
                    MatchQuality q = shuangpin_.match_prefix(raw_input_, entry.syllables,
                                                             entry.text);
                    if (q == MatchQuality::kNone) continue;
                    const int kind = (q == MatchQuality::kExact || q == MatchQuality::kFuzzy)
                                         ? kExact
                                         : (q == MatchQuality::kAbbrev ? kInitials
                                                                       : kPrefix);
                    push_dict_candidate(entry, kind, q, consumed_keys, false);
                }
            }
        }
    } else {
        // Full pinyin.
        const auto variants = pinyin_.fuzzy_variants(typed, config_.fuzzy);
        for (const auto& variant : variants) {
            const bool fuzzy_variant = variant != typed;
            for (const auto& entry : dict_.exact(variant, 24)) {
                if (entry.flags & kEntryLetterWord) continue;
                MatchQuality q = pinyin_.match_typed(typed, entry.syllables, entry.text,
                                                     config_.fuzzy);
                if (q == MatchQuality::kNone) continue;
                const bool fuzzy_hit = fuzzy_variant || q == MatchQuality::kFuzzy;
                push_dict_candidate(entry,
                                    q == MatchQuality::kExact ||
                                            q == MatchQuality::kFuzzy
                                        ? kExact
                                        : kExact,
                                    q, consumed_keys, fuzzy_hit);
            }
            // Prefix completions for an unfinished spelling.
            if (candidates_.size() < 400) {
                for (const auto& entry : dict_.prefix(variant, 16)) {
                    if (entry.flags & kEntryLetterWord) continue;
                    MatchQuality q = pinyin_.match_typed(typed, entry.syllables,
                                                         entry.text, config_.fuzzy);
                    if (q == MatchQuality::kNone) {
                        if (variant != typed) continue;
                        if (!starts_with(entry.code, typed)) continue;
                        q = MatchQuality::kCompletion;
                    }
                    if (q == MatchQuality::kExact || q == MatchQuality::kFuzzy) {
                        // Already emitted by exact lookup; skip duplicate path.
                        continue;
                    }
                    push_dict_candidate(entry, kPrefix, q, consumed_keys,
                                        variant != typed);
                }
            }
        }
        // Short index: initials / mixed / prefix keys.
        if (config_.enable_initials && dict_.has_short()) {
            std::vector<std::string> keys = pinyin_.short_keys(typed);
            if (std::find(keys.begin(), keys.end(), typed) == keys.end()) {
                keys.push_back(typed);
            }
            std::size_t key_count = 0;
            for (const auto& key : keys) {
                if (key.empty() || key_count++ > 20) break;
                const auto hits = dict_.short_lookup(key, 14);
                for (const auto& entry : hits) {
                    if (entry.flags & kEntryLetterWord) continue;
                    MatchQuality q = pinyin_.match_typed(typed, entry.syllables,
                                                         entry.text, config_.fuzzy);
                    if (q == MatchQuality::kNone) {
                        // Allow a short key prefix to complete later syllables.
                        const auto parts = split_tsv(entry.syllables);
                        (void)parts;
                        // Try prefix matching helper: typed is a prefix of the
                        // entry's initials/full spelling.
                        if (!starts_with(entry.code, typed)) continue;
                        q = MatchQuality::kCompletion;
                    }
                    const int kind = (q == MatchQuality::kExact || q == MatchQuality::kFuzzy)
                                         ? kExact
                                         : (q == MatchQuality::kAbbrev ? kInitials
                                                                       : kPrefix);
                    push_dict_candidate(entry, kind, q, consumed_keys, false);
                }
            }
        }
        // Sentences from complete syllable segmentations.
        if (config_.enable_sentence) {
            auto sentences = compose_sentences(dict_, pinyin_, typed, 20);
            for (std::size_t i = 0; i < sentences.size(); ++i) {
                Candidate c;
                c.text = sentences[i].first;
                c.kind = kSentence;
                c.consumed = typed.size();
                c.consumed_keys = consumed_keys;
                const int tier = i < 3 ? 90 : 42;
                c.score = static_cast<std::int64_t>(tier) * 1000000000LL +
                          sentences[i].second * 1000LL;
                push_candidate(std::move(c));
            }
        }
        // Partial single characters for the first syllable.
        if (!pinyin_.empty()) {
            const auto paths = pinyin_.split_paths(typed, 1);
            if (!paths.empty() && !paths[0].empty()) {
                const std::string& first = paths[0].front();
                if (pinyin_.is_syllable(first) && first.size() < typed.size()) {
                    std::size_t consumed = first.size();
                    // Include a following apostrophe if the raw input has one.
                    if (consumed < raw_input_.size() && raw_input_[consumed] == '\'') {
                        ++consumed;
                    }
                    for (const auto& entry : dict_.exact(first, 9)) {
                        if (entry.flags & kEntryLetterWord) continue;
                        Candidate c;
                        c.text = entry.text;
                        c.kind = kSingle;
                        c.consumed = first.size();
                        c.consumed_keys = consumed;
                        c.raw_freq = entry.freq;
                        c.score = 35LL * 1000000000LL + entry.freq;
                        push_candidate(std::move(c));
                    }
                }
            }
        }
    }

    // English word typed in Chinese mode appears as a candidate too.
    maybe_add_english_exact(typed);

    // User dictionary words.
    if (config_.user_dict_enable) {
        for (const auto& item : user_words_) {
            const std::string& text = item.first;
            const std::string& code = item.second.first;
            std::string typed_for_code = typed;
            bool match = false;
            if (!shuangpin) {
                if (code == typed_for_code) match = true;
                else {
                    MatchQuality q = pinyin_.match_typed(typed_for_code, code, text, 0);
                    match = q == MatchQuality::kExact || q == MatchQuality::kAbbrev ||
                            q == MatchQuality::kMixed;
                }
            } else {
                MatchQuality q = shuangpin_.match(raw_input_, code, text);
                match = q != MatchQuality::kNone && q != MatchQuality::kCompletion;
            }
            if (!match) continue;
            Candidate c;
            c.text = text;
            c.kind = kExact;
            c.consumed = typed.size();
            c.consumed_keys = consumed_keys;
            c.raw_freq = item.second.second;
            c.score = 108LL * 1000000000LL + item.second.second;
            push_candidate(std::move(c));
        }
    }

    // Sort and deduplicate by text.
    std::stable_sort(candidates_.begin(), candidates_.end(),
                     [](const Candidate& a, const Candidate& b) {
                         if (a.score != b.score) return a.score > b.score;
                         return a.text < b.text;
                     });
    std::unordered_set<std::string> seen;
    std::vector<Candidate> unique;
    unique.reserve(candidates_.size());
    for (auto& c : candidates_) {
        if (c.text.empty()) continue;
        if (!seen.insert(c.text).second) continue;
        unique.push_back(std::move(c));
    }
    candidates_ = std::move(unique);

    // Manual candidate order for this input.
    auto order_it = user_order_.find(typed);
    if (order_it != user_order_.end() && !order_it->second.empty()) {
        std::vector<Candidate> reordered;
        std::unordered_set<std::string> used;
        for (const auto& wanted : order_it->second) {
            for (auto& c : candidates_) {
                if (c.text == wanted && used.insert(c.text).second) {
                    reordered.push_back(std::move(c));
                    break;
                }
            }
        }
        for (auto& c : candidates_) {
            if (used.insert(c.text).second) reordered.push_back(std::move(c));
        }
        candidates_ = std::move(reordered);
    }

    if (!shuangpin) apply_typo_correction(typed);
    apply_phrases_and_builtin(typed);
    apply_symbol_followers();
    apply_translations();
}

// ---------------------------------------------------------------------------
// Typo correction
// ---------------------------------------------------------------------------

void Engine::apply_typo_correction(const std::string& typed) {
    // Docs: typo correction only for full pinyin of at least 4 letters.
    if (!config_.typo_correction || typed.size() < 4 || typed.size() > 64) return;
    if (!all_alpha_ascii(typed)) return;
    const bool valid_pinyin = complete_pinyin_path(pinyin_, typed);
    const bool has_original = !candidates_.empty();
    const bool has_exact_word = std::any_of(
        candidates_.begin(), candidates_.end(), [](const Candidate& c) {
            return c.kind == kExact || c.kind == kLetterWord;
        });
    const bool need_more = !valid_pinyin || !has_original || !has_exact_word;

    struct TypoHit {
        std::string text;
        std::string corrected;
        std::int64_t freq;
        int cost;
    };
    std::unordered_map<std::string, TypoHit> hits;
    auto try_correction = [&](const std::string& corrected, int cost) {
        if (corrected.empty() || corrected == typed || corrected.size() > 64) return;
        if (!complete_pinyin_path(pinyin_, corrected)) return;
        const auto entries = dict_.exact(corrected, 4);
        for (const auto& entry : entries) {
            if (entry.text.empty()) continue;
            auto it = hits.find(entry.text);
            if (it == hits.end() || cost < it->second.cost ||
                (cost == it->second.cost && entry.freq > it->second.freq)) {
                hits[entry.text] = TypoHit{entry.text, corrected, entry.freq, cost};
            }
        }
    };

    // Adjacent keyboard keys on the same QWERTY row.
    for (std::size_t i = 0; i < typed.size(); ++i) {
        const char* neighbors = qwerty_neighbors(typed[i]);
        for (int k = 0; neighbors[k]; ++k) {
            std::string corrected = typed;
            corrected[i] = neighbors[k];
            try_correction(corrected, 1);
        }
    }
    // Swapped adjacent letters.
    for (std::size_t i = 0; i + 1 < typed.size(); ++i) {
        if (typed[i] == typed[i + 1]) continue;
        std::string corrected = typed;
        std::swap(corrected[i], corrected[i + 1]);
        try_correction(corrected, 1);
    }
    if (need_more) {
        // Extra letter.
        for (std::size_t i = 0; i < typed.size(); ++i) {
            std::string corrected = typed.substr(0, i) + typed.substr(i + 1);
            try_correction(corrected, 1);
        }
        // Missing letter.
        for (std::size_t i = 0; i <= typed.size(); ++i) {
            for (char c = 'a'; c <= 'z'; ++c) {
                std::string corrected = typed.substr(0, i) + c + typed.substr(i);
                try_correction(corrected, 1);
            }
        }
    }
    if (hits.empty()) return;
    std::vector<TypoHit> ordered;
    ordered.reserve(hits.size());
    for (auto& item : hits) ordered.push_back(std::move(item.second));
    std::sort(ordered.begin(), ordered.end(), [](const TypoHit& a, const TypoHit& b) {
        if (a.cost != b.cost) return a.cost < b.cost;
        return a.freq > b.freq;
    });
    auto make_candidate = [&](const TypoHit& hit) {
        Candidate c;
        c.text = hit.text;
        c.kind = kTypo;
        c.corrected_code = hit.corrected;
        c.consumed = hit.corrected.size();
        c.consumed_keys = raw_input_.size();
        c.raw_freq = hit.freq;
        c.score = 120LL * 1000000000LL + hit.freq;
        return c;
    };

    if (!valid_pinyin || !has_original) {
        std::vector<Candidate> typos;
        for (std::size_t i = 0; i < ordered.size() && i < 3; ++i) {
            Candidate c = make_candidate(ordered[i]);
            bool duplicate = false;
            for (const auto& existing : candidates_) {
                if (existing.text == c.text) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate) typos.push_back(std::move(c));
        }
        if (typos.empty()) return;
        candidates_.insert(candidates_.begin(), typos.begin(), typos.end());
        return;
    }
    // Valid input: only when one-key correction is clearly much more common
    // does it get the second slot (never the first).
    if (!has_exact_word || candidates_.front().text != ordered.front().text) {
        const std::int64_t original_top = candidates_.front().raw_freq;
        const std::int64_t corrected_top = ordered.front().freq;
        if (corrected_top > original_top * 4 || !has_exact_word) {
            Candidate c = make_candidate(ordered.front());
            bool duplicate = false;
            for (const auto& existing : candidates_) {
                if (existing.text == c.text) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate) {
                const std::size_t slot = candidates_.empty() ? 0 : 1;
                if (slot <= candidates_.size()) {
                    candidates_.insert(candidates_.begin() + slot, std::move(c));
                }
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Phrases and built-in date/time/week
// ---------------------------------------------------------------------------

void Engine::apply_phrases_and_builtin(const std::string& typed) {
    const std::string code = to_lower_ascii(typed);
    const std::time_t now = std::time(nullptr);
    bool had_user_phrase = false;
    if (config_.phrase_enable) {
        phrases_.refresh_if_changed();
        const auto entries = phrases_.lookup(code);
        if (!entries.empty()) had_user_phrase = true;
        for (const auto& entry : entries) {
            Candidate c;
            c.text = CustomPhrases::expand_variables(entry.text, now);
            c.display = phrase_display(c.text);
            c.kind = kPhrase;
            c.no_learn = true;
            c.consumed = typed.size();
            c.consumed_keys = raw_input_.size();
            std::size_t slot = entry.position > 0
                                   ? static_cast<std::size_t>(entry.position - 1)
                                   : 0;
            if (slot > candidates_.size()) slot = candidates_.size();
            while (slot < candidates_.size() &&
                   candidates_[slot].kind == kPhrase) {
                ++slot;
            }
            candidates_.insert(candidates_.begin() + static_cast<std::ptrdiff_t>(slot),
                               std::move(c));
        }
    }
    if (!config_.phrase_builtin_time || had_user_phrase) return;
    struct Builtin {
        const char* syllables;
        const char* word;
        const char* kind;
    };
    const Builtin targets[] = {
        {"ri:qi", "日期", "date"},
        {"shi:jian", "时间", "time"},
        {"xing:qi", "星期", "week"},
    };
    for (const auto& target : targets) {
        // Both full pinyin and shuangpin trigger by the same letters (docs:
        // 双拼 sj also shows date/time after its own candidate).
        const MatchQuality q = pinyin_.match_typed(typed, target.syllables, target.word, 0);
        if (q == MatchQuality::kNone) continue;
        std::vector<std::string> values;
        if (std::string(target.kind) == "date") values = CustomPhrases::builtin_date(now);
        else if (std::string(target.kind) == "time") values = CustomPhrases::builtin_time(now);
        else values = CustomPhrases::builtin_week(now);
        std::size_t slot = candidates_.empty() ? 0 : 1;
        for (const auto& value : values) {
            Candidate c;
            c.text = value;
            c.kind = kBuiltin;
            c.no_learn = true;
            c.consumed = typed.size();
            c.consumed_keys = raw_input_.size();
            if (slot > candidates_.size()) slot = candidates_.size();
            candidates_.insert(candidates_.begin() + static_cast<std::ptrdiff_t>(slot++),
                               std::move(c));
        }
        break;  // only one built-in group matches a given spelling
    }
    (void)qwerty_neighbors;
}

// ---------------------------------------------------------------------------
// Symbols / emoji
// ---------------------------------------------------------------------------

void Engine::apply_symbol_followers() {
    if (!config_.emoji_candidates || !config_.symbol_follow || !symbols_.loaded()) return;
    const std::size_t max_per_page =
        std::max<std::size_t>(1, static_cast<std::size_t>(config_.page_size) / 2);
    std::vector<Candidate> base = candidates_;
    std::vector<Candidate> out;
    std::vector<Candidate> overflow;
    std::unordered_set<std::string> emitted;
    std::unordered_map<std::size_t, std::size_t> page_followers;
    for (const auto& c : base) {
        emitted.insert(c.text);
        out.push_back(c);
        if (c.kind == kSymbol || c.kind == kPhrase || c.kind == kBuiltin ||
            c.kind == kCategory || c.kind == kUv || c.kind == kNextWord ||
            c.kind == kEnglish) {
            continue;
        }
        const auto followers = symbols_.followers(c.text, true);
        for (const auto& follower : followers) {
            if (emitted.count(follower)) continue;
            Candidate f = c;
            f.text = follower;
            f.display.clear();
            f.comment.clear();
            f.translation.clear();
            f.kind = kSymbol;
            f.no_learn = true;
            f.raw_freq = 0;
            f.score = 0;
            f.english_word = false;
            const std::size_t page = out.size() /
                                     static_cast<std::size_t>(config_.page_size);
            if (page_followers[page] < max_per_page) {
                emitted.insert(follower);
                page_followers[page]++;
                out.push_back(std::move(f));
            } else {
                overflow.push_back(std::move(f));
            }
        }
    }
    for (auto& f : overflow) {
        if (out.size() >= 300) break;
        if (emitted.count(f.text)) continue;
        emitted.insert(f.text);
        out.push_back(std::move(f));
    }
    candidates_ = std::move(out);
}

// ---------------------------------------------------------------------------
// Learning mode translations
// ---------------------------------------------------------------------------

void Engine::apply_translations() {
    if (!glossary_.has_chinese() && !glossary_.has_english()) return;
    for (auto& c : candidates_) {
        if (c.kind == kSymbol || c.kind == kUv || c.kind == kCategory ||
            c.kind == kNextWord || c.kind == kPhrase || c.kind == kBuiltin) {
            continue;
        }
        std::string trans;
        if (c.kind == kEnglish) {
            if (glossary_.has_english()) trans = glossary_.lookup_english(c.text);
        } else {
            if (glossary_.has_chinese()) trans = glossary_.lookup_chinese(c.text);
        }
        if (!trans.empty()) {
            c.translation = trans;
            if (c.comment.empty()) c.comment = trans;
        }
    }
}

// ---------------------------------------------------------------------------
// Symbol mode
// ---------------------------------------------------------------------------

void Engine::build_symbol_candidates() {
    std::string code;
    if (starts_with(raw_input_, "/")) code = raw_input_.substr(1);
    else if (starts_with(raw_input_, "uu")) code = raw_input_.substr(2);
    else code = raw_input_;
    code = to_lower_ascii(code);
    const std::string prefix = starts_with(raw_input_, "/") ? "/" : "uu";
    if (!symbols_.loaded()) return;
    if (code.empty()) {
        for (const auto& category : symbols_.categories()) {
            Candidate c;
            c.text = category.name;
            c.display = category.name;
            c.comment = "/" + category.code;
            c.code = category.code;
            c.kind = kCategory;
            c.no_learn = true;
            c.consumed = code.size();
            c.consumed_keys = raw_input_.size();
            c.score = 1000000 - static_cast<std::int64_t>(symbols_.categories().size());
            push_candidate(std::move(c));
        }
        return;
    }
    if (const SymbolCategory* category = symbols_.find_category(code)) {
        std::size_t index = 0;
        for (const auto& item : category->candidates) {
            Candidate c;
            c.text = item;
            c.kind = kSymbol;
            c.no_learn = true;
            c.consumed = code.size();
            c.consumed_keys = raw_input_.size();
            c.comment = category->name;
            c.score = 1000000 - static_cast<std::int64_t>(index++);
            push_candidate(std::move(c));
        }
        return;
    }
    // Category prefix: show matching categories.
    const auto matches = symbols_.categories_for(code);
    std::size_t index = 0;
    for (const auto* category : matches) {
        Candidate c;
        c.text = category->name;
        c.display = category->name;
        c.comment = "/" + category->code;
        c.code = category->code;
        c.kind = kCategory;
        c.no_learn = true;
        c.consumed = code.size();
        c.consumed_keys = raw_input_.size();
        c.score = 1000000 - static_cast<std::int64_t>(index++);
        push_candidate(std::move(c));
    }
    (void)prefix;
}

// ---------------------------------------------------------------------------
// U / V mode
// ---------------------------------------------------------------------------

void Engine::build_u_candidates() {
    const std::string code = raw_input_.size() > 1 ? raw_input_.substr(1) : raw_input_;
    const std::size_t consumed_keys = raw_input_.size();
    if (code.empty()) {
        Candidate c;
        c.text = "u";
        c.comment = "按笔画或部件查字（h 横 s 竖 p 撇 n 捺 z 折，如 uspnp）";
        c.kind = kUv;
        c.no_learn = true;
        c.consumed_keys = consumed_keys;
        c.score = 1000;
        push_candidate(std::move(c));
        return;
    }
    // Letter word (U盘 ...) typed in full comes first.
    const auto letter_hits = dict_.exact(raw_input_, 4);
    for (const auto& entry : letter_hits) {
        if (!(entry.flags & kEntryLetterWord)) continue;
        Candidate c;
        c.text = entry.text;
        c.kind = kLetterWord;
        c.consumed = raw_input_.size();
        c.consumed_keys = consumed_keys;
        c.raw_freq = entry.freq;
        c.score = 2000000000LL + entry.freq;
        push_candidate(std::move(c));
    }
    maybe_add_english_exact(raw_input_);
    const std::string lower = to_lower_ascii(raw_input_);
    auto eng = english_words_.find(lower);
    if (eng != english_words_.end()) {
        Candidate c;
        c.text = eng->second.display;
        c.kind = kEnglish;
        c.english_word = true;
        c.consumed = raw_input_.size();
        c.consumed_keys = consumed_keys;
        c.score = 1500000000LL + eng->second.score;
        push_candidate(std::move(c));
    }
    // Keep only letter/English candidates ahead; remove duplicate English from
    // maybe_add_english_exact if it produced one.
    std::vector<Candidate> prefix_candidates;
    for (const auto& c : candidates_) {
        if (c.kind == kLetterWord || c.kind == kEnglish) prefix_candidates.push_back(c);
    }
    candidates_.clear();
    for (auto& c : prefix_candidates) push_candidate(std::move(c));

    if (!u_table_.empty()) {
        const auto results = u_mode_candidates(u_table_, code, 40);
        std::int64_t score = 1000000000LL;
        for (const auto& item : results) {
            Candidate c;
            c.text = item.text;
            c.comment = item.comment;
            c.kind = kUv;
            c.no_learn = true;
            c.consumed = code.size();
            c.consumed_keys = consumed_keys;
            c.score = score--;
            push_candidate(std::move(c));
        }
    }
    std::stable_sort(candidates_.begin(), candidates_.end(),
                     [](const Candidate& a, const Candidate& b) {
                         return a.score > b.score;
                     });
    // U mode readings comment stays; do not replace with translations.
}

void Engine::build_v_candidates() {
    const std::string code = raw_input_.size() > 1 ? raw_input_.substr(1) : raw_input_;
    const std::size_t consumed_keys = raw_input_.size();
    if (code.empty()) {
        Candidate c;
        c.text = "v";
        c.comment = "输入中文数字、日期、时间、算式（如 v123、v2026.10.31）";
        c.kind = kUv;
        c.no_learn = true;
        c.consumed_keys = consumed_keys;
        c.score = 1000;
        push_candidate(std::move(c));
        return;
    }
    const auto letter_hits = dict_.exact(raw_input_, 4);
    for (const auto& entry : letter_hits) {
        if (!(entry.flags & kEntryLetterWord)) continue;
        Candidate c;
        c.text = entry.text;
        c.kind = kLetterWord;
        c.consumed = raw_input_.size();
        c.consumed_keys = consumed_keys;
        c.raw_freq = entry.freq;
        c.score = 2000000000LL + entry.freq;
        push_candidate(std::move(c));
    }
    const std::string lower = to_lower_ascii(raw_input_);
    auto eng = english_words_.find(lower);
    if (eng != english_words_.end()) {
        Candidate c;
        c.text = eng->second.display;
        c.kind = kEnglish;
        c.english_word = true;
        c.consumed = raw_input_.size();
        c.consumed_keys = consumed_keys;
        c.score = 1500000000LL + eng->second.score;
        push_candidate(std::move(c));
    }
    if (code != "u" && code != "gb") {
        const auto results = v_mode_candidates(code);
        std::int64_t score = 1000000000LL;
        for (const auto& item : results) {
            Candidate c;
            c.text = item.text;
            c.comment = item.comment;
            c.kind = kUv;
            c.no_learn = true;
            c.consumed = code.size();
            c.consumed_keys = consumed_keys;
            c.score = score--;
            push_candidate(std::move(c));
        }
    }
    std::stable_sort(candidates_.begin(), candidates_.end(),
                     [](const Candidate& a, const Candidate& b) {
                         return a.score > b.score;
                     });
}

// ---------------------------------------------------------------------------
// English mode
// ---------------------------------------------------------------------------

void Engine::build_english_candidates() {
    const std::string typed = to_lower_ascii(raw_input_);
    if (typed.empty() || !all_alpha_ascii(typed)) return;
    struct Entry {
        std::string display;
        std::int64_t score;
        bool exact;
    };
    std::vector<Entry> matches;
    auto add_word = [&](const std::string& lower, const std::string& display,
                        int base_score, int learned, bool exact) {
        if (!starts_with(lower, typed)) return;
        std::int64_t score = (exact ? 20000000000LL : 10000000000LL) +
                             base_score + static_cast<std::int64_t>(learned) * 200000;
        matches.push_back({display, score, exact});
    };
    for (const auto& item : english_words_) {
        add_word(item.first, item.second.display, item.second.score, 0,
                 item.first == typed);
    }
    for (const auto& group : english_learned_) {
        for (const auto& item : group.second) {
            add_word(group.first, item.first, 0, item.second, group.first == typed);
        }
    }
    std::sort(matches.begin(), matches.end(), [](const Entry& a, const Entry& b) {
        if (a.exact != b.exact) return a.exact > b.exact;
        if (a.score != b.score) return a.score > b.score;
        return a.display < b.display;
    });
    std::unordered_set<std::string> seen;
    std::size_t count = 0;
    for (const auto& item : matches) {
        if (!seen.insert(item.display).second) continue;
        if (count++ >= 24) break;
        Candidate c;
        c.text = item.display;
        c.kind = kEnglish;
        c.english_word = true;
        c.consumed = typed.size();
        c.consumed_keys = raw_input_.size();
        c.score = item.score;
        c.raw_freq = item.score;
        push_candidate(std::move(c));
    }
    apply_translations();
}

// ---------------------------------------------------------------------------
// Next words
// ---------------------------------------------------------------------------

void Engine::build_next_word_candidates() {
    candidates_.clear();
    page_ = 0;
    std::size_t index = 0;
    for (const auto& word : next_word_list_) {
        Candidate c;
        c.text = word;
        c.kind = kNextWord;
        c.no_learn = true;
        c.score = 1000000 - static_cast<std::int64_t>(index++);
        push_candidate(std::move(c));
    }
    apply_translations();
}

void Engine::begin_next_words(const std::string& context) {
    clear_next_words();
    if (!config_.next_words || !next_words_.loaded() || context.empty()) return;
    auto words = next_words_.lookup(context, 5);
    if (words.empty()) return;
    next_word_list_ = std::move(words);
    next_words_active_ = true;
    next_highlight_ = -1;
    raw_input_.clear();
    literal_after_.clear();
    mode_ = Mode::kIdle;
    build_next_word_candidates();
}

// ---------------------------------------------------------------------------
// Candidate refresh dispatcher
// ---------------------------------------------------------------------------

void Engine::refresh_candidates() {
    if (next_words_active_) {
        build_next_word_candidates();
        return;
    }
    candidates_.clear();
    page_ = 0;
    if (raw_input_.empty()) return;
    switch (mode_) {
        case Mode::kSymbol:
            build_symbol_candidates();
            break;
        case Mode::kU:
            build_u_candidates();
            break;
        case Mode::kV:
            build_v_candidates();
            break;
        case Mode::kEnglish:
            build_english_candidates();
            break;
        case Mode::kPinyin:
        default:
            if (shuangpin_.valid() && mode_ == Mode::kPinyin) {
                // Build full pinyin normalized string for gate/composition.
            }
            build_normal_candidates();
            break;
    }
}

// ---------------------------------------------------------------------------
// Punctuation and commit helpers
// ---------------------------------------------------------------------------

std::string Engine::punctuation_output(char ch, const Key& key, bool* suppress,
                                       int* caret_move) {
    if (suppress) *suppress = false;
    if (caret_move) *caret_move = 0;
    std::string value;
    std::string entry_close;
    bool is_pair_entry = false;
    if (config_.chinese_punctuation) {
        value = punctuation_.translate(ch, &is_pair_entry, &entry_close);
    } else {
        value = config_.full_shape ? fullwidth_ascii(static_cast<unsigned char>(ch))
                                   : std::string(1, ch);
    }
    if (config_.full_shape && config_.chinese_punctuation == false) {
        // already full width
    } else if (config_.full_shape && value.size() == 1) {
        value = fullwidth_ascii(static_cast<unsigned char>(value[0]));
    }
    if (config_.auto_pair && key.has_surrounding && caret_move_supported_) {
        const char32_t after = key.surrounding_after.empty()
                                   ? 0
                                   : utf8_first_codepoint(key.surrounding_after);
        const std::string before_last = utf8_last_char(key.surrounding_before);
        const bool word_before = !before_last.empty() &&
                                 is_word_unit(utf8_first_codepoint(before_last));
        const auto pair = auto_pair_symbol(value, is_pair_entry ? entry_close
                                                                : std::string(),
                                           word_before, after);
        if (pair) {
            if (pair->open.empty() && pair->close.empty()) {
                if (suppress) *suppress = true;
                if (caret_move) *caret_move = pair->caret_shift;
                return {};
            }
            if (caret_move) *caret_move = pair->caret_shift;
            return pair->open + pair->close;
        }
    }
    return value;
}

std::string Engine::finish_commit(const std::string& text, bool english_start,
                                  bool english_end, bool allow_space,
                                  const Key& key) {
    std::string out = text;
    bool add_gap = false;
    if (config_.auto_space && allow_space && !text.empty()) {
        TextEdge left {};
        bool have_left = false;
        if (key.has_surrounding && !key.surrounding_before.empty()) {
            left = last_edge(key.surrounding_before, false);
            left.english = is_latin_letter(left.ch);
            have_left = true;
        } else if (key.has_surrounding) {
            have_left = false;
        } else if (has_last_edge_) {
            left = last_edge_;
            have_left = true;
        }
        if (have_left && word_gap(left, first_edge(text, english_start))) {
            add_gap = true;
        }
    }
    if (add_gap) out = " " + out;
    if (!text.empty() && allow_space) {
        last_edge_ = last_edge(text, english_end);
        has_last_edge_ = true;
    } else if (!text.empty()) {
        last_edge_ = last_edge(text, english_end);
        has_last_edge_ = true;
    }
    return out;
}

std::string Engine::commit_raw(const Key& key) {
    std::string text = raw_input_ + literal_after_;
    const bool english_like = all_alpha_ascii(text);
    if (english_like && !key.sensitive && text.size() >= 2) {
        const std::string lower = to_lower_ascii(text);
        english_learned_[lower].emplace_back(text, 1);
    }
    reset_composition();
    if (text.empty()) return {};
    return finish_commit(text, english_like, english_like, true, key);
}

std::string Engine::commit_current_or_raw(const Key& key) {
    if (!candidates_.empty()) {
        const std::string selected = select_candidate(0, &key, false);
        if (!selected.empty()) return selected;
    }
    if (!raw_input_.empty() || !literal_after_.empty()) return commit_raw(key);
    return {};
}

std::string Engine::select(std::size_t index) {
    const std::size_t absolute =
        static_cast<std::size_t>(page_) * config_.page_size + index;
    return select_candidate(absolute, nullptr, false);
}

std::string Engine::select_candidate(std::size_t absolute, const Key* key,
                                     bool translation) {
    if (absolute >= candidates_.size()) return {};
    Candidate chosen = candidates_[absolute];
    const Key dummy_key;
    const Key& use_key = key ? *key : dummy_key;
    const bool sensitive = key && key->sensitive;

    // Category selection enters the category instead of committing.
    if (chosen.kind == kCategory && !translation) {
        const std::string prefix = starts_with(raw_input_, "/") ? "/" : "uu";
        raw_input_ = prefix + chosen.code;
        mode_ = Mode::kSymbol;
        page_ = 0;
        refresh_candidates();
        return {};
    }

    if (chosen.kind == kNextWord) {
        const std::string text = chosen.text;
        reset_composition();
        if (!sensitive) begin_next_words(text);
        return finish_commit(text, false, false, true, use_key);
    }

    if (translation && !chosen.translation.empty()) {
        const std::string text = chosen.translation;
        reset_composition();
        return finish_commit(text, chosen.kind == kEnglish, chosen.kind == kEnglish,
                             true, use_key);
    }

    // Learning.
    if (!sensitive && !chosen.no_learn && config_.user_learning) {
        if (chosen.kind == kEnglish) {
            const std::string lower = to_lower_ascii(chosen.text);
            english_learned_[lower].emplace_back(chosen.text, 1);
        } else if (chosen.kind != kPhrase && chosen.kind != kBuiltin &&
                   chosen.kind != kSymbol && chosen.kind != kUv &&
                   chosen.kind != kCategory) {
            user_freq_[chosen.text] += 1;
            const std::string pref_key =
                to_lower_ascii(strip_apostrophes(raw_input_)) + "\t" + chosen.text;
            user_pref_[pref_key] += 1;
            last_learn_.valid = true;
            last_learn_.text = chosen.text;
            last_learn_.pref_key = pref_key;
            last_learn_.track_word = true;
        }
    }

    // Symbol, U/V results: no learning, no next words.
    if (chosen.kind == kSymbol || chosen.kind == kUv) {
        const std::string text = chosen.text;
        reset_composition();
        has_last_edge_ = false;
        return text;
    }

    if (chosen.kind == kPhrase || chosen.kind == kBuiltin) {
        std::string text = chosen.text;
        if (!literal_after_.empty()) {
            text += literal_after_;
        }
        const bool english_word = false;
        reset_composition();
        return finish_commit(text, english_word, english_word, true, use_key);
    }

    if (chosen.kind == kEnglish) {
        std::string text = chosen.text;
        if (!literal_after_.empty()) text += literal_after_;
        reset_composition();
        return finish_commit(text, true, true, true, use_key);
    }

    // Normal pinyin candidate (including typo / letter word / single).
    std::string text = chosen.text;
    if (!literal_after_.empty()) text += literal_after_;
    // Partial selection: consume only the selected syllable.
    if (!translation && chosen.consumed_keys > 0 &&
        chosen.consumed_keys < raw_input_.size()) {
        const std::string remaining = raw_input_.substr(chosen.consumed_keys);
        const std::string old_remaining_literal;
        (void)old_remaining_literal;
        reset_composition();
        raw_input_ = remaining;
        literal_after_.clear();
        mode_ = Mode::kPinyin;
        refresh_candidates();
        return finish_commit(text, false, false, true, use_key);
    }
    const bool english_word = chosen.kind == kLetterWord ? false : false;
    reset_composition();
    std::string result = finish_commit(text, english_word, false, true, use_key);
    if (!sensitive && config_.next_words && next_words_.loaded() &&
        chosen.kind != kTypo) {
        begin_next_words(chosen.text);
    } else if (!sensitive && config_.next_words && next_words_.loaded()) {
        begin_next_words(chosen.text);
    }
    return result;
}

// ---------------------------------------------------------------------------
// Typo preedit helper
// ---------------------------------------------------------------------------

std::string Engine::preedit_for_visible(std::size_t index,
                                        std::vector<std::pair<int, int>>* changed) const {
    if (changed) changed->clear();
    const std::size_t absolute =
        static_cast<std::size_t>(page_) * config_.page_size + index;
    if (absolute >= candidates_.size() || candidates_[absolute].corrected_code.empty()) {
        return preedit();
    }
    const std::string& corrected = candidates_[absolute].corrected_code;
    const std::string typed = to_lower_ascii(strip_apostrophes(raw_input_));
    if (!changed) return corrected;
    const std::size_t max_len = std::max(typed.size(), corrected.size());
    for (std::size_t i = 0; i < max_len; ++i) {
        const char a = i < typed.size() ? typed[i] : 0;
        const char b = i < corrected.size() ? corrected[i] : 0;
        if (a != b) changed->emplace_back(static_cast<int>(i), 1);
    }
    return corrected;
}

// ---------------------------------------------------------------------------
// User dictionary management
// ---------------------------------------------------------------------------

bool Engine::add_user_word(const std::string& text, const std::string& code,
                           int freq) {
    if (text.empty() || code.empty()) return false;
    if (!all_alpha_ascii(code)) return false;
    user_words_[text] = {to_lower_ascii(code), freq};
    save_user_dict();
    return true;
}

bool Engine::remove_user_word(const std::string& text) {
    if (user_words_.erase(text) == 0) return false;
    save_user_dict();
    return true;
}

std::vector<std::pair<std::string, std::string>> Engine::user_words() const {
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& item : user_words_) {
        out.emplace_back(item.first, item.second.first);
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool Engine::import_user_words(const std::string& path) {
    std::ifstream in(path);
    if (!in) return false;
    std::string line;
    bool any = false;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        const auto fields = split_tsv(line);
        if (fields.size() < 2) continue;
        // text<TAB>code[<TAB>freq]
        if (fields[0].empty() || fields[1].empty() || !all_alpha_ascii(fields[1])) {
            continue;
        }
        int freq = 50000;
        if (fields.size() >= 3) {
            try {
                freq = std::stoi(fields[2]);
            } catch (const std::exception&) {
            }
        }
        user_words_[fields[0]] = {to_lower_ascii(fields[1]), freq};
        any = true;
    }
    if (any) save_user_dict();
    return any;
}

bool Engine::export_user_words(const std::string& path) const {
    std::ofstream out(path, std::ios::trunc);
    if (!out) return false;
    for (const auto& item : user_words_) {
        out << item.first << '\t' << item.second.first << '\t'
            << item.second.second << '\n';
    }
    return true;
}

bool Engine::set_manual_order(const std::string& code,
                              const std::vector<std::string>& texts) {
    if (code.empty()) return false;
    if (texts.empty()) {
        user_order_.erase(code);
    } else {
        user_order_[code] = texts;
    }
    save_user_dict();
    return true;
}

void Engine::clear_learning() {
    user_freq_.clear();
    user_pref_.clear();
    user_order_.clear();
    last_learn_.valid = false;
    save_user_dict();
}

// ---------------------------------------------------------------------------
// Key processing
// ---------------------------------------------------------------------------

EngineResult Engine::process(const Key& key) {
    const time_t now_unused = 0;
    (void)now_unused;

    if (mode_ == Mode::kIdle && next_words_active_) {
        // handled below
    }

    EngineResult result;
    result.display_changed = false;

    if (key.kind == KeyKind::kToggleEnglish) {
        english_ = !english_;
        if (!english_ && !raw_input_.empty() && mode_ == Mode::kEnglish) {
            const std::string text = raw_input_ + literal_after_;
            reset_composition();
            if (!text.empty()) {
                result.commit = text;
            }
        } else {
            reset_composition();
        }
        result.consumed = true;
        result.display_changed = true;
        return result;
    }
    if (key.kind == KeyKind::kUnknown) return result;
    if (key.alt) return result;
    if (key.ctrl && key.kind != KeyKind::kDigit) return result;

    if (key.has_surrounding) {
        last_surrounding_before_ = key.surrounding_before;
    }

    // Escape clears any composition or next-word panel.
    if (key.kind == KeyKind::kEscape) {
        if (!raw_input_.empty() || !literal_after_.empty() ||
            next_words_active_ || mode_ != Mode::kIdle) {
            reset_composition();
            result.consumed = true;
            result.display_changed = true;
        }
        return result;
    }

    // Next-word panel keys.
    if (next_words_active_ && raw_input_.empty() && mode_ == Mode::kIdle) {
        if (key.kind == KeyKind::kPageDown || key.kind == KeyKind::kRight) {
            const int total = static_cast<int>(next_word_list_.size());
            if (total > 0) {
                next_highlight_ = std::min(total - 1,
                                           next_highlight_ < 0 ? 0 : next_highlight_ + 1);
            }
            result.consumed = true;
            result.display_changed = true;
            return result;
        }
        if (key.kind == KeyKind::kPageUp || key.kind == KeyKind::kLeft) {
            const int total = static_cast<int>(next_word_list_.size());
            if (total > 0) {
                next_highlight_ = std::max(-1, next_highlight_ - 1);
            }
            result.consumed = true;
            result.display_changed = true;
            return result;
        }
        if (key.kind == KeyKind::kSpace) {
            if (next_highlight_ >= 0 &&
                next_highlight_ < static_cast<int>(next_word_list_.size())) {
                const std::string text =
                    select_candidate(static_cast<std::size_t>(next_highlight_), &key, false);
                result.commit = text;
                result.consumed = true;
                result.display_changed = true;
                return result;
            }
            clear_next_words();
            result.commit = config_.full_shape ? "\u3000" : " ";
            result.consumed = true;
            result.display_changed = true;
            return result;
        }
        if (key.kind == KeyKind::kReturn) {
            clear_next_words();
            result.consumed = true;
            result.display_changed = true;
            return result;
        }
        if (key.kind == KeyKind::kDigit) {
            const int digit = key.ch == '0' ? 9 : key.ch - '1';
            const std::size_t absolute =
                static_cast<std::size_t>(digit) +
                static_cast<std::size_t>(page_) * config_.page_size;
            if (digit >= 0 && absolute < candidates_.size() &&
                candidates_[absolute].kind == kNextWord) {
                const std::string text =
                    select_candidate(absolute, &key, false);
                result.commit = text;
                result.consumed = true;
                result.display_changed = true;
                return result;
            }
            clear_next_words();
            return result;
        }
        if (key.kind == KeyKind::kBackspace) {
            clear_next_words();
            if (last_learn_.valid && config_.user_learning && !key.sensitive) {
                auto it = user_freq_.find(last_learn_.text);
                if (it != user_freq_.end() && it->second > 0) {
                    if (--it->second == 0) user_freq_.erase(it);
                }
                auto pref = user_pref_.find(last_learn_.pref_key);
                if (pref != user_pref_.end() && pref->second > 0) {
                    if (--pref->second == 0) user_pref_.erase(pref);
                }
                last_learn_.valid = false;
                result.display_changed = true;
            }
            // Let the application delete the committed character.
            return result;
        }
        // Any other key closes the next-word panel and continues normally.
        clear_next_words();
        result.display_changed = true;
    }

    // Ctrl+digit commits the learning-mode translation when available.
    if (key.ctrl && key.kind == KeyKind::kDigit && !candidates_.empty()) {
        const int digit = key.ch == '0' ? 9 : key.ch - '1';
        const std::size_t absolute =
            static_cast<std::size_t>(digit) +
            static_cast<std::size_t>(page_) * config_.page_size;
        if (digit >= 0 && absolute < candidates_.size() &&
            !candidates_[absolute].translation.empty()) {
            result.commit = select_candidate(absolute, &key, true);
            result.consumed = true;
            result.display_changed = true;
            return result;
        }
    }

    // ---------------------------------------------------------------------
    // English mode
    // ---------------------------------------------------------------------
    if (english_) {
        switch (key.kind) {
            case KeyKind::kChar: {
                const char ch = key.ch;
                if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')) {
                    if (raw_input_.size() < kMaxInput) {
                        char stored = ch;
                        if (ch >= 'a' && ch <= 'z' && key.shift) {
                            stored = static_cast<char>(ch - 'a' + 'A');
                        } else if (ch >= 'A' && ch <= 'Z') {
                            stored = ch;
                        }
                        raw_input_.push_back(stored);
                        mode_ = Mode::kEnglish;
                        candidates_.clear();
                        page_ = 0;
                        build_english_candidates();
                    }
                    result.consumed = true;
                    result.display_changed = true;
                } else if (ch >= 0x21 && ch <= 0x7e) {
                    const std::string text = raw_input_ + ch;
                    reset_composition();
                    result.commit = text;
                    result.consumed = true;
                    result.display_changed = true;
                    has_last_edge_ = false;
                }
                break;
            }
            case KeyKind::kDigit: {
                if (!candidates_.empty()) {
                    const int digit = key.ch == '0' ? 9 : key.ch - '1';
                    const std::size_t absolute =
                        static_cast<std::size_t>(digit) +
                        static_cast<std::size_t>(page_) * config_.page_size;
                    if (digit >= 0 && absolute < candidates_.size()) {
                        const std::string text = select_candidate(absolute, &key, false);
                        result.commit = text;
                        result.consumed = true;
                        result.display_changed = true;
                        break;
                    }
                }
                const std::string text = raw_input_ + key.ch;
                reset_composition();
                result.commit = text;
                result.consumed = true;
                result.display_changed = true;
                has_last_edge_ = false;
                break;
            }
            case KeyKind::kBackspace: {
                if (!raw_input_.empty()) {
                    raw_input_.pop_back();
                    build_english_candidates();
                    result.consumed = true;
                    result.display_changed = true;
                }
                break;
            }
            case KeyKind::kReturn: {
                if (!raw_input_.empty()) {
                    const std::string text = raw_input_;
                    reset_composition();
                    result.commit = text;
                    result.consumed = true;
                    result.display_changed = true;
                }
                break;
            }
            case KeyKind::kSpace: {
                const std::string text = raw_input_ + " ";
                reset_composition();
                result.commit = text;
                result.consumed = true;
                result.display_changed = true;
                has_last_edge_ = false;
                break;
            }
            case KeyKind::kPageUp:
            case KeyKind::kPageDown: {
                if (!candidates_.empty()) {
                    if (key.kind == KeyKind::kPageUp && page_ > 0) --page_;
                    if (key.kind == KeyKind::kPageDown && page_ + 1 < page_count()) ++page_;
                    result.consumed = true;
                    result.display_changed = true;
                }
                break;
            }
            default:
                break;
        }
        return result;
    }

    // ---------------------------------------------------------------------
    // Idle state
    // ---------------------------------------------------------------------
    if (mode_ == Mode::kIdle && raw_input_.empty() && literal_after_.empty()) {
        if (key.kind == KeyKind::kChar) {
            const char ch = key.ch;
            if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')) {
                const bool upper = ch >= 'A' && ch <= 'Z';
                const char lower = upper ? static_cast<char>(ch - 'A' + 'a') : ch;
                // Shuangpin: Shift+U / Shift+V enters U/V mode (u and v are
                // normal scheme keys there).
                if (shuangpin_.valid() && key.shift) {
                    if (lower == 'u' && config_.u_mode) {
                        mode_ = Mode::kU;
                        uv_entered_ = true;
                        raw_input_ = "u";
                        refresh_candidates();
                        result.consumed = true;
                        result.display_changed = true;
                        return result;
                    }
                    if (lower == 'v' && config_.v_mode) {
                        mode_ = Mode::kV;
                        uv_entered_ = true;
                        raw_input_ = "v";
                        refresh_candidates();
                        result.consumed = true;
                        result.display_changed = true;
                        return result;
                    }
                }
                if (upper || key.shift) {
                    if (literal_after_.size() < kMaxInput) {
                        literal_after_.push_back(
                            static_cast<char>(lower - 'a' + 'A'));
                    }
                    result.consumed = true;
                    result.display_changed = true;
                    return result;
                }
                if (lower == 'u' && config_.u_mode && !shuangpin_.valid()) {
                    mode_ = Mode::kU;
                    uv_entered_ = true;
                    raw_input_ = "u";
                    refresh_candidates();
                    result.consumed = true;
                    result.display_changed = true;
                    return result;
                }
                if (lower == 'v' && config_.v_mode && !shuangpin_.valid()) {
                    mode_ = Mode::kV;
                    uv_entered_ = true;
                    raw_input_ = "v";
                    refresh_candidates();
                    result.consumed = true;
                    result.display_changed = true;
                    return result;
                }
                mode_ = Mode::kPinyin;
                raw_input_.push_back(lower);
                refresh_candidates();
                result.consumed = true;
                result.display_changed = true;
                return result;
            }
            if (ch == '/' && config_.slash_symbols) {
                mode_ = Mode::kSymbol;
                raw_input_ = "/";
                refresh_candidates();
                result.consumed = true;
                result.display_changed = true;
                return result;
            }
            // Punctuation with empty composition.
            int caret = 0;
            const std::string sign = punctuation_output(ch, key, nullptr, &caret);
            if (!sign.empty() || caret != 0) {
                result.commit = sign;
                result.caret_move = caret;
                result.consumed = true;
                result.display_changed = true;
                has_last_edge_ = false;
            }
            return result;
        }
        if (key.kind == KeyKind::kSpace) {
            result.commit = config_.full_shape ? "\u3000" : " ";
            result.consumed = true;
            result.display_changed = true;
            has_last_edge_ = false;
            return result;
        }
        if (key.kind == KeyKind::kDigit) {
            return result;  // pass through to the application
        }
        if (key.kind == KeyKind::kBackspace) {
            if (last_learn_.valid && config_.user_learning && !key.sensitive) {
                auto it = user_freq_.find(last_learn_.text);
                if (it != user_freq_.end() && it->second > 0) {
                    if (--it->second == 0) user_freq_.erase(it);
                }
                auto pref = user_pref_.find(last_learn_.pref_key);
                if (pref != user_pref_.end() && pref->second > 0) {
                    if (--pref->second == 0) user_pref_.erase(pref);
                }
                last_learn_.valid = false;
                result.display_changed = true;
            }
            return result;
        }
        if (key.kind == KeyKind::kReturn) return result;
        return result;
    }

    // Uppercase literal segment with empty composition: handle backspace/char.
    if (mode_ == Mode::kIdle && !literal_after_.empty()) {
        // mode_ is kIdle only when raw empty and literal present.
        if (key.kind == KeyKind::kChar) {
            const char ch = key.ch;
            if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')) {
                const bool upper = ch >= 'A' && ch <= 'Z';
                if (literal_after_.size() < kMaxInput) {
                    literal_after_.push_back(
                        upper ? ch : (key.shift ? static_cast<char>(ch - 'a' + 'A') : ch));
                    if (key.shift || upper) {
                        // stay literal
                    } else {
                        mode_ = Mode::kPinyin;
                        raw_input_.push_back(ch);
                        refresh_candidates();
                    }
                }
                result.consumed = true;
                result.display_changed = true;
                return result;
            }
            int caret = 0;
            const std::string sign = punctuation_output(ch, key, nullptr, &caret);
            const std::string text = literal_after_ + sign;
            literal_after_.clear();
            result.commit = text;
            result.caret_move = caret;
            result.consumed = true;
            result.display_changed = true;
            has_last_edge_ = false;
            return result;
        }
        if (key.kind == KeyKind::kBackspace) {
            if (!literal_after_.empty()) {
                const std::string last = utf8_last_char(literal_after_);
                literal_after_.erase(literal_after_.size() - last.size());
                result.consumed = true;
                result.display_changed = true;
            }
            return result;
        }
        if (key.kind == KeyKind::kReturn) {
            const std::string text = literal_after_;
            literal_after_.clear();
            result.commit = text;
            result.consumed = true;
            result.display_changed = true;
            return result;
        }
        if (key.kind == KeyKind::kSpace) {
            const std::string text = literal_after_ + " ";
            literal_after_.clear();
            result.commit = text;
            result.consumed = true;
            result.display_changed = true;
            return result;
        }
        if (key.kind == KeyKind::kEscape) {
            literal_after_.clear();
            result.consumed = true;
            result.display_changed = true;
            return result;
        }
    }

    // ---------------------------------------------------------------------
    // U / V mode
    // ---------------------------------------------------------------------
    if (mode_ == Mode::kU) {
        if (key.kind == KeyKind::kChar) {
            const char ch = key.ch;
            if (raw_input_ == "u" && ch == 'u') {
                raw_input_ = "uu";
                mode_ = Mode::kSymbol;
                refresh_candidates();
                result.consumed = true;
                result.display_changed = true;
                return result;
            }
            const bool page_up = config_.page_up_keys.find(ch) != std::string::npos;
            const bool page_down = config_.page_down_keys.find(ch) != std::string::npos;
            if ((page_up || page_down) && !candidates_.empty()) {
                if (page_up && page_ > 0) --page_;
                if (page_down && page_ + 1 < page_count()) ++page_;
                result.consumed = true;
                result.display_changed = true;
                return result;
            }
            if ((ch >= 'a' && ch <= 'z') || ch == '\'') {
                if (raw_input_.size() < kMaxInput) {
                    raw_input_.push_back(ch);
                    refresh_candidates();
                }
                result.consumed = true;
                result.display_changed = true;
                return result;
            }
            return result;
        }
        if (key.kind == KeyKind::kDigit) {
            const int digit = key.ch == '0' ? 9 : key.ch - '1';
            const std::size_t absolute =
                static_cast<std::size_t>(digit) +
                static_cast<std::size_t>(page_) * config_.page_size;
            if (digit >= 0 && absolute < candidates_.size()) {
                result.commit = select_candidate(absolute, &key, false);
                result.consumed = true;
                result.display_changed = true;
            } else {
                return result;
            }
            return result;
        }
        if (key.kind == KeyKind::kBackspace) {
            if (raw_input_.size() <= 1) {
                reset_composition();
            } else {
                raw_input_.pop_back();
                refresh_candidates();
            }
            result.consumed = true;
            result.display_changed = true;
            return result;
        }
        if (key.kind == KeyKind::kSpace) {
            if (!candidates_.empty()) {
                result.commit = select_candidate(0, &key, false);
            } else {
                result.commit = raw_input_;
                reset_composition();
            }
            result.consumed = true;
            result.display_changed = true;
            return result;
        }
        if (key.kind == KeyKind::kReturn) {
            result.commit = raw_input_;
            reset_composition();
            result.consumed = true;
            result.display_changed = true;
            return result;
        }
        if (key.kind == KeyKind::kPageUp || key.kind == KeyKind::kPageDown) {
            if (!candidates_.empty()) {
                if (key.kind == KeyKind::kPageUp && page_ > 0) --page_;
                if (key.kind == KeyKind::kPageDown && page_ + 1 < page_count()) ++page_;
            }
            result.consumed = !raw_input_.empty();
            result.display_changed = true;
            return result;
        }
        return result;
    }

    if (mode_ == Mode::kV) {
        if (key.kind == KeyKind::kChar) {
            const char ch = key.ch;
            const char lower = (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch - 'A' + 'a') : ch;
            const std::string current_code =
                raw_input_.size() > 1 ? raw_input_.substr(1) : std::string();
            if ((lower >= 'a' && lower <= 'z') && !candidates_.empty() &&
                v_mode_letters_choose(current_code)) {
                const int index = lower - 'a';
                const std::size_t absolute =
                    static_cast<std::size_t>(index) +
                    static_cast<std::size_t>(page_) * config_.page_size;
                if (index >= 0 && absolute < candidates_.size()) {
                    result.commit = select_candidate(absolute, &key, false);
                    result.consumed = true;
                    result.display_changed = true;
                    return result;
                }
            }
            if ((lower >= 'a' && lower <= 'z') || (lower >= '0' && lower <= '9') ||
                is_v_mode_symbol(lower)) {
                if (raw_input_.size() < kMaxInput) {
                    raw_input_.push_back(lower);
                    refresh_candidates();
                }
                result.consumed = true;
                result.display_changed = true;
                return result;
            }
            if (lower == '\'') {
                if (raw_input_.size() < kMaxInput) {
                    raw_input_.push_back(lower);
                    refresh_candidates();
                }
                result.consumed = true;
                result.display_changed = true;
                return result;
            }
            return result;
        }
        if (key.kind == KeyKind::kDigit) {
            if (raw_input_.size() < kMaxInput) {
                raw_input_.push_back(key.ch);
                refresh_candidates();
            }
            result.consumed = true;
            result.display_changed = true;
            return result;
        }
        if (key.kind == KeyKind::kBackspace) {
            if (raw_input_.size() <= 1) {
                reset_composition();
            } else {
                raw_input_.pop_back();
                refresh_candidates();
            }
            result.consumed = true;
            result.display_changed = true;
            return result;
        }
        if (key.kind == KeyKind::kSpace) {
            if (!candidates_.empty()) {
                result.commit = select_candidate(0, &key, false);
            } else {
                result.commit = raw_input_;
                reset_composition();
            }
            result.consumed = true;
            result.display_changed = true;
            return result;
        }
        if (key.kind == KeyKind::kReturn) {
            result.commit = raw_input_;
            reset_composition();
            result.consumed = true;
            result.display_changed = true;
            return result;
        }
        if (key.kind == KeyKind::kPageUp || key.kind == KeyKind::kPageDown) {
            if (!candidates_.empty()) {
                if (key.kind == KeyKind::kPageUp && page_ > 0) --page_;
                if (key.kind == KeyKind::kPageDown && page_ + 1 < page_count()) ++page_;
            }
            result.consumed = !raw_input_.empty();
            result.display_changed = true;
            return result;
        }
        return result;
    }

    // ---------------------------------------------------------------------
    // Symbol mode
    // ---------------------------------------------------------------------
    if (mode_ == Mode::kSymbol) {
        if (key.kind == KeyKind::kChar) {
            const char ch = key.ch;
            if (ch == '/' && raw_input_ == "/") {
                reset_composition();
                result.commit = "/";
                result.consumed = true;
                result.display_changed = true;
                has_last_edge_ = false;
                return result;
            }
            const bool page_up = config_.page_up_keys.find(ch) != std::string::npos;
            const bool page_down = config_.page_down_keys.find(ch) != std::string::npos;
            if ((page_up || page_down) && !candidates_.empty()) {
                if (page_up && page_ > 0) --page_;
                if (page_down && page_ + 1 < page_count()) ++page_;
                result.consumed = true;
                result.display_changed = true;
                return result;
            }
            if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')) {
                if (raw_input_.size() < kMaxInput) {
                    raw_input_.push_back(static_cast<char>(
                        ch >= 'A' && ch <= 'Z' ? ch - 'A' + 'a' : ch));
                    refresh_candidates();
                }
                result.consumed = true;
                result.display_changed = true;
                return result;
            }
            return result;
        }
        if (key.kind == KeyKind::kDigit) {
            const int digit = key.ch == '0' ? 9 : key.ch - '1';
            const std::size_t absolute =
                static_cast<std::size_t>(digit) +
                static_cast<std::size_t>(page_) * config_.page_size;
            if (digit >= 0 && absolute < candidates_.size()) {
                result.commit = select_candidate(absolute, &key, false);
                result.consumed = true;
                result.display_changed = true;
            }
            return result;
        }
        if (key.kind == KeyKind::kBackspace) {
            const std::size_t prefix_len = starts_with(raw_input_, "/") ? 1 : 2;
            if (raw_input_.size() <= prefix_len) {
                reset_composition();
            } else {
                raw_input_.pop_back();
                refresh_candidates();
            }
            result.consumed = true;
            result.display_changed = true;
            return result;
        }
        if (key.kind == KeyKind::kSpace) {
            if (!candidates_.empty()) {
                result.commit = select_candidate(0, &key, false);
            } else {
                reset_composition();
            }
            result.consumed = true;
            result.display_changed = true;
            has_last_edge_ = false;
            return result;
        }
        if (key.kind == KeyKind::kReturn) {
            result.commit = raw_input_;
            reset_composition();
            result.consumed = true;
            result.display_changed = true;
            has_last_edge_ = false;
            return result;
        }
        if (key.kind == KeyKind::kPageUp || key.kind == KeyKind::kPageDown) {
            if (!candidates_.empty()) {
                if (key.kind == KeyKind::kPageUp && page_ > 0) --page_;
                if (key.kind == KeyKind::kPageDown && page_ + 1 < page_count()) ++page_;
            }
            result.consumed = true;
            result.display_changed = true;
            return result;
        }
        return result;
    }

    // ---------------------------------------------------------------------
    // Pinyin composition (raw_input_ nonempty, mode kPinyin)
    // ---------------------------------------------------------------------
    switch (key.kind) {
        case KeyKind::kChar: {
            const char ch = key.ch;
            if (ch >= 'A' && ch <= 'Z') {
                // Shift+letter literal uppercase segment.
                if (literal_after_.size() < kMaxInput) {
                    literal_after_.push_back(ch);
                    result.consumed = true;
                    result.display_changed = true;
                }
                break;
            }
            if (ch >= 'a' && ch <= 'z') {
                if (key.shift) {
                    if (literal_after_.size() < kMaxInput) {
                        literal_after_.push_back(static_cast<char>(ch - 'a' + 'A'));
                        result.consumed = true;
                        result.display_changed = true;
                    }
                    break;
                }
                if (raw_input_.size() < kMaxInput) {
                    raw_input_.push_back(ch);
                    refresh_candidates();
                }
                result.consumed = true;
                result.display_changed = true;
                break;
            }
            if (ch == '\'' && !raw_input_.empty()) {
                if (raw_input_.size() < kMaxInput) raw_input_.push_back('\'');
                result.consumed = true;
                result.display_changed = true;
                break;
            }
            const bool page_up = config_.page_up_keys.find(ch) != std::string::npos;
            const bool page_down = config_.page_down_keys.find(ch) != std::string::npos;
            if ((page_up || page_down) && !candidates_.empty()) {
                if (page_up && page_ > 0) --page_;
                if (page_down && page_ + 1 < page_count()) ++page_;
                result.consumed = true;
                result.display_changed = true;
                break;
            }
            // Punctuation flushes the pending spelling first.
            int caret = 0;
            const std::string sign = punctuation_output(ch, key, nullptr, &caret);
            const std::string text = raw_input_ + literal_after_ + sign;
            reset_composition();
            result.commit = text;
            result.caret_move = caret;
            result.consumed = true;
            result.display_changed = true;
            has_last_edge_ = false;
            break;
        }
        case KeyKind::kDigit: {
            const int digit = key.ch == '0' ? 9 : key.ch - '1';
            const std::size_t absolute =
                static_cast<std::size_t>(digit) +
                static_cast<std::size_t>(page_) * config_.page_size;
            if (digit >= 0 && absolute < candidates_.size() && !key.ctrl) {
                const std::string text = select_candidate(absolute, &key, false);
                result.commit = text;
                result.consumed = true;
                result.display_changed = true;
                break;
            }
            // No candidates: raw spelling plus the digit.
            const std::string raw = raw_input_ + literal_after_;
            reset_composition();
            result.commit = raw + key.ch;
            result.consumed = !raw.empty();
            result.display_changed = result.consumed;
            if (result.consumed) has_last_edge_ = false;
            break;
        }
        case KeyKind::kBackspace: {
            if (!literal_after_.empty()) {
                const std::string last = utf8_last_char(literal_after_);
                literal_after_.erase(literal_after_.size() - last.size());
                result.consumed = true;
                result.display_changed = true;
                break;
            }
            if (!raw_input_.empty()) {
                raw_input_.pop_back();
                if (raw_input_.empty()) {
                    mode_ = Mode::kIdle;
                    candidates_.clear();
                    page_ = 0;
                    if (config_.backspace_hold_guard) suppress_next_backspace_ = true;
                } else {
                    refresh_candidates();
                }
                result.consumed = true;
                result.display_changed = true;
            }
            break;
        }
        case KeyKind::kEscape: {
            reset_composition();
            result.consumed = true;
            result.display_changed = true;
            break;
        }
        case KeyKind::kReturn: {
            const std::string text = raw_input_ + literal_after_;
            const bool english_like = all_alpha_ascii(text);
            if (english_like && !key.sensitive && text.size() >= 2) {
                const std::string lower = to_lower_ascii(text);
                english_learned_[lower].emplace_back(text, 1);
            }
            reset_composition();
            result.commit = text;
            result.consumed = true;
            result.display_changed = true;
            break;
        }
        case KeyKind::kSpace: {
            if (!candidates_.empty()) {
                result.commit = select_candidate(0, &key, false);
            } else {
                const std::string text = raw_input_ + literal_after_;
                reset_composition();
                result.commit = text;
            }
            result.consumed = true;
            result.display_changed = true;
            break;
        }
        case KeyKind::kPageUp: {
            if (page_ > 0) {
                --page_;
                result.consumed = true;
                result.display_changed = true;
            } else if (!raw_input_.empty()) {
                result.consumed = true;
                result.display_changed = true;
            }
            break;
        }
        case KeyKind::kPageDown: {
            if (page_ + 1 < page_count()) {
                ++page_;
                result.consumed = true;
                result.display_changed = true;
            } else if (!raw_input_.empty()) {
                result.consumed = true;
                result.display_changed = true;
            }
            break;
        }
        default:
            break;
    }
    return result;
}

}  // namespace zhiyi
