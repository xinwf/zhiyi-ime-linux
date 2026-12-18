// Copyright (c) 2026 Zhiyi IME Linux port contributors. GPL-3.0-only.
//
// On-disk format of the runtime dictionaries. Fixed-width little-endian PODs
// only: files are mmap'ed read-only and never byte-swapped, so the generator
// (scripts/build_dictionary.py) must run on a little-endian host.
#pragma once

#include <cstdint>

namespace zhiyi {

inline constexpr char kDictMagic[8] = {'Z', 'Y', 'D', 'I', 'C', 'T', '0', '2'};
inline constexpr std::uint32_t kDictVersion = 2;
inline constexpr std::uint16_t kEntryLetterWord = 1u << 0;

struct DictHeader {
    char magic[8];
    std::uint32_t version;
    std::uint32_t entry_count;
    std::uint32_t index_bytes;
    std::uint32_t strings_bytes;
    std::uint32_t reserved[2];
};

// Sorted by (code ascending, frequency descending). Entries sharing a code
// also share the same code_off/code_len, so code strings are stored once.
// `syllables` is the colon separated reading ("ni:hao", "u:pan").
struct DictEntry {
    std::uint32_t code_off;
    std::uint32_t text_off;
    std::uint32_t syllables_off;
    std::int32_t freq;
    std::uint16_t code_len;
    std::uint16_t text_len;
    std::uint16_t syllables_len;
    std::uint16_t flags;
};

// Short key index: abbreviation / mixed / prefix keys -> main dictionary entry
// indexes sorted by score. Keys are sorted byte-wise.
inline constexpr char kShortMagic[8] = {'Z', 'Y', 'S', 'H', 'O', 'R', 'T', '1'};
inline constexpr std::uint32_t kShortVersion = 1;

struct ShortHeader {
    char magic[8];
    std::uint32_t version;
    std::uint32_t key_count;
    std::uint32_t posting_count;
    std::uint32_t entries_offset;
    std::uint32_t postings_offset;
    std::uint32_t strings_offset;
    std::uint32_t strings_bytes;
};

struct ShortEntry {
    std::uint32_t key_off;
    std::uint32_t postings_off;
    std::uint16_t key_len;
    std::uint16_t count;
};

static_assert(sizeof(DictHeader) == 32, "DictHeader layout changed");
static_assert(sizeof(DictEntry) == 24, "DictEntry layout changed");
static_assert(sizeof(ShortHeader) == 36, "ShortHeader layout changed");
static_assert(sizeof(ShortEntry) == 12, "ShortEntry layout changed");

}  // namespace zhiyi
