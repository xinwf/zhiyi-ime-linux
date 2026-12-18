#!/usr/bin/env python3
"""Build the Linux runtime dictionaries from the upstream SQLite dictionary.

The upstream project (zhiyi_ime) ships `pinyin.dict.db.zip`, a SQLite
database with `dict(text, code, frequency, syllable_ids)` and a `spellings`
table.  The Windows build turns that into a set of binary indexes; this script
generates the Linux equivalents:

    zhiyi.dict.bin      full pinyin code -> entries, with syllable boundaries
    zhiyi.short.bin     abbreviation / mixed / prefix keys -> entry indexes
    zhiyi.syllables     newline separated legal syllables

All files use fixed-width little-endian POD records and are mmap'ed read-only
at runtime (see src/core/dict_format.h).
"""

import argparse
import functools
import json
import math
import os
import re
import sqlite3
import struct
import subprocess
import sys
import tempfile
import zipfile

DICT_MAGIC = b"ZYDICT02"
SHORT_MAGIC = b"ZYSHORT1"
STYLE = "<8sIIII2I"  # 32 bytes
HEADER_STRUCT = struct.Struct(STYLE)
# code_off, text_off, syllables_off, freq, code_len, text_len, syllables_len, flags
ENTRY_STRUCT = struct.Struct("<IIIiHHHH")
SHORT_HEADER_STRUCT = struct.Struct("<8sIIIIIII")  # 8s + 7 uint32 = 36 bytes
# key_off, postings_off, key_len, count
SHORT_ENTRY_STRUCT = struct.Struct("<IIHH")
FLAG_LETTER_WORD = 1
CODE_RE = re.compile(r"[^a-z]")
MAX_CANDIDATES_PER_KEY = 64
MAX_MATERIALIZED_PREFIX_LENGTH = 6
MAX_MIXED_KEY_LENGTH = 16

LOG_SCALE = 500_000
LOG_OFFSET = 7.0
COMPLETE_BASE = 60_000_000
COMPLETION_BASE = 45_000_000
EXTENSION_BASE = 30_000_000
MAX_LOG_SCORE = 14_999_999
ABBREVIATION_CREDIBILITY = -0.6931471805599453
COMPLETION_CREDIBILITY = -2.995732273553991


def load_sqlite(source, repair_script, skip_repair):
    """Return (db_path, tmpdir) for an extracted/copied source database."""
    if source.lower().endswith(".zip"):
        with zipfile.ZipFile(source) as archive:
            names = [n for n in archive.namelist() if n.endswith(".db")]
            if not names:
                raise SystemExit("no .db file inside %s" % source)
            tmpdir = tempfile.mkdtemp(prefix="zhiyi-dict-")
            target = os.path.join(tmpdir, "source.db")
            with open(target, "wb") as out:
                out.write(archive.read(names[0]))
    else:
        tmpdir = tempfile.mkdtemp(prefix="zhiyi-dict-")
        target = os.path.join(tmpdir, "source.db")
        with open(source, "rb") as src, open(target, "wb") as out:
            out.write(src.read())
    if not skip_repair and repair_script and os.path.isfile(repair_script):
        subprocess.run([sys.executable, repair_script, target], check=True)
    return target, tmpdir


def clean_code(raw):
    return CODE_RE.sub("", raw.lower())


def meaningful(text):
    """Drop empty strings, control characters and pure punctuation/emoji rows."""
    if not text:
        return False
    for ch in text:
        cp = ord(ch)
        if cp < 32 or cp == 127:
            return False
    return any(
        "\u4e00" <= ch <= "\u9fff" or (ch.isascii() and ch.isalnum())
        for ch in text
    )


def build_syllable_data(connection):
    rows = connection.execute(
        "SELECT DISTINCT syllable FROM spellings WHERE type = 0 AND syllable != ''"
    ).fetchall()
    syllables = sorted({r[0].lower() for r in rows if r[0].isalpha()})
    if len(syllables) < 100:
        syllables = sorted(set(DEFAULT_SYLLABLES))
    return syllables


