// What input methods on X11 send. tests/window/method_x11.sh tries a real one.
#ifdef __linux__
#include "test.h"
#include "window/xim.h"
#include <random>

using namespace gesso::window;

TEST(compound_text) {
    auto is = [](std::string_view text, std::string_view expected) { CHECK_EQ(from_compound_text(text), std::string(expected)); };
    is("", "");
    is("Gr\xfc\xdf" "e\n", "Grüße\n");
    is("a\x1b$(ADc:C\x1b(Bb", "a你好b");                 // GB 2312
    is("\x1b$(BF|K\\\x1b(B", "日本");                     // JIS X 0208
    is("\x1b$(BF|\x1b(B \x1b$(BK\\", "日 本");
    is("\x1b$)C\xc7\xd1x", "한x");                       // KS C 5601, above 128
    is("\x1b)I\xb1", "ｱ");                               // JIS X 0201
    is("\x1b-L\xd4\x1b-A\xe4", "дä");                    // ISO 8859-5, and back
    is("a\x1b%G😀\x1b%@b", "a😀b");                      // UTF-8
    is("\x1b%/2\x80\x89" "big5-0\2\xa7" "Ab", "你b");     // by name
    is("\x9b" "2]a\x9b]", "a");                          // directions
    is("\x1b$(Z!!", "\ufffd");                           // nobody knows that one
}

TEST(broken_messages_of_input_methods) {
    struct Nobody : Xim::Link {
        Xim::Id last = 0;
        std::size_t texts = 0;
        Xim::Id atom(std::string_view) override { return ++last; }
        Xim::Id owner(Xim::Id) override { return 1000; }
        std::vector<Xim::Id> atoms_of_root(Xim::Id) override { return {1, 2, 3, 4, 5}; }
        void message(Xim::Id, Xim::Id, int, const std::array<std::uint8_t, 20> &) override {}
        void append(Xim::Id, Xim::Id, const Xim::Bytes &) override {}
        void fetch(Xim::Id) override {}
        void watch(Xim::Id) override {}
        void key(const Xim::KeyEvent &) override {}
        void typed(const std::string &text) override { texts += text.size(); }
        void composed(const std::string &text, int) override { texts += text.size(); }
    };
    std::mt19937 random(1);
    constexpr int numbers[] = {2, 20, 31, 37, 39, 45, 51, 60, 61, 62, 63, 73, 75, 76, 78};
    for (int round = 0; round < 300; round++) {
        Nobody link;
        Xim xim(link);
        xim.set_window(7);
        xim.focus(true);
        xim.set_cursor(std::array<std::int16_t, 2>{1, 2});
        const std::uint8_t server[20] = {9};
        CHECK(xim.message(1, 32, server)); // the first atom is the one to connect with
        for (int i = 0; i < 40; i++) {
            Xim::Bytes data(4 + random() % 30 * 4);
            for (auto &byte : data) byte = static_cast<std::uint8_t>(random() % 3 ? random() % 8 : random());
            data[0] = static_cast<std::uint8_t>(numbers[random() % std::size(numbers)]);
            data[2] = static_cast<std::uint8_t>(random() % 8 ? (data.size() - 4) / 4 : random()), data[3] = 0;
            const std::uint8_t in_property[20] = {};
            xim.message(2, 32, in_property);
            xim.fetched(data.data(), data.size());
            if (random() % 4 == 0) xim.filter({2, 38});
        }
        if (round % 2) xim.set_cursor({});
        xim.gone(9);
    }
    for (int i = 0; i < 20000; i++) {
        std::string text(random() % 20, ' ');
        for (char &c : text) c = random() % 2 ? "\x1b$()%/-ABCGI2\x9b]\2"[random() % 16] : static_cast<char>(random());
        CHECK(from_compound_text(text).size() < 200);
    }
}
#endif
