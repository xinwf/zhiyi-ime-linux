// Copyright (c) 2026 Zhiyi IME Linux port contributors. GPL-3.0-only.
#include "phrases.h"

#include "text_util.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iconv.h>
#include <map>
#include <sstream>
#include <sys/stat.h>

namespace zhiyi {
namespace {

const char* const kDigitsCn[] = {"〇", "一", "二", "三", "四", "五", "六", "七", "八", "九"};
const char* const kWeekdaysCn[] = {"日", "一", "二", "三", "四", "五", "六"};

std::string chinese_number(int n) {
    if (n == 0) return "零";
    if (n < 10) return kDigitsCn[n];
    std::string out = n / 10 == 1 ? "" : kDigitsCn[n / 10];
    out += "十";
    if (n % 10) out += kDigitsCn[n % 10];
    return out;
}

std::string chinese_two_digits(int n) {
    if (n >= 10) return chinese_number(n);
    return std::string("零") + (n == 0 ? "零" : kDigitsCn[n]);
}

std::string chinese_digits(const std::string& digits) {
    std::string out;
    for (char ch : digits) {
        if (ch >= '0' && ch <= '9') out += kDigitsCn[ch - '0'];
    }
    return out;
}

std::string two(int n) {
    char buf[8];
    std::snprintf(buf, sizeof(buf), "%02d", n % 100);
    return buf;
}

std::string trim_trailing(std::string value) {
    while (!value.empty() &&
           (value.back() == '\n' || value.back() == '\r' || value.back() == ' ')) {
        value.pop_back();
    }
    return value;
}

std::string replace_all(std::string value, const std::string& from, const std::string& to) {
    if (from.empty()) return value;
    std::size_t pos = 0;
    while ((pos = value.find(from, pos)) != std::string::npos) {
        value.replace(pos, from.size(), to);
        pos += to.size();
    }
    return value;
}

std::string lower(std::string value) {
    for (char& c : value) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return value;
}

std::string trim(const std::string& value) {
    std::size_t begin = 0;
    while (begin < value.size() && (value[begin] == ' ' || value[begin] == '\t')) ++begin;
    std::size_t end = value.size();
    while (end > begin && (value[end - 1] == ' ' || value[end - 1] == '\t')) --end;
    return value.substr(begin, end - begin);
}

}  // namespace

std::string decode_text_file(std::string_view bytes) {
    if (bytes.size() >= 2 && static_cast<unsigned char>(bytes[0]) == 0xFF &&
        static_cast<unsigned char>(bytes[1]) == 0xFE) {
        // UTF-16 LE with BOM.
        std::string out;
        for (std::size_t i = 2; i + 1 < bytes.size(); i += 2) {
            const unsigned long unit =
                static_cast<unsigned char>(bytes[i]) |
                (static_cast<unsigned long>(static_cast<unsigned char>(bytes[i + 1])) << 8);
            char32_t cp = static_cast<char32_t>(unit);
            if (unit >= 0xD800 && unit <= 0xDBFF && i + 3 < bytes.size()) {
                const unsigned long low =
                    static_cast<unsigned char>(bytes[i + 2]) |
                    (static_cast<unsigned long>(static_cast<unsigned char>(bytes[i + 3])) << 8);
                if (low >= 0xDC00 && low <= 0xDFFF) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    i += 2;
                }
            }
            out += utf8_encode(cp);
        }
        return out;
    }
    if (bytes.size() >= 2 && static_cast<unsigned char>(bytes[0]) == 0xFE &&
        static_cast<unsigned char>(bytes[1]) == 0xFF) {
        std::string out;
        for (std::size_t i = 2; i + 1 < bytes.size(); i += 2) {
            const char32_t cp = static_cast<char32_t>(
                (static_cast<unsigned char>(bytes[i]) << 8) |
                static_cast<unsigned char>(bytes[i + 1]));
            out += utf8_encode(cp);
        }
        return out;
    }
    std::size_t offset = 0;
    if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF &&
        static_cast<unsigned char>(bytes[1]) == 0xBB &&
        static_cast<unsigned char>(bytes[2]) == 0xBF) {
        offset = 3;
    }
    const std::string utf8_candidate(bytes.substr(offset));
    bool valid_utf8 = true;
    for (std::size_t i = 0; i < utf8_candidate.size();) {
        const unsigned char lead = static_cast<unsigned char>(utf8_candidate[i]);
        std::size_t length = 0;
        if (lead < 0x80) length = 1;
        else if ((lead & 0xE0) == 0xC0) length = 2;
        else if ((lead & 0xF0) == 0xE0) length = 3;
        else if ((lead & 0xF8) == 0xF0) length = 4;
        if (!length || i + length > utf8_candidate.size()) {
            valid_utf8 = false;
            break;
        }
        for (std::size_t k = 1; k < length; ++k) {
            if ((static_cast<unsigned char>(utf8_candidate[i + k]) & 0xC0) != 0x80) {
                valid_utf8 = false;
                break;
            }
        }
        if (!valid_utf8) break;
        i += length;
    }
    if (valid_utf8 || utf8_candidate.empty()) return utf8_candidate;
    // Fall back to GBK.
    iconv_t cd = iconv_open("UTF-8", "GBK");
    if (cd == reinterpret_cast<iconv_t>(-1)) return utf8_candidate;
    std::string in = utf8_candidate;
    std::string out(in.size() * 3 + 16, '\0');
    char* in_ptr = in.data();
    std::size_t in_left = in.size();
    char* out_ptr = out.data();
    std::size_t out_left = out.size();
    const std::size_t rc = iconv(cd, &in_ptr, &in_left, &out_ptr, &out_left);
    iconv_close(cd);
    if (rc == static_cast<std::size_t>(-1)) return utf8_candidate;
    out.resize(out.size() - out_left);
    return out;
}