DEFAULT_SYLLABLES = """
a ai an ang ao ba bai ban bang bao bei ben beng bi bian biao bie bin bing bo bu
ca cai can cang cao ce cen ceng cha chai chan chang chao che chen cheng chi chong
chou chu chua chuai chuan chuang chui chun chuo ci cong cou cu cuan cui cun cuo
da dai dan dang dao de dei den deng di dia dian diao die ding diu dong dou du duan
dui dun duo e en er fa fan fang fei fen feng fo fou fu ga gai gan gang gao ge gei
gen geng gong gou gu gua guai guan guang gui gun guo ha hai han hang hao he hei
hen heng hong hou hu hua huai huan huang hui hun huo ji jia jian jiang jiao jie
jin jing jiong jiu ju juan jue jun ka kai kan kang kao ke ken keng kong kou ku kua
kuai kuan kuang kui kun kuo la lai lan lang lao le lei leng li lia lian liang liao
lie lin ling liu long lou lu luan luo lun lv lve ma mai man mang mao me mei men
meng mi mian miao mie min ming miu mo mou mu na nai nan nang nao ne nei nen neng
ni nian niang niao nie nin ning niu nong nou nu nuan nuo nv nve o ou pa pai pan
pang pao pei pen peng pi pian piao pie pin ping po pou pu qi qia qian qiang qiao
qie qin qing qiong qiu qu quan que qun ran rang rao re ren reng ri rong rou ru
ruan rui run ruo sa sai san sang sao se sen seng sha shai shan shang shao she shei
shen sheng shi shou shu shua shuai shuan shuang shui shun shuo si song sou su suan
sui sun suo ta tai tan tang tao te teng ti tian tiao tie ting tong tou tu tuan tui
tun tuo wa wai wan wang wei wen weng wo wu xi xia xian xiang xiao xie xin xing
xiong xiu xu xuan xue xun ya yan yang yao ye yi yin ying yo yong you yu yuan yue
yun za zai zan zang zao ze zei zen zeng zha zhai zhan zhang zhao zhe zhei zhen
zheng zhi zhong zhou zhu zhua zhuai zhuan zhuang zhui zhun zhuo zi zong zou zu
zuan zui zun zuo
""".split()


@functools.lru_cache(maxsize=200000)
def split_syllables(code, syllable_tuple):
    """Longest-match segmentation, used only when syllable_ids is unusable."""
    max_len = max(len(s) for s in syllable_tuple)
    syllables = set(syllable_tuple)
    n = len(code)
    dp = [None] * (n + 1)
    dp[0] = []
    for i in range(n):
        if dp[i] is None:
            continue
        for size in range(min(max_len, n - i), 0, -1):
            piece = code[i:i + size]
            if piece in syllables:
                if dp[i + size] is None:
                    dp[i + size] = dp[i] + [piece]
                break
    return dp[n] if dp[n] else []


def load_extra_tsv(path, kind):
    """Read additions/letter words: text<TAB>syllables<TAB>weight."""
    rows = {}
    if not path or not os.path.isfile(path):
        return rows
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.rstrip("\r\n")
            if not line or line.startswith("#"):
                continue
            fields = line.split("\t")
            if len(fields) < 3:
                continue
            text, syllables, weight = fields[0], fields[1], fields[2]
            parts = [p for p in syllables.split(":") if p]
            if not text or not parts:
                continue
            try:
                freq = int(weight)
            except ValueError:
                continue
            rows[(pure_code(parts), text)] = (freq, ":".join(parts), kind)
    return rows


def pure_code(parts):
    return "".join(parts)


def collect(connection, min_frequency, syllable_tuple, additions, letter_words, progress):
    entries = {}  # (code, text) -> [freq, syllables, flags]
    cursor = connection.execute(
        "SELECT text, code, frequency, syllable_ids FROM dict"
    )
    for index, (text, raw_code, frequency, syllable_ids) in enumerate(cursor):
        if progress and index % 500000 == 0:
            print("  scanned %d rows..." % index, file=sys.stderr)
        code = clean_code(raw_code or "")
        if not code or not meaningful(text):
            continue
        parts = [p for p in (syllable_ids or "").split(":") if p]
        if not parts or "".join(parts) != code:
            parts = split_syllables(code, syllable_tuple)
        if not parts or "".join(parts) != code:
            continue
        single = len(text) == 1
        freq = int(frequency or 0)
        if not single and freq < min_frequency:
            continue
        key = (code, text)
        old = entries.get(key)
        if old is None or freq > old[0]:
            entries[key] = [freq, ":".join(parts), 0]

    for extra in (additions, letter_words):
        for (code, text), (freq, syllables, flags) in extra.items():
            if not meaningful(text):
                continue
            key = (code, text)
            old = entries.get(key)
            if old is None:
                entries[key] = [freq, syllables, flags]
            else:
                old[0] = max(old[0], freq)
                old[1] = syllables
                old[2] |= flags
    return entries


