// Copyright (c) 2026 Zhiyi IME Linux port contributors. GPL-3.0-only.
#include "dictionary.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <queue>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace zhiyi {
namespace {

int compare_code(const char* a, std::size_t alen, const std::string& b) {
    const std::size_t n = std::min(alen, b.size());
    const int cmp = std::memcmp(a, b.data(), n);
    if (cmp != 0) return cmp;
    if (alen < b.size()) return -1;
    if (alen > b.size()) return 1;
    return 0;
}

int compare_raw(const char* a, std::size_t alen, const char* b, std::size_t blen) {
    const std::size_t n = std::min(alen, blen);
    const int cmp = std::memcmp(a, b, n);
    if (cmp != 0) return cmp;
    if (alen < blen) return -1;
    if (alen > blen) return 1;
    return 0;
}

void* map_file(const std::string& path, std::size_t* size) {
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return nullptr;
    struct stat st {};
    if (::fstat(fd, &st) != 0 || st.st_size <= 0) {
        ::close(fd);
        return nullptr;
    }
    const std::size_t file_size = static_cast<std::size_t>(st.st_size);
    void* mapped = ::mmap(nullptr, file_size, PROT_READ, MAP_PRIVATE, fd, 0);
    ::close(fd);
    if (mapped == MAP_FAILED) return nullptr;
    ::madvise(mapped, file_size, MADV_WILLNEED);
    if (size) *size = file_size;
    return mapped;
}

struct ScoreGreater {
    bool operator()(const DictCandidate& a, const DictCandidate& b) const {
        return a.freq > b.freq;  // min-heap on frequency
    }
};

}  // namespace

Dictionary::~Dictionary() { close(); }

void Dictionary::close() {
    if (data_) {
        ::munmap(const_cast<char*>(data_), size_);
        data_ = nullptr;
    }
    entries_ = nullptr;
    strings_ = nullptr;
    count_ = 0;
    size_ = 0;
    strings_size_ = 0;
    close_short();
}

void Dictionary::close_short() {
    if (short_data_) {
        ::munmap(const_cast<char*>(short_data_), short_size_);
        short_data_ = nullptr;
    }
    short_entries_ = nullptr;
    short_postings_ = nullptr;
    short_strings_ = nullptr;
    short_size_ = 0;
    short_count_ = 0;
}

bool Dictionary::open(const std::string& path) {
    close();
    std::size_t file_size = 0;
    void* mapped = map_file(path, &file_size);
    if (!mapped) return false;
    if (file_size < sizeof(DictHeader)) {
        ::munmap(mapped, file_size);
        return false;
    }
    const auto* header = static_cast<const DictHeader*>(mapped);
    if (std::memcmp(header->magic, kDictMagic, sizeof(kDictMagic)) != 0 ||
        header->version != kDictVersion ||
        header->index_bytes != header->entry_count * sizeof(DictEntry) ||
        sizeof(DictHeader) + header->index_bytes + header->strings_bytes > file_size) {
        ::munmap(mapped, file_size);
        return false;
    }
    data_ = static_cast<const char*>(mapped);
    size_ = file_size;
    count_ = header->entry_count;
    strings_size_ = header->strings_bytes;
    entries_ = reinterpret_cast<const DictEntry*>(data_ + sizeof(DictHeader));
    strings_ = data_ + sizeof(DictHeader) + header->index_bytes;
    return true;
}

bool Dictionary::open_short(const std::string& path) {
    close_short();
    std::size_t file_size = 0;
    void* mapped = map_file(path, &file_size);
    if (!mapped) return false;
    if (file_size < sizeof(ShortHeader)) {
        ::munmap(mapped, file_size);
        return false;
    }
    const auto* header = static_cast<const ShortHeader*>(mapped);
    const std::uint64_t entries_end =
        static_cast<std::uint64_t>(header->entries_offset) +
        static_cast<std::uint64_t>(header->key_count) * sizeof(ShortEntry);
    const std::uint64_t postings_end =
        static_cast<std::uint64_t>(header->postings_offset) +
        static_cast<std::uint64_t>(header->posting_count) * sizeof(std::uint32_t);
    const std::uint64_t strings_end =
        static_cast<std::uint64_t>(header->strings_offset) + header->strings_bytes;
    if (std::memcmp(header->magic, kShortMagic, sizeof(kShortMagic)) != 0 ||
        header->version != kShortVersion || entries_end > file_size ||
        postings_end > file_size || strings_end > file_size) {
        ::munmap(mapped, file_size);
        return false;
    }
    short_data_ = static_cast<const char*>(mapped);
    short_size_ = file_size;
    short_count_ = header->key_count;
    short_entries_ = reinterpret_cast<const ShortEntry*>(short_data_ + header->entries_offset);
    short_postings_ = reinterpret_cast<const std::uint32_t*>(short_data_ +
                                                            header->postings_offset);
    short_strings_ = short_data_ + header->strings_offset;
    return true;
}