std::string CustomPhrases::decode_bytes(std::string_view bytes) {
    return decode_text_file(bytes);
}

void CustomPhrases::remember_mtime(const std::string& path) {
    struct stat st {};
    if (::stat(path.c_str(), &st) == 0) {
        if (static_cast<long long>(st.st_mtime) > last_mtime_) {
            last_mtime_ = static_cast<long long>(st.st_mtime);
        }
    }
}

void CustomPhrases::load_file(const std::string& path, bool rime) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return;
    remember_mtime(path);
    const std::string bytes((std::istreambuf_iterator<char>(in)),
                            std::istreambuf_iterator<char>());
    const std::string text = decode_text_file(bytes);
    if (rime) {
        std::istringstream lines(text);
        std::string line;
        while (std::getline(lines, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty() || line[0] == '#') continue;
            const std::size_t tab1 = line.find('\t');
            if (tab1 == std::string::npos) continue;
            const std::string phrase = line.substr(0, tab1);
            std::string rest = line.substr(tab1 + 1);
            const std::size_t tab2 = rest.find('\t');
            if (tab2 != std::string::npos) rest = rest.substr(0, tab2);
            const std::string code = lower(trim(rest));
            if (code.empty() || code.size() > 32 ||
                std::any_of(code.begin(), code.end(), [](char c) {
                    return c < 'a' || c > 'z';
                })) {
                continue;
            }
            PhraseEntry entry;
            entry.code = code;
            entry.position = 1;
            entry.text = phrase;
            entry.order = entries_.size();
            if (!entry.text.empty()) entries_.push_back(std::move(entry));
        }
        return;
    }
    PhraseEntry current;
    bool has_current = false;
    auto finish = [&]() {
        if (!has_current) return;
        current.text = trim_trailing(current.text);
        if (!current.text.empty() && current.text.size() < 30000 &&
            entries_.size() < 100000) {
            current.order = entries_.size();
            entries_.push_back(current);
        }
        has_current = false;
        current = PhraseEntry{};
    };
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && line[0] == ';') continue;
        if (!line.empty()) {
            const std::size_t comma = line.find(',');
            const std::size_t equals = line.find('=', comma == std::string::npos ? 0 : comma);
            if (comma != std::string::npos && equals != std::string::npos) {
                std::string code = lower(trim(line.substr(0, comma)));
                const std::string pos_text = trim(line.substr(comma + 1, equals - comma - 1));
                const bool valid_code =
                    !code.empty() && code.size() <= 32 &&
                    std::all_of(code.begin(), code.end(), [](char c) {
                        return c >= 'a' && c <= 'z';
                    });
                const bool valid_pos =
                    pos_text.size() == 1 && pos_text[0] >= '1' && pos_text[0] <= '9';
                if (valid_code && valid_pos) {
                    finish();
                    current.code = std::move(code);
                    current.position = pos_text[0] - '0';
                    current.text = line.substr(equals + 1);
                    has_current = true;
                    continue;
                }
            }
        }
        if (has_current) {
            current.text += '\n';
            current.text += line;
        }
    }
    finish();
}

void CustomPhrases::load(const std::string& user_dir) {
    user_dir_ = user_dir;
    entries_.clear();
    last_mtime_ = -1;
    std::string base = user_dir;
    while (base.size() > 1 && base.back() == '/') base.pop_back();
    const std::string sogou = base + "/phrases/phrases.ini";
    const std::string sogou_root = base + "/phrases.ini";
    const std::string rime = base + "/phrases/custom_phrase.txt";
    load_file(sogou, false);
    load_file(sogou_root, false);
    load_file(rime, true);
    loaded_ = true;
}

void CustomPhrases::refresh_if_changed() {
    if (user_dir_.empty()) return;
    std::string base = user_dir_;
    while (base.size() > 1 && base.back() == '/') base.pop_back();
    const std::string paths[] = {
        base + "/phrases/phrases.ini",
        base + "/phrases.ini",
        base + "/phrases/custom_phrase.txt",
    };
    long long newest = last_mtime_;
    for (const auto& path : paths) {
        struct stat st {};
        if (::stat(path.c_str(), &st) == 0) {
            newest = std::max(newest, static_cast<long long>(st.st_mtime));
        }
    }
    if (newest > last_mtime_) {
        load(user_dir_);
    }
}