def write_dict(path, entries, label):
    """Write main dictionary sorted by (code ascending, frequency desc)."""
    ordered = sorted(
        ((code, -freq, text, syllables, flags)
         for (code, text), (freq, syllables, flags) in entries.items()),
        key=lambda row: (row[0], row[1], row[2]),
    )
    blob = bytearray()
    records = []
    codes = {}
    prev_code = None
    prev_code_off = 0
    prev_code_len = 0
    for code, _neg, text, syllables, flags in ordered:
        if code == prev_code:
            code_off, code_len = prev_code_off, prev_code_len
        else:
            code_bytes = code.encode("utf-8")
            if len(code_bytes) > 65535:
                continue
            code_off = len(blob)
            blob.extend(code_bytes)
            prev_code, prev_code_off, prev_code_len = code, code_off, len(code_bytes)
            code_len = len(code_bytes)
        text_bytes = text.encode("utf-8")
        syl_bytes = syllables.encode("utf-8")
        if len(text_bytes) > 65535 or len(syl_bytes) > 65535:
            continue
        text_off = len(blob)
        blob.extend(text_bytes)
        syl_off = len(blob)
        blob.extend(syl_bytes)
        freq = -_neg
        records.append(
            ENTRY_STRUCT.pack(
                code_off, text_off, syl_off, freq,
                code_len, len(text_bytes), len(syl_bytes), flags,
            )
        )
    header = HEADER_STRUCT.pack(
        DICT_MAGIC, 2, len(records), len(records) * ENTRY_STRUCT.size,
        len(blob), 0, 0,
    )
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    with open(path, "wb") as out:
        out.write(header)
        out.writelines(records)
        out.write(blob)
    print("  %-24s %8d entries  %6.1f MiB" % (
        label, len(records),
        (len(header) + len(records) * ENTRY_STRUCT.size + len(blob)) / 1048576.0,
    ), file=sys.stderr)
    return ordered, records


def key_quality(key, syllables):
    if not key or not syllables:
        return None
    best = None
    n = len(syllables)
    frontier = {(0, 0, False): 0.0}
    while frontier:
        nxt = {}
        for (i, p, cut), cred in frontier.items():
            if p == len(key):
                if i > 0:
                    cand = (i == n, not cut, cred)
                    if best is None or cand > best:
                        best = cand
                continue
            if i == n:
                continue
            s = syllables[i]
            steps = []
            if len(s) == 1:
                if key[p] == s:
                    steps.append((p + 1, ABBREVIATION_CREDIBILITY, False))
            elif key.startswith(s, p):
                steps.append((p + len(s), 0.0, False))
            initials = [s[:2]] if s[:2] in ("zh", "ch", "sh") else []
            initials.append(s[0])
            for ini in initials:
                if len(ini) < len(s) and key.startswith(ini, p):
                    steps.append((p + len(ini), ABBREVIATION_CREDIBILITY, False))
            rest = len(key) - p
            if 0 < rest < len(s) and s.startswith(key[p:]) and key[p:] not in initials:
                steps.append((len(key), COMPLETION_CREDIBILITY, True))
            for q, c, unfinished in steps:
                state = (i + 1, q, unfinished)
                if state not in nxt or nxt[state] < cred + c:
                    nxt[state] = cred + c
        frontier = nxt
    if best is None:
        return None
    return best[0], best[1], best[2]


def _generate_mixed(syllables):
    n = len(syllables)
    if n <= 1:
        return []
    results = set()
    enhanced = "".join(s[:2] if s[:2] in ("zh", "ch", "sh") else s[0] for s in syllables)
    results.add(enhanced)
    if n >= 5:
        results.add("".join(s[0] for s in syllables))
    rest_first = "".join(s[0] for s in syllables[1:])
    results.add(syllables[0] + rest_first)
    rest_first_from_3 = "".join(s[0] for s in syllables[2:])
    if n >= 3:
        results.add(syllables[0] + syllables[1] + rest_first_from_3)
    results.add(syllables[0][0] + syllables[1] + rest_first_from_3)
    if len(syllables[0]) >= 2:
        results.add(syllables[0][:2] + rest_first)
    exact = "".join(syllables)
    results.discard(exact)
    results.discard("")
    return sorted(results)


def generate_keys(syllables):
    """Keys beyond the exact full code: abbr, mixed, and their prefixes."""
    if not syllables:
        return []
    n = len(syllables)
    exact = "".join(syllables)
    keys = set()
    abbr = "".join(s[0] for s in syllables)
    if abbr != exact and len(abbr) >= 2:
        keys.add(abbr)
    if n > 1:
        for m in _generate_mixed(syllables)[:8]:
            if m != exact and 1 < len(m) <= MAX_MIXED_KEY_LENGTH:
                keys.add(m)
    if len(syllables) >= 2 and syllables[-1] == "er":
        for key in list(keys):
            if key.endswith("er") and len(key) > 2:
                keys.add(key[:-2] + "r")
    out = set(keys)
    for key in keys:
        for plen in range(1, min(len(key), MAX_MATERIALIZED_PREFIX_LENGTH) + 1):
            if plen < len(key):
                out.add(key[:plen])
    return sorted(out)


def key_score(key, syllables, frequency):
    quality = key_quality(key, syllables)
    if quality is None:
        return None
    complete, unfinished, credibility = quality
    if not complete:
        base = EXTENSION_BASE
    elif unfinished:
        base = COMPLETION_BASE
    else:
        base = COMPLETE_BASE
    log_score = round(
        LOG_SCALE * (math.log(max(frequency, 0) + 1) + credibility + LOG_OFFSET)
    )
    return base + min(max(log_score, 0), MAX_LOG_SCORE)


