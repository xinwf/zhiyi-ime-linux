// Copyright (c) 2026 Zhiyi IME Linux port contributors. GPL-3.0-only.
//
// Headless tests for the batch 1-3 engine features that need more than the
// query tool's key replay: user dictionary APIs, learning undo, sensitive
// fields, next-word prediction, learning-mode glossaries, custom phrases and
// custom punctuation.
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <unistd.h>

#include "core/engine.h"

#ifndef ZHIYI_TEST_DATA_DIR
#define ZHIYI_TEST_DATA_DIR "."
#endif

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void check(bool condition, const std::string& what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << "\n";
        ++g_failures;
    } else {
        std::cout << "ok: " << what << "\n";
    }
}

std::string read_file(const fs::path& path) {
    std::ifstream in(path);
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

zhiyi::Key key_char(char ch) {
    zhiyi::Key key;
    if (ch >= '0' && ch <= '9') {
        key.kind = zhiyi::KeyKind::kDigit;
        key.ch = ch;
    } else {
        key.kind = zhiyi::KeyKind::kChar;
        key.ch = ch;
    }
    return key;
}

zhiyi::Key key_special(zhiyi::KeyKind kind) {
    zhiyi::Key key;
    key.kind = kind;
    return key;
}

struct Session {
    zhiyi::Engine engine;
    std::string commits;
    bool sensitive = false;

    void type(const std::string& text) {
        for (char ch : text) {
            zhiyi::Key key = key_char(ch);
            key.sensitive = sensitive;
            commits += engine.process(key).commit;
        }
    }
    void press(const zhiyi::Key& key) {
        zhiyi::Key copy = key;
        copy.sensitive = sensitive;
        commits += engine.process(copy).commit;
    }
    void press(zhiyi::KeyKind kind) { press(key_special(kind)); }
};

}  // namespace