std::vector<PhraseEntry> CustomPhrases::lookup(const std::string& code) const {
    std::vector<PhraseEntry> out;
    for (const auto& entry : entries_) {
        if (entry.code == code) out.push_back(entry);
    }
    std::sort(out.begin(), out.end(), [](const PhraseEntry& a, const PhraseEntry& b) {
        if (a.position != b.position) return a.position < b.position;
        return a.order < b.order;
    });
    return out;
}

std::string CustomPhrases::expand_variables(std::string_view raw_in, std::time_t now) {
    std::string raw(raw_in);
    if (raw.empty() || raw[0] != '#') return raw;
    raw.erase(0, 1);
    std::tm t {};
    localtime_r(&now, &t);
    const std::string year = std::to_string(t.tm_year + 1900);
    const std::string year_yy = year.substr(year.size() - 2);
    const std::string month = std::to_string(t.tm_mon + 1);
    const std::string day = std::to_string(t.tm_mday);
    const std::string fullhour = two(t.tm_hour);
    const int half = t.tm_hour % 12 == 0 ? 12 : t.tm_hour % 12;
    const std::string halfhour = two(half);
    const std::string minute = two(t.tm_min);
    const std::string second = two(t.tm_sec);
    const std::string ampm = t.tm_hour < 12 ? "AM" : "PM";
    const std::string ampm_cn = t.tm_hour < 12 ? "上午" : "下午";
    struct Var {
        const char* name;
        std::string value;
    };
    const Var vars[] = {
        {"$year_cn", chinese_digits(year)},
        {"$year_yy", year_yy},
        {"$year", year},
        {"$month_mm", two(t.tm_mon + 1)},
        {"$month_cn", chinese_number(t.tm_mon + 1)},
        {"$month", month},
        {"$day_dd", two(t.tm_mday)},
        {"$day_cn", chinese_number(t.tm_mday)},
        {"$day", day},
        {"$weekday_cn", kWeekdaysCn[t.tm_wday]},
        {"$weekday", std::to_string(t.tm_wday)},
        {"$fullhour", fullhour},
        {"$halfhour_cn", chinese_two_digits(half)},
        {"$fullhour_cn", chinese_two_digits(t.tm_hour)},
        {"$halfhour", halfhour},
        {"$ampm_cn", ampm_cn},
        {"$ampm", ampm},
        {"$minute_cn", chinese_two_digits(t.tm_min)},
        {"$minute", minute},
        {"$second_cn", chinese_two_digits(t.tm_sec)},
        {"$second", second},
    };
    for (const auto& var : vars) {
        raw = replace_all(raw, var.name, var.value);
    }
    return raw;
}

std::vector<std::string> CustomPhrases::builtin_date(std::time_t now) {
    std::tm t {};
    localtime_r(&now, &t);
    const int year = t.tm_year + 1900;
    const int month = t.tm_mon + 1;
    const int day = t.tm_mday;
    char ymd[32];
    std::snprintf(ymd, sizeof(ymd), "%04d%02d%02d", year, month, day);
    char dash[32], slash[32], dot[32];
    std::snprintf(dash, sizeof(dash), "%04d-%02d-%02d", year, month, day);
    std::snprintf(slash, sizeof(slash), "%04d/%02d/%02d", year, month, day);
    std::snprintf(dot, sizeof(dot), "%04d.%02d.%02d", year, month, day);
    const std::string cn = std::to_string(year) + "年" + std::to_string(month) +
                           "月" + std::to_string(day) + "日";
    const std::string cn_digits = chinese_digits(std::to_string(year)) + "年" +
                                  chinese_number(month) + "月" +
                                  chinese_number(day) + "日";
    return {cn, dash, slash, dot, ymd, cn_digits};
}

std::vector<std::string> CustomPhrases::builtin_time(std::time_t now) {
    std::tm t {};
    localtime_r(&now, &t);
    char hm[16], hms[16];
    std::snprintf(hm, sizeof(hm), "%02d:%02d", t.tm_hour, t.tm_min);
    std::snprintf(hms, sizeof(hms), "%02d:%02d:%02d", t.tm_hour, t.tm_min, t.tm_sec);
    const int half = t.tm_hour % 12 == 0 ? 12 : t.tm_hour % 12;
    const std::string ampm = t.tm_hour < 12 ? "上午" : "下午";
    char half_hm[24];
    std::snprintf(half_hm, sizeof(half_hm), "%s%d:%02d", ampm.c_str(), half, t.tm_min);
    std::string cn = ampm + chinese_number(half) + "点";
    const int minute = t.tm_min;
    if (minute == 0) {
        cn += "整";
    } else if (minute < 10) {
        cn += "零" + chinese_number(minute) + "分";
    } else {
        cn += chinese_number(minute) + "分";
    }
    if (t.tm_sec != 0) cn += chinese_number(t.tm_sec) + "秒";
    return {hm, hms, half_hm, cn};
}

std::vector<std::string> CustomPhrases::builtin_week(std::time_t now) {
    std::tm t {};
    localtime_r(&now, &t);
    const std::string w = kWeekdaysCn[t.tm_wday];
    return {"星期" + w, "周" + w, "礼拜" + w};
}

}  // namespace zhiyi
