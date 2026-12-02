#include "runtime/ui/TextEditModel.h"
#include "runtime/ui/UnicodeText.h"

#include <iostream>
#include <fstream>
#include <limits>
#include <random>
#include <sstream>
#include <string>
#include <vector>

using namespace sentwin::runtime::ui;
namespace {
int failures = 0;
void check(bool condition, const char* message) {
    if (!condition) { ++failures; std::cerr << message << '\n'; }
}
std::string utf8(std::u8string_view text) {
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}
void check_invariants(const TextEditModel& model, std::size_t limit) {
    const auto boundaries = grapheme_boundaries(model.text());
    check(boundaries && boundaries->size() == model.length() + 1, "Invalid boundary cache");
    check(model.selection().anchor <= model.length() && model.selection().caret <= model.length(),
        "Selection outside grapheme boundaries");
    check(model.length() <= limit, "Exceeded grapheme limit");
}

void append_scalar(std::string& text, unsigned cp) {
    if (cp < 0x80) text.push_back(static_cast<char>(cp));
    else if (cp < 0x800) {
        text.push_back(static_cast<char>(0xc0 | (cp >> 6)));
        text.push_back(static_cast<char>(0x80 | (cp & 63)));
    } else if (cp < 0x10000) {
        text.push_back(static_cast<char>(0xe0 | (cp >> 12)));
        text.push_back(static_cast<char>(0x80 | ((cp >> 6) & 63)));
        text.push_back(static_cast<char>(0x80 | (cp & 63)));
    } else {
        text.push_back(static_cast<char>(0xf0 | (cp >> 18)));
        text.push_back(static_cast<char>(0x80 | ((cp >> 12) & 63)));
        text.push_back(static_cast<char>(0x80 | ((cp >> 6) & 63)));
        text.push_back(static_cast<char>(0x80 | (cp & 63)));
    }
}

void conformance() {
    std::ifstream file(SENTWIN_GRAPHEME_TEST_DATA);
    check(file.good(), "Missing official Unicode grapheme test data");
    std::size_t count = 0;
    std::string line;
    while (std::getline(file, line)) {
        line = line.substr(0, line.find('#'));
        std::istringstream tokens(line);
        std::string token, text;
        std::vector<std::size_t> expected;
        while (tokens >> token) {
            if (token == "\xc3\xb7") expected.push_back(text.size()); // division sign = boundary
            else if (token != "\xc3\x97") append_scalar(text, std::stoul(token, nullptr, 16));
        }
        if (expected.empty()) continue;
        ++count;
        if (grapheme_boundaries(text) != expected) {
            ++failures;
            std::cerr << "Unicode conformance case " << count << " failed\n";
        }
    }
    check(count > 700, "Incomplete Unicode conformance data");
    std::cout << "Unicode 17.0.0 conformance cases: " << count << '\n';
}
}

