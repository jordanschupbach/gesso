// Input methods on X11, such as fcitx5 and ibus, by the protocol XIM ("The Input Method Protocol",
// version 1.0). Its messages travel as events and properties; this file only knows what is in them.
#pragma once
#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gesso::window {

// The encoding in which text comes, which switches between the national ones in the middle.
std::string from_compound_text(std::string_view text);

class Xim {
public:
    using Id = std::uint32_t;
    using Bytes = std::vector<std::uint8_t>;
    using KeyEvent = std::array<std::uint8_t, 32>; // of X11

    // What it needs from X11, and tells the window. The first three wait for the answer of the server.
    struct Link {
        virtual Id atom(std::string_view name) = 0;
        virtual Id owner(Id selection) = 0;                             // 0 if there is none
        virtual std::vector<Id> atoms_of_root(Id property) = 0;
        virtual void message(Id to, Id type, int format, const std::array<std::uint8_t, 20> &data) = 0; // ClientMessage
        virtual void append(Id window, Id property, const Bytes &data) = 0;
        virtual void fetch(Id property) = 0; // takes it from the window; Xim::fetched() gets it later
        virtual void watch(Id window) = 0;   // for Xim::gone()

        virtual void key(const KeyEvent &event) = 0; // which the input method does not want
        virtual void typed(const std::string &text) = 0;
        virtual void composed(const std::string &text, int cursor) = 0;

    protected:
        ~Link() = default;
    };

    explicit Xim(Link &link) : link_(link) {}
    Xim(const Xim &) = delete;
    Xim &operator=(const Xim &) = delete;
    void set_window(Id window) { window_ = window; }

    // Where the text cursor is, or that the user does not type text. Looks for the input method if
    // there was none before.
    void set_cursor(std::optional<std::array<std::int16_t, 2>> at);
    void focus(bool now);
    // Whether the input method gets this event. If it does not want it, Link::key() follows.
    bool filter(const KeyEvent &event);

    bool message(Id type, int format, const std::uint8_t *data); // false if it is not for this
    void fetched(const std::uint8_t *data, std::size_t size);
    void gone(Id window);

    double idle_for() const; // seconds until it gives up on an answer
    void give_up_if_late();

private:
    using Clock = std::chrono::steady_clock;
    enum class State { none, connecting, connected, ready };
    struct Waiting {
        KeyEvent event;
        bool sent;     // or it only keeps its place in the order
        bool returned; // the input method does not want it
        Clock::time_point until;
    };

    void connect();
    void disconnect();
    void send(int opcode, const Bytes &body);
    void handle_arrived();
    void handle(int opcode, const std::uint8_t *body, std::size_t size);
    void draw(const std::uint8_t *body, std::size_t size);
    void ask_for_styles();
    void update_focus();
    void show();
    void release_waiting();
    void give_back(); // all of them, to the program
    Bytes context() const; // the numbers with which most messages begin

    Link &link_;
    Id window_ = 0, server_ = 0;
    Id connect_ = 0, protocol_ = 0, more_ = 0;
    std::array<Id, 16> properties_ = {};
    std::size_t next_property_ = 0;
    State state_ = State::none;
    std::uint16_t im_ = 0, ic_ = 0;
    std::uint16_t style_name_ = 0, client_ = 0, focus_window_ = 0, input_style_ = 0, preedit_ = 0, spot_ = 0; // numbers of attributes
    std::uint32_t events_ = 3, answered_events_ = 0; // that it wants, and that it confirms: 1 for presses, 2 for releases

    std::optional<std::array<std::int16_t, 2>> cursor_;
    bool focused_ = false, told_focus_ = false;
    std::u32string text_; // that is being composed
    int caret_ = 0;
    bool shown_ = false;
    std::deque<Waiting> waiting_;
    struct Arrived {
        bool complete;
        Bytes data;
    };
    std::deque<Arrived> arrived_; // in order; those that are not complete wait for fetched()
    Bytes parts_;
};

} // namespace gesso::window
