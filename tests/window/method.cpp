// An input method for tests/window/run.sh, for compositors with input-method-unstable-v2.xml, such
// as sway. As soon as somebody types text, it writes a word: first a part of it, which is not
// typed yet, and then all of it.
#ifdef __linux__
#include "window/connection.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

using gesso::window::Connection;
using Words = std::vector<std::uint32_t>;

static void put(Words &all, std::string_view s) {
    all.push_back(static_cast<std::uint32_t>(s.size() + 1));
    std::size_t at = all.size();
    all.resize(at + s.size() / 4 + 1);
    std::memcpy(&all[at], s.data(), s.size());
}

int main() {
    Connection connection(std::string(std::getenv("XDG_RUNTIME_DIR")) + "/" + std::getenv("WAYLAND_DISPLAY"));
    auto request = [&](std::uint32_t object, std::uint32_t number, const Words &arguments) {
        Words all = {object, static_cast<std::uint32_t>(arguments.size() * 4 + 8) << 16 | number};
        all.insert(all.end(), arguments.begin(), arguments.end());
        connection.send(all.data(), all.size() * 4);
    };
    constexpr std::uint32_t display = 1, registry = 2;
    std::uint32_t seat = 0, methods = 0, method = 0, next = 3;
    bool active = false;
    std::uint32_t dones = 0;
    int step = 0;
    request(display, 1, {registry});
    while (!connection.closed()) {
        connection.flush();
        connection.receive(1e9);
        while (connection.size() >= 8) {
            std::uint32_t head[2];
            std::memcpy(head, connection.data(), 8);
            const std::size_t size = head[1] >> 16;
            if (connection.size() < size) break;
            Words words(size / 4);
            std::memcpy(words.data(), connection.data(), size);
            connection.consume(size);
            const std::uint32_t event = head[1] & 0xffff;
            if (head[0] == display && event == 0) return std::fprintf(stderr, "error: %s\n", reinterpret_cast<const char *>(&words[5])), 1;
            if (head[0] == registry && event == 0) { // global
                const std::string_view name(reinterpret_cast<const char *>(&words[4]));
                auto bind = [&] {
                    Words w = {words[2]};
                    put(w, name);
                    w.push_back(1), w.push_back(next);
                    request(registry, 0, w);
                    return next++;
                };
                if (name == "wl_seat") seat = bind();
                if (name == "zwp_input_method_manager_v2") methods = bind();
                if (seat && methods && !method) request(methods, 0, {seat, method = next++}); // get_input_method
            }
            if (!method || head[0] != method) continue;
            if (event == 0) active = true, std::printf("active\n");
            if (event == 1) active = false, std::printf("inactive\n");
            if (event == 6) return std::fprintf(stderr, "there is another input method\n"), 1;
            if (event == 5) { // done
                dones++;
                if (!active || step) continue;
                step = 1;
                Words w;
                put(w, "日ほ");
                w.push_back(3), w.push_back(3);
                request(method, 1, w); // set_preedit_string
                request(method, 3, {dones}); // commit
                w.clear();
                put(w, "日本");
                request(method, 0, w); // commit_string
                request(method, 3, {dones});
            }
            std::fflush(stdout);
        }
    }
}
#else
int main() {}
#endif