def build_short_entries(ordered, min_index_frequency):
    """Generate short-index postings for common words referencing main entry index."""
    key_map = {}
    for index, (code, neg_freq, text, syllables_str, flags) in enumerate(ordered):
        if flags & FLAG_LETTER_WORD:
            continue
        freq = -neg_freq
        if len(text) > 1 and freq < min_index_frequency:
            continue
        syllables = syllables_str.split(":")
        if not syllables or not all(syllables):
            continue
        for key in generate_keys(syllables):
            if not key:
                continue
            score = key_score(key, syllables, freq)
            if score is None:
                score = freq
            bucket = key_map.setdefault(key, {})
            old = bucket.get(text)
            if old is None or score > old[0]:
                bucket[text] = (score, index, freq)
    keys = {}
    total = 0
    for key, bucket in key_map.items():
        values = sorted(bucket.values(), key=lambda v: (-v[0], -v[2]))[:MAX_CANDIDATES_PER_KEY]
        keys[key] = [v[1] for v in values]
        total += len(values)
    print("  short index: %d keys, %d postings" % (len(keys), total), file=sys.stderr)
    return keys


def write_short(path, keys):
    blob = bytearray()
    entries = []
    postings = []
    sorted_keys = sorted(keys.keys())
    key_blob = bytearray()
    for key in sorted_keys:
        key_bytes = key.encode("utf-8")
        if len(key_bytes) > 65535:
            continue
        key_off = len(key_blob)
        key_blob.extend(key_bytes)
        posting_off = len(postings)
        for idx in keys[key]:
            postings.append(idx)
        entries.append(
            SHORT_ENTRY_STRUCT.pack(key_off, posting_off, len(key_bytes), len(keys[key]))
        )
    entries_offset = SHORT_HEADER_STRUCT.size
    postings_offset = entries_offset + len(entries) * SHORT_ENTRY_STRUCT.size
    strings_offset = postings_offset + len(postings) * 4
    header = SHORT_HEADER_STRUCT.pack(
        SHORT_MAGIC, 1, len(entries), len(postings),
        entries_offset, postings_offset, strings_offset, len(key_blob),
    )
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    with open(path, "wb") as out:
        out.write(header)
        out.write(b"".join(entries))
        out.write(struct.pack("<%dI" % len(postings), *postings))
        out.write(key_blob)
    print("  %-24s %8d keys, %8d postings  %6.1f MiB" % (
        os.path.basename(path), len(entries), len(postings),
        (strings_offset + len(key_blob)) / 1048576.0,
    ), file=sys.stderr)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", required=True,
                        help="pinyin.dict.db.zip or an extracted .db")
    parser.add_argument("--output-dir", required=True)
    parser.add_argument("--additions", default="",
                        help="pinyin_additions.tsv")
    parser.add_argument("--letter-words", default="",
                        help="pinyin_letter_words.tsv")
    parser.add_argument("--repair-script", default="",
                        help="repair_pinyin_dictionary.py to fix syllable_ids")
    parser.add_argument("--skip-repair", action="store_true")
    parser.add_argument("--min-frequency", type=int, default=100,
                        help="keep multi-character words at/above this weight")
    parser.add_argument("--short-min-frequency", type=int, default=1000,
                        help="minimum frequency for an entry to enter the short index")
    parser.add_argument("--quiet", action="store_true")
    args = parser.parse_args()

    db_path, tmpdir = load_sqlite(args.source, args.repair_script, args.skip_repair)
    try:
        connection = sqlite3.connect(db_path)
        syllables = build_syllable_data(connection)
        print("legal syllables: %d" % len(syllables), file=sys.stderr)
        syllable_tuple = tuple(syllables)
        additions = load_extra_tsv(args.additions, 0)
        letter_words = load_extra_tsv(args.letter_words, FLAG_LETTER_WORD)
        entries = collect(connection, args.min_frequency, syllable_tuple,
                          additions, letter_words, not args.quiet)
        connection.close()

        out = args.output_dir
        ordered, _records = write_dict(os.path.join(out, "zhiyi.dict.bin"),
                                       entries, "zhiyi.dict.bin")
        keys = build_short_entries(ordered, args.short_min_frequency)
        write_short(os.path.join(out, "zhiyi.short.bin"), keys)
        with open(os.path.join(out, "zhiyi.syllables"), "w", encoding="utf-8") as f:
            f.write("\n".join(syllables) + "\n")
        print("dictionaries written to %s" % out, file=sys.stderr)
    finally:
        if tmpdir:
            import shutil
            shutil.rmtree(tmpdir, ignore_errors=True)


if __name__ == "__main__":
    main()