int main() {
    char templ[] = "/tmp/zhiyi-feature-test-XXXXXX";
    char* dir = ::mkdtemp(templ);
    if (!dir) return 2;
    const fs::path root(dir);
    const fs::path data = root / "data";
    const fs::path user = root / "user";
    const fs::path config_home = root / "config";
    fs::create_directories(data / "schemas");
    fs::create_directories(data / "glossary");
    fs::create_directories(user / "phrases");
    fs::create_directories(config_home / "zhiyi");

    for (const char* name : {"zhiyi.dict.bin", "zhiyi.short.bin", "zhiyi.syllables",
                             "punctuation.json", "symbols.json", "english.words.tsv",
                             "uv_chars.tsv"}) {
        fs::create_symlink(fs::path(ZHIYI_TEST_DATA_DIR) / name, data / name);
    }
    for (const auto& entry : fs::directory_iterator(fs::path(ZHIYI_TEST_DATA_DIR) / "schemas")) {
        fs::create_symlink(entry.path(), data / "schemas" / entry.path().filename());
    }
    {
        std::ofstream out(data / "next_words.tsv");
        out << "你好\t世界\t10\n世界\t和平\t10\n";
    }
    {
        std::ofstream out(data / "glossary" / "zh-en.tsv");
        out << "你好\thello\n";
    }
    {
        std::ofstream out(config_home / "zhiyi" / "config.json");
        out << "{\"learning_chinese_target\":\"en\",\"learning_english_target\":\"zh\","
               "\"next_words\":true,\"auto_space\":true}\n";
    }
    {
        std::ofstream out(user / "phrases" / "phrases.ini");
        out << "dh,1=13800138000\n";
    }
    {
        std::ofstream out(user / "punctuation.json");
        out << "{\"half_shape\":{\"~\":{\"commit\":\"≈\"}}}\n";
    }
    ::setenv("XDG_CONFIG_HOME", config_home.c_str(), 1);
    ::setenv("XDG_DATA_HOME", (root / "xdg-data").c_str(), 1);

    zhiyi::Engine engine;
    check(engine.initialize(data.string(), user.string()), "engine initializes");
    check(engine.has_next_word_data(), "next_words.tsv loaded");
    check(engine.has_glossary(), "glossary packs loaded");
    check(engine.has_phrases(), "phrases loaded");
    check(engine.has_punctuation(), "punctuation loaded");

    // ---- custom phrases & custom punctuation ----
    {
        Session s;
        s.engine.initialize(data.string(), user.string());
        s.type("dh");
        auto visible = s.engine.visible_candidates();
        check(!visible.empty() && visible[0].text == "13800138000",
              "custom phrase placed at position 1");
        s.press(zhiyi::KeyKind::kSpace);
        check(s.commits == "13800138000", "custom phrase commits in full");
        s.engine.reset();
        s.commits.clear();
        s.type("~");
        check(s.commits == "≈", "user punctuation override works");
    }

    // ---- learning mode glossary + next words ----
    {
        zhiyi::Engine e;
        e.initialize(data.string(), user.string());
        const std::string typed = "nihao";
        for (char ch : typed) e.process(key_char(ch));
        auto visible = e.visible_candidates();
        check(!visible.empty() && visible[0].text == "你好", "nihao first candidate is 你好");
        check(!visible.empty() && visible[0].translation == "hello",
              "glossary translation attached to candidate");
        zhiyi::Key ctrl_digit = key_char('1');
        ctrl_digit.ctrl = true;
        const auto translated = e.process(ctrl_digit);
        check(translated.commit == "hello", "Ctrl+digit commits the translation");

        // Choose 你好 normally, then use the next-word panel.
        e.reset();
        for (char ch : typed) e.process(key_char(ch));
        auto chosen = e.process(key_special(zhiyi::KeyKind::kSpace));
        check(chosen.commit == "你好", "space commits 你好");
        check(e.has_next_words(), "next-word panel activates");
        visible = e.visible_candidates();
        check(!visible.empty() && visible[0].text == "世界",
              "next word prediction is 世界");
        e.process(key_special(zhiyi::KeyKind::kRight));
        auto next = e.process(key_special(zhiyi::KeyKind::kSpace));
        check(next.commit == "世界", "arrow highlight + space commits next word");
    }

    // ---- user dictionary add / manual order / import-export ----
    {
        zhiyi::Engine e;
        e.initialize(data.string(), user.string());
        check(e.add_user_word("测试词", "ceshici", 100000), "add user word");
        for (char ch : std::string("ceshici")) e.process(key_char(ch));
        auto chosen = e.process(key_special(zhiyi::KeyKind::kSpace));
        check(chosen.commit == "测试词", "user word candidate commits");
        const fs::path exported = root / "words.tsv";
        check(e.export_user_words(exported.string()), "export user words");
        check(e.remove_user_word("测试词"), "remove user word");
        check(e.user_words().empty(), "user words empty after remove");
        check(e.import_user_words(exported.string()), "import user words");
        check(e.user_words().size() == 1, "user word imported back");

        e.clear_learning();
        e.set_manual_order("nihao", {"拟好", "你好"});
        e.reset();
        for (char ch : std::string("nihao")) e.process(key_char(ch));
        auto visible = e.visible_candidates();
        check(!visible.empty() && visible[0].text == "拟好",
              "manual candidate order puts 拟好 first");
        e.set_manual_order("nihao", {});
    }

    // ---- learning undo on Backspace and sensitive fields ----
    {
        zhiyi::Engine e;
        e.initialize(data.string(), (root / "user2").string());
        e.clear_learning();
        for (char ch : std::string("nihao")) e.process(key_char(ch));
        auto chosen = e.process(key_char('1'));
        check(chosen.commit == "你好", "digit selects 你好");
        e.save();
        const std::string learned = read_file(root / "user2" / "user.tsv");
        check(learned.find("你好\t1") != std::string::npos, "learning persisted");
        const auto undo = e.process(key_special(zhiyi::KeyKind::kBackspace));
        check(!undo.consumed, "undo-learning Backspace is passed to the app");
        e.save();
        const std::string after_undo = read_file(root / "user2" / "user.tsv");
        check(after_undo.find("你好") == std::string::npos,
              "Backspace undoes the just-recorded learning");

        // Sensitive field: no learning recorded.
        e.clear_learning();
        for (char ch : std::string("nihao")) {
            zhiyi::Key key = key_char(ch);
            key.sensitive = true;
            e.process(key);
        }
        zhiyi::Key sensitive_digit = key_char('1');
        sensitive_digit.sensitive = true;
        e.process(sensitive_digit);
        e.save();
        check(read_file(root / "user2" / "user.tsv").find("你好") == std::string::npos,
              "sensitive key does not learn");
    }

    // ---- misc mode checks ----
    {
        zhiyi::Engine e;
        e.initialize(data.string(), user.string());
        // U / V mode basics via the public API.
        e.reset();
        for (char ch : std::string("uspnp")) e.process(key_char(ch));
        auto chosen = e.process(key_char('1'));
        check(chosen.commit == "少", "U mode stroke query (uspnp -> 少)");
        e.reset();
        for (char ch : std::string("v123")) e.process(key_char(ch));
        chosen = e.process(key_char('a'));
        check(chosen.commit == "一百二十三", "V mode letter label chooses first candidate");
        e.reset();
        e.process(key_char('/'));
        for (char ch : std::string("bq")) e.process(key_char(ch));
        chosen = e.process(key_char('1'));
        check(chosen.commit == "😀", "symbol menu /bq commits emoji");
    }

    if (g_failures == 0) {
        std::cout << "ALL FEATURE TESTS PASSED\n";
        return 0;
    }
    std::cerr << g_failures << " feature test(s) failed\n";
    return 1;
}
