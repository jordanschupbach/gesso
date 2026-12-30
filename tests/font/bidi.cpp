// Checks the order of text that runs both ways with the tests of the Unicode standard, the
// files BidiTest.txt and BidiCharacterTest.txt in the given folder.
#include "font/bidi.h"
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

using namespace gesso::font;

static int tests = 0, failures = 0;

// Compares levels and order with lists such as "x 1 1 0" and "2 1 3"; x can be anything.
static void check(const std::u32string &text, bool left, const std::string &expected, const std::string &order, const std::string &where) {
    std::vector<std::uint8_t> got = levels(text, left);
    std::istringstream in(expected);
    std::vector<bool> ignored;
    bool good = true;
    std::string level;
    for (std::size_t i = 0; in >> level; i++) {
        ignored.push_back(level == "x");
        good &= i < got.size() && (level == "x" || std::stoi(level) == got[i]);
    }
    std::string visible;
    for (std::size_t i : visual_order(got)) if (!ignored[i]) visible += (visible.empty() ? "" : " ") + std::to_string(i);
    tests++;
    if (good && visible == order) return;
    if (failures++ > 9) return;
    std::printf("%s, %s:", where.c_str(), left ? "to the left" : "to the right");
    for (int l : got) std::printf(" %d", l);
    std::printf(" instead of %s; order %s instead of %s\n", expected.c_str(), visible.c_str(), order.c_str());
}

static std::string trimmed(std::string s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\r' || s.back() == '\t')) s.pop_back();
    std::size_t start = s.find_first_not_of(" \t");
    return start == s.npos ? "" : s.substr(start);
}

int main(int, char **argv) {
    std::string folder = argv[1];
    // One character of each class. A paragraph ends at B, and one that is not at the end is none.
    const std::map<std::string, char32_t> example = {
        {"L", U'a'}, {"R", 0x5d0}, {"AL", 0x627}, {"EN", U'1'}, {"ES", U'+'}, {"ET", U'$'}, {"AN", 0x661}, {"CS", U','}, {"NSM", 0x300}, {"BN", 0xad},
        {"B", 0x2029}, {"S", U'\t'}, {"WS", U' '}, {"ON", U'!'}, {"LRE", 0x202a}, {"LRO", 0x202d}, {"RLE", 0x202b}, {"RLO", 0x202e}, {"PDF", 0x202c},
        {"LRI", 0x2066}, {"RLI", 0x2067}, {"FSI", 0x2068}, {"PDI", 0x2069}};
    std::ifstream classes(folder + "/BidiTest.txt"), characters(folder + "/BidiCharacterTest.txt");
    std::string expected, order;
    int number = 0;
    for (std::string line; std::getline(classes, line);) {
        number++;
        line = trimmed(line.substr(0, line.find('#')));
        if (line.starts_with("@Levels:")) expected = trimmed(line.substr(8));
        else if (line.starts_with("@Reorder:")) order = trimmed(line.substr(9));
        else if (!line.empty() && line[0] != '@') {
            std::size_t end = line.find(';');
            std::istringstream in(line.substr(0, end));
            std::u32string text;
            for (std::string c; in >> c;) text += example.at(c);
            int which = std::stoi(line.substr(end + 1), nullptr, 16); // 1: as the first letter, 2: right, 4: left
            std::string where = "BidiTest.txt:" + std::to_string(number);
            if (which & 1) check(text, runs_left(text), expected, order, where);
            if (which & 2) check(text, false, expected, order, where);
            if (which & 4) check(text, true, expected, order, where);
        }
    }
    number = 0;
    for (std::string line; std::getline(characters, line);) {
        number++;
        line = trimmed(line.substr(0, line.find('#')));
        if (line.empty()) continue;
        std::istringstream in(line);
        std::string f[5];
        for (std::string &s : f) std::getline(in, s, ';');
        std::u32string text;
        std::istringstream list(f[0]);
        for (std::string c; list >> c;) text += static_cast<char32_t>(std::stoul(c, nullptr, 16));
        bool left = f[1] == "2" ? runs_left(text) : f[1] == "1";
        if (left != (f[2] == "1")) { failures++; std::printf("BidiCharacterTest.txt:%d: wrong direction\n", number); }
        check(text, left, f[3], trimmed(f[4]), "BidiCharacterTest.txt:" + std::to_string(number));
    }
    std::printf("order of text: %d tests, %d failed\n", tests, failures);
    return failures || !tests;
}