int main() {
    conformance();
    check(text_unicode_library_version() == "2.11.0", "Unexpected utf8proc version");
    check(text_unicode_version() == "17.0.0", "Unexpected Unicode version");
    check(grapheme_boundaries("") == std::vector<std::size_t>{0}, "Empty boundaries");
    TextEditModel model;
    check(model.set_text(utf8(u8"A中B文")).changed() && model.length() == 4, "Mixed text length");
    model.home(); model.move_right();
    check(model.insert_committed(utf8(u8"你好")).changed() && model.text() == utf8(u8"A你好中B文"), "Insertion");
    check(model.backspace().changed() && model.text() == utf8(u8"A你中B文"), "Backspace multibyte");
    check(model.delete_forward().changed() && model.text() == utf8(u8"A你B文"), "Delete multibyte");
    model.select(3, 1);
    check(model.copy() == utf8(u8"你B"), "Reverse selection copy");
    check(model.paste(utf8(u8"界")).changed() && model.text() == utf8(u8"A界文"), "Selection replacement");
    model.home(); model.end(true);
    check(model.selection() == TextSelection{0, 3}, "Shift End");
    model.home(true);
    check(model.selection() == TextSelection{0, 0}, "Shift Home anchor");
    model.end(); model.move_left(true); model.move_left(true);
    check(model.copy() == utf8(u8"界文"), "Shift left");
    model.move_right();
    check(model.selection() == TextSelection{3, 3}, "Right collapses selection");
    model.select(1, 3); model.move_left();
    check(model.selection() == TextSelection{1, 1}, "Left collapses selection");
    model.select_all();
    const auto cut = model.cut();
    check(cut.edit.changed() && cut.clipboard_text == utf8(u8"A界文") && model.text().empty(), "Cut intent");
    check(model.backspace().status == TextEditStatus::NoChange &&
        model.delete_forward().status == TextEditStatus::NoChange, "Empty delete no-op");
    model.move_left(); model.move_right();
    model.select(std::numeric_limits<std::size_t>::max(), 999);
    check(model.selection() == TextSelection{}, "Selection clamps");

    // Combining accents, skin tone, ZWJ family/profession, RI flag, keycap,
    // CRLF, Hangul jamo and Indic conjunct. Every case is one extended cluster.
    const std::vector<std::string> clusters = {
        utf8(u8"e\u0301"), utf8(u8"中"), utf8(u8"😀"), utf8(u8"👍🏽"),
        utf8(u8"👨‍👩‍👧‍👦"), utf8(u8"👩🏽‍💻"), utf8(u8"🇨🇳"), utf8(u8"1️⃣"),
        "\r\n", utf8(u8"\u1100\u1161\u11a8"), utf8(u8"\u0915\u094d\u0937")};
    for (const auto& cluster : clusters) {
        const auto bounds = grapheme_boundaries(cluster);
        check(bounds && bounds->size() == 2 && bounds->back() == cluster.size(), "Cluster segmentation");
        if (cluster == "\r\n") continue; // Model normalizes line breaks.
        model.set_text("x" + cluster + "y");
        check(model.length() == 3, "Model cluster count");
        model.select(2, 2); model.backspace();
        check(model.text() == "xy", "Backspace split grapheme");
        model.set_text("x" + cluster + "y"); model.select(1, 1); model.delete_forward();
        check(model.text() == "xy", "Forward delete split grapheme");
        model.set_text(cluster); model.select_all();
        check(model.copy() == cluster, "Cluster copy");
    }
    check(grapheme_boundaries(utf8(u8"🇨🇳🇺🇸🇯"))->size() == 4, "Regional indicator parity");

    TextEditModel limited({true, 3});
    auto result = limited.set_text(utf8(u8"A中😀Z"));
    check(result.changed() && result.truncated && limited.text() == utf8(u8"A中😀"), "Set length truncation");
    limited.select(1, 2);
    result = limited.paste(utf8(u8"👨‍👩‍👧‍👦XY"));
    check(result.truncated && limited.text() == utf8(u8"A👨‍👩‍👧‍👦😀"), "Paste prefix preserves suffix");
    limited.end();
    result = limited.insert_committed("z");
    check(result.status == TextEditStatus::NoChange && result.truncated, "Full field no-op");
    TextEditModel one({true, 1});
    one.set_text("e");
    check(one.insert_committed(utf8(u8"\u0301")).changed() && one.length() == 1, "Context merge at limit");
    one.set_text(utf8(u8"👩"));
    check(one.insert_committed(utf8(u8"‍💻")).changed() && one.length() == 1, "ZWJ merge at limit");
    one.home(); one.delete_forward();
    check(one.text().empty(), "Delete merged cluster");
    one.set_text(utf8(u8"\u0301"));
    one.home(); one.insert_committed("e");
    check(one.text() == utf8(u8"e\u0301") && one.selection() == TextSelection{1, 1},
        "Caret must snap out of a merged suffix cluster");
    model.set_text("x"); model.select_all();
    check(model.insert_committed(model.text()).status == TextEditStatus::NoChange && model.text() == "x",
        "Self-aliasing input");
    TextEditModel zero({true, 0});
    check(zero.paste("a").truncated && zero.text().empty(), "Zero limit");

    model.set_text("a\r\nb\nc\rd" + utf8(u8"\u0085\u2028\u2029"));
    check(model.text() == "abcd", "Single line newline policy");
    TextEditModel multiline({false, 20});
    multiline.set_text("a\r\nb\rc");
    check(multiline.text() == "a\nb\nc", "CRLF normalization");

    model.set_text("safe"); model.select(1, 3);
    model.update_composition(utf8(u8"拼音"), 1);
    const auto original_selection = model.selection();
    const auto original_composition = *model.composition();
    const std::vector<std::string> invalid = {"\x80", "\xc0\xaf", "\xe4\xb8", "\xed\xa0\x80", "\xf4\x90\x80\x80"};
    for (const auto& input : invalid) {
        check(!grapheme_boundaries(input), "Accepted invalid UTF-8");
        check(model.paste(input).status == TextEditStatus::InvalidUtf8, "Invalid paste status");
        check(model.set_text(input).status == TextEditStatus::InvalidUtf8, "Invalid set status");
        check(model.update_composition(input, 0).status == TextEditStatus::InvalidUtf8, "Invalid preedit status");
        check(model.text() == "safe" && model.selection() == original_selection &&
            model.composition() == original_composition, "Invalid input mutated model");
    }
    check(model.paste(std::string("a\0b", 3)).status == TextEditStatus::InvalidText, "NUL policy");
    check(model.paste(std::string(TextEditModel::max_utf8_bytes + 1, 'a')).status ==
        TextEditStatus::CapacityExceeded, "Resource cap");
    model.cancel_composition();
    check(model.text() == "safe" && model.selection() == original_selection && !model.composition(), "Cancel preedit mutated committed text");
    check(model.commit_composition().status == TextEditStatus::NoChange, "Absent commit");
    model.update_composition(utf8(u8"中\n文"), 999);
    check(model.text() == "safe" && model.composition()->text == utf8(u8"中文") &&
        model.composition()->caret == 2, "Preedit separate and clamped");
    check(model.commit_composition().changed() && model.text() == utf8(u8"s中文e") && !model.composition(), "Composition replacement commit");
    limited.select_all(); limited.update_composition(utf8(u8"甲乙丙丁"), 4);
    check(limited.commit_composition().truncated && limited.text() == utf8(u8"甲乙丙"), "IME commit length");
    model.update_composition("pending", 1); model.move_left();
    check(!model.composition(), "Movement cancels composition");
    model.select_all();
    model.set_read_only(true);
    const auto before = model.text();
    check(model.set_text("bad").status == TextEditStatus::ReadOnly &&
        model.paste("bad").status == TextEditStatus::ReadOnly &&
        model.backspace().status == TextEditStatus::ReadOnly &&
        model.delete_forward().status == TextEditStatus::ReadOnly &&
        model.cut().clipboard_text.empty() &&
        model.update_composition("bad", 0).status == TextEditStatus::ReadOnly &&
        model.text() == before && model.copy() == before, "Read-only contract");
    model.set_read_only(false);
    check(model.set_text(before).status == TextEditStatus::NoChange, "Same value no-change");
    model.update_composition("pending", 0); model.set_read_only(true);
    check(!model.composition() && model.commit_composition().status == TextEditStatus::ReadOnly,
        "Read-only transition cancels composition");

    // Deterministic operation sequences exercise boundary and capacity invariants.
    std::mt19937 random(20261023);
    TextEditModel fuzz({true, 16});
    for (int step = 0; step < 4000; ++step) {
        const auto pos = [&] { return random() % (fuzz.length() + 2); };
        switch (random() % 8) {
        case 0: fuzz.select(pos(), pos()); break;
        case 1: fuzz.paste(clusters[random() % clusters.size()]); break;
        case 2: fuzz.backspace(); break;
        case 3: fuzz.delete_forward(); break;
        case 4: fuzz.move_left((random() & 1) != 0); break;
        case 5: fuzz.move_right((random() & 1) != 0); break;
        case 6: fuzz.update_composition(clusters[random() % clusters.size()], pos()); fuzz.commit_composition(); break;
        case 7: fuzz.select_all(); fuzz.cut(); break;
        }
        check_invariants(fuzz, 16);
    }
    std::cout << "Text editing: " << failures << " failures; utf8proc " << text_unicode_library_version()
              << ", Unicode " << text_unicode_version() << '\n';
    return failures ? 1 : 0;
}