std::string Dictionary::code_at(const DictEntry& e) const {
    if (e.code_off + e.code_len > strings_size_) return {};
    return std::string(strings_ + e.code_off, e.code_len);
}

std::string Dictionary::text_at(const DictEntry& e) const {
    if (e.text_off + e.text_len > strings_size_) return {};
    return std::string(strings_ + e.text_off, e.text_len);
}

std::string Dictionary::syllables_at(const DictEntry& e) const {
    if (e.syllables_off + e.syllables_len > strings_size_) return {};
    return std::string(strings_ + e.syllables_off, e.syllables_len);
}

bool Dictionary::entry_at(const DictEntry& e, std::uint32_t index,
                          DictCandidate* out) const {
    if (out) {
        out->text = text_at(e);
        out->code = code_at(e);
        out->syllables = syllables_at(e);
        out->freq = e.freq;
        out->flags = e.flags;
        out->entry_index = index;
    }
    return true;
}

bool Dictionary::candidate_at(std::uint32_t index, DictCandidate* out) const {
    if (!is_open() || index >= count_ || !out) return false;
    return entry_at(entries_[index], index, out);
}

std::size_t Dictionary::lower_bound(const std::string& key) const {
    std::size_t lo = 0, hi = count_;
    while (lo < hi) {
        const std::size_t mid = lo + (hi - lo) / 2;
        const DictEntry& e = entries_[mid];
        if (compare_code(strings_ + e.code_off, e.code_len, key) < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

std::vector<DictCandidate> Dictionary::exact(const std::string& code,
                                             std::size_t limit) const {
    std::vector<DictCandidate> result;
    if (!is_open() || code.empty() || limit == 0) return result;
    std::size_t i = lower_bound(code);
    for (; i < count_ && result.size() < limit; ++i) {
        const DictEntry& e = entries_[i];
        if (code_at(e) != code) break;
        DictCandidate c;
        entry_at(e, static_cast<std::uint32_t>(i), &c);
        result.push_back(std::move(c));
    }
    return result;
}

bool Dictionary::has_code(const std::string& code) const {
    if (!is_open() || code.empty()) return false;
    const std::size_t i = lower_bound(code);
    return i < count_ && code_at(entries_[i]) == code;
}

std::vector<DictCandidate> Dictionary::prefix(const std::string& prefix,
                                              std::size_t limit) const {
    std::vector<DictCandidate> result;
    if (!is_open() || prefix.empty() || limit == 0) return result;
    const std::size_t start = lower_bound(prefix);
    std::priority_queue<DictCandidate, std::vector<DictCandidate>, ScoreGreater> heap;
    std::size_t scanned = 0;
    constexpr std::size_t kMaxScan = 40000;
    for (std::size_t i = start; i < count_ && scanned < kMaxScan; ++i, ++scanned) {
        const DictEntry& e = entries_[i];
        const std::string code = code_at(e);
        if (code.size() < prefix.size() ||
            code.compare(0, prefix.size(), prefix) != 0) {
            break;
        }
        if (heap.size() < limit) {
            DictCandidate c;
            entry_at(e, static_cast<std::uint32_t>(i), &c);
            heap.push(std::move(c));
        } else if (e.freq > heap.top().freq) {
            heap.pop();
            DictCandidate c;
            entry_at(e, static_cast<std::uint32_t>(i), &c);
            heap.push(std::move(c));
        }
    }
    result.reserve(heap.size());
    while (!heap.empty()) {
        result.push_back(heap.top());
        heap.pop();
    }
    std::sort(result.begin(), result.end(),
              [](const DictCandidate& a, const DictCandidate& b) {
                  if (a.freq != b.freq) return a.freq > b.freq;
                  return a.text < b.text;
              });
    return result;
}

std::vector<DictCandidate> Dictionary::short_lookup(const std::string& key,
                                                    std::size_t limit) const {
    std::vector<DictCandidate> result;
    if (!has_short() || !is_open() || key.empty() || limit == 0) return result;
    // Binary search the byte-wise sorted key table.
    std::size_t lo = 0, hi = short_count_;
    const char* key_data = key.data();
    const std::size_t key_len = key.size();
    while (lo < hi) {
        const std::size_t mid = lo + (hi - lo) / 2;
        const ShortEntry& e = short_entries_[mid];
        const int cmp = compare_raw(short_strings_ + e.key_off, e.key_len,
                                    key_data, key_len);
        if (cmp < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo >= short_count_) return result;
    const ShortEntry& e = short_entries_[lo];
    if (compare_raw(short_strings_ + e.key_off, e.key_len, key_data, key_len) != 0) {
        return result;
    }
    const std::uint32_t start = e.postings_off;
    for (std::uint32_t i = 0; i < e.count && result.size() < limit; ++i) {
        const std::uint32_t idx = short_postings_[start + i];
        DictCandidate c;
        if (!candidate_at(idx, &c)) continue;
        c.code = key;
        result.push_back(std::move(c));
    }
    return result;
}

}  // namespace zhiyi
