#ifdef __linux__
#include "window/xim.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iconv.h>
#include <utility>

namespace gesso::window {
namespace {

using Bytes = Xim::Bytes;

template <class T> T read(const std::uint8_t *from) {
    T v;
    std::memcpy(&v, from, sizeof v);
    return v;
}
// Reads a message, and zeros after its end.
struct Reader {
    const std::uint8_t *at, *end;
    std::size_t left() const { return static_cast<std::size_t>(end - at); }
    template <class T> T number() {
        if (left() < sizeof(T)) return at = end, T{};
        at += sizeof(T);
        return read<T>(at - sizeof(T));
    }
    std::uint16_t u16() { return number<std::uint16_t>(); }
    std::uint32_t u32() { return number<std::uint32_t>(); }
    std::string_view text(std::size_t size) {
        size = std::min(size, left());
        at += size;
        return {reinterpret_cast<const char *>(at - size), size};
    }
    Reader part(std::size_t size) {
        const auto s = text(size);
        return {at - s.size(), at};
    }
    void pad(std::size_t size) { text((4 - size % 4) % 4); } // after something of this size
};

template <class T> void put(Bytes &to, T v) {
    to.resize(to.size() + sizeof v);
    std::memcpy(to.data() + to.size() - sizeof v, &v, sizeof v);
}
void u16(Bytes &to, std::size_t v) { put(to, static_cast<std::uint16_t>(v)); }
void u32(Bytes &to, std::uint32_t v) { put(to, v); }
void pad(Bytes &to) { to.resize((to.size() + 3) / 4 * 4); }
void attribute(Bytes &to, std::uint16_t number, const Bytes &value) {
    u16(to, number), u16(to, value.size());
    to.insert(to.end(), value.begin(), value.end());
    pad(to);
}

std::string convert(const char *encoding, std::string from) {
    std::string result;
    iconv_t converter = iconv_open("UTF-8", encoding);
    if (converter == reinterpret_cast<iconv_t>(-1)) return "\ufffd";
    char *in = from.data();
    std::size_t left = from.size();
    while (left) {
        char part[256], *out = part;
        std::size_t room = sizeof part;
        const bool wrong = iconv(converter, &in, &left, &out, &room) == static_cast<std::size_t>(-1) && room == sizeof part;
        result.append(part, sizeof part - room);
        if (wrong) result += "\ufffd", in++, left--;
    }
    iconv_close(converter);
    return result;
}

std::string utf8(std::u32string_view text) {
    std::string s;
    for (char32_t c : text) {
        auto more = [&](int shift) { s += static_cast<char>(0x80 | (c >> shift & 0x3f)); };
        if (c < 0x80) s += static_cast<char>(c);
        else if (c < 0x800) s += static_cast<char>(0xc0 | c >> 6), more(0);
        else if (c < 0x10000) s += static_cast<char>(0xe0 | c >> 12), more(6), more(0);
        else s += static_cast<char>(0xf0 | c >> 18), more(12), more(6), more(0);
    }
    return s;
}
std::u32string characters(std::string_view text) { // of valid UTF-8
    std::u32string all;
    for (const char byte : text) {
        const auto b = static_cast<unsigned char>(byte);
        if ((b & 0xc0) != 0x80) all += static_cast<char32_t>(b < 0x80 ? b : b < 0xe0 ? b & 31 : b < 0xf0 ? b & 15 : b & 7);
        else if (!all.empty()) all.back() = all.back() << 6 | (b & 0x3f);
    }
    return all;
}

} // namespace

std::string from_compound_text(std::string_view s) {
    // What the bytes below and above 128 mean. A prefix comes before each character there.
    struct Set {
        std::string encoding, prefix;
        int size = 1;
        bool operator==(const Set &) const = default;
    };
    const Set ascii = {"ASCII", "", 1};
    Set low = ascii, high = {"ISO-8859-1", "", 1};

    std::string result, run; // the last one is what has not been converted yet
    Set of = ascii;
    auto finish = [&] {
        if (!run.empty()) result += of == ascii ? run : convert(of.encoding.c_str(), run);
        run.clear();
    };
    auto choose = [](char kind, char name) -> Set { // by the last two characters of the sequence
        const bool two = kind == '$';
        if (two && name == 'A') return {"EUC-CN", "", 2};
        if (two && (name == 'B' || name == '@')) return {"EUC-JP", "", 2};
        if (two && name == 'C') return {"EUC-KR", "", 2};
        if (two && name == 'D') return {"EUC-JP", "\x8f", 2};
        if (two && name >= 'G' && name <= 'M') return {"EUC-TW", std::string("\x8e") + static_cast<char>(0xa1 + name - 'G'), 2};
        if (two) return {"unknown", "", 2};
        if (name == 'I') return {"EUC-JP", "\x8e", 1}; // half-width katakana
        if (name == 'B' || name == 'J') return {"ASCII", "", 1};
        return {"unknown", "", 1};
    };
    auto parts = [](char name) -> Set { // sets of 96 characters
        constexpr std::pair<char, const char *> all[] = {{'A', "1"}, {'B', "2"}, {'C', "3"}, {'D', "4"}, {'F', "7"}, {'G', "6"}, {'H', "8"}, {'L', "5"},
                                                         {'M', "9"}, {'V', "10"}, {'T', "11"}, {'Y', "13"}, {'_', "14"}, {'b', "15"}, {'f', "16"}};
        for (auto [letter, number] : all)
            if (letter == name) return {std::string("ISO-8859-") + number, "", 1};
        return {"unknown", "", 1};
    };

    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        const auto next = [&](std::size_t n) { return i + n < s.size() ? s[i + n] : '\0'; };
        if (c == 0x1b) {
            finish();
            if (next(1) == '%' && next(2) == 'G') { // UTF-8, until ESC % @
                const std::size_t end = std::min(s.find("\x1b%@", i), s.size());
                result += s.substr(i + 3, end - i - 3);
                i = std::min(end + 3, s.size());
            } else if (next(1) == '%' && next(2) == '/') { // another encoding, with its name and the length of all
                const std::size_t size = (static_cast<std::size_t>(next(4)) & 127) << 7 | (static_cast<std::size_t>(next(5)) & 127);
                const std::string_view all = s.substr(std::min(i + 6, s.size()), size);
                const std::size_t mark = std::min(all.find('\2'), all.size());
                std::string name(all.substr(0, all.find_first_of("-.\2"))); // such as big5-0
                result += convert(name.c_str(), std::string(all.substr(std::min(mark + 1, all.size()))));
                i = std::min(i + 6 + size, s.size());
            } else if (next(1) == '$' && (next(2) == '(' || next(2) == ')')) (next(2) == '(' ? low : high) = choose('$', next(3)), i += 4;
            else if (next(1) == '$') low = choose('$', next(2)), i += 3;
            else if (next(1) == '(' || next(1) == ')') (next(1) == '(' ? low : high) = choose('(', next(2)), i += 3;
            else if (next(1) == '-') high = parts(next(2)), i += 3;
            else i++;
            continue;
        }
        if (c == 0x9b) { // the direction of writing, which the text tells itself
            while (i < s.size() && s[i] != ']') i++;
            i++;
            continue;
        }
        if (c <= 0x20 || c == 0x7f) { // the same in all of them
            if (!(of == ascii)) finish(), of = ascii;
            run += s[i++];
            continue;
        }
        const Set &now = c < 0x80 ? low : high;
        if (!(now == of)) finish(), of = now;
        run += now.prefix;
        for (int n = 0; n < now.size && i < s.size(); n++) run += static_cast<char>(now == ascii ? s[i++] : s[i++] | 0x80);
    }
    finish();
    return result;
}

// The numbers of the messages.
namespace {
enum { connect_to = 1, connect_reply = 2, open = 30, open_reply = 31, trigger_keys = 34, set_event_mask = 37, encodings = 38, encodings_reply = 39,
       get_values = 44, get_values_reply = 45, create_ic = 50, create_ic_reply = 51, set_ic_values = 54, set_focus = 58, unset_focus = 59,
       forward_event = 60, sync = 61, sync_reply = 62, commit = 63, reset_ic = 64, preedit_start = 73, preedit_start_reply = 74,
       preedit_draw = 75, preedit_caret = 76, preedit_caret_reply = 77, preedit_done = 78, error = 20 };
constexpr std::uint32_t draws_here = 2, draws_nothing = 8, no_status = 0x400; // styles
} // namespace

void Xim::connect() {
    const char *given = std::getenv("XMODIFIERS");
    std::string_view name = given ? given : "";
    const std::size_t start = name.find("@im=");
    name = start == name.npos ? "" : name.substr(start + 4);
    name = name.substr(0, name.find('@'));

    connect_ = link_.atom("_XIM_XCONNECT"), protocol_ = link_.atom("_XIM_PROTOCOL"), more_ = link_.atom("_XIM_MOREDATA");
    const Id wanted = name.empty() ? 0 : link_.atom("@server=" + std::string(name));
    for (Id server : link_.atoms_of_root(link_.atom("XIM_SERVERS"))) {
        if (wanted && server != wanted) continue;
        const Id owner = link_.owner(server);
        if (!owner) continue;
        for (std::size_t i = 0; i < properties_.size(); i++)
            if (!properties_[i]) properties_[i] = link_.atom("_gesso_xim_" + std::to_string(i));
        std::array<std::uint8_t, 20> data = {};
        std::memcpy(data.data(), &window_, 4);
        link_.watch(owner);
        link_.message(owner, connect_, 32, data);
        state_ = State::connecting;
        return;
    }
}

void Xim::disconnect() {
    state_ = State::none;
    server_ = 0, ic_ = 0;
    told_focus_ = false;
    arrived_.clear(), parts_.clear(), text_.clear();
    show();
    give_back();
}
void Xim::give_back() {
    for (const Waiting &w : std::exchange(waiting_, {}))
        if (!w.returned) link_.key(w.event);
}

void Xim::send(int opcode, const Bytes &body) {
    Bytes all = {static_cast<std::uint8_t>(opcode), 0};
    u16(all, (body.size() + 3) / 4);
    all.insert(all.end(), body.begin(), body.end());
    pad(all);
    std::array<std::uint8_t, 20> data = {};
    if (all.size() <= data.size()) {
        std::copy(all.begin(), all.end(), data.begin());
        return link_.message(server_, protocol_, 8, data);
    }
    const Id property = properties_[next_property_++ % properties_.size()];
    link_.append(server_, property, all);
    const Id words[] = {static_cast<Id>(all.size()), property};
    std::memcpy(data.data(), words, sizeof words);
    link_.message(server_, protocol_, 32, data);
}

Bytes Xim::context() const {
    Bytes b;
    u16(b, im_), u16(b, ic_);
    return b;
}

bool Xim::message(Id type, int format, const std::uint8_t *data) {
    if (!type || (type != connect_ && type != protocol_ && type != more_)) return false;
    if (type == connect_) {
        if (state_ != State::connecting) return true;
        server_ = read<Id>(data);
        state_ = State::connected;
        link_.watch(server_);
        Bytes b = {'l', 0}; // the low byte comes first
        u16(b, 1), u16(b, 0), u16(b, 0);
        send(connect_to, b);
    } else if (server_ && format == 32) {
        arrived_.push_back({false, {}});
        link_.fetch(read<Id>(data + 4));
    } else if (server_) {
        parts_.insert(parts_.end(), data, data + 20);
        if (type == more_) return true;
        arrived_.push_back({true, std::move(parts_)});
        parts_.clear();
        handle_arrived();
    }
    return true;
}

void Xim::fetched(const std::uint8_t *data, std::size_t size) {
    const auto first = std::find_if(arrived_.begin(), arrived_.end(), [](const Arrived &a) { return !a.complete; });
    if (first == arrived_.end()) return;
    *first = {true, Bytes(data, data + size)};
    handle_arrived();
}

void Xim::handle_arrived() {
    while (!arrived_.empty() && arrived_.front().complete) {
        const Bytes data = std::move(arrived_.front().data);
        arrived_.pop_front();
        for (std::size_t at = 0; at + 4 <= data.size() && data[at];) {
            const std::size_t size = read<std::uint16_t>(&data[at + 2]) * std::size_t{4};
            if (at + 4 + size > data.size()) break;
            handle(data[at], data.data() + at + 4, size);
            at += 4 + size;
        }
    }
}

void Xim::gone(Id window) {
    if (state_ != State::none && window == server_) disconnect();
}

void Xim::handle(int opcode, const std::uint8_t *body, std::size_t size) {
    Reader in = {body, body + size};
    switch (opcode) {
    case connect_reply: {
        std::string locale = "C";
        for (const char *name : {"LANG", "LC_CTYPE", "LC_ALL"}) // the last one that is set counts
            if (const char *value = std::getenv(name); value && *value) locale = value;
        locale.resize(std::min<std::size_t>(locale.size(), 255));
        Bytes b = {static_cast<std::uint8_t>(locale.size())};
        b.insert(b.end(), locale.begin(), locale.end());
        return send(open, b);
    }
    case open_reply: {
        im_ = in.u16();
        auto attributes = [&](std::size_t skip, auto found) {
            const std::size_t length = in.u16();
            in.text(skip);
            for (Reader all = in.part(length); all.left() >= 6;) {
                const std::uint16_t number = all.u16();
                all.u16(); // the type, which the name implies
                const std::size_t n = all.u16();
                found(all.text(n), number);
                all.pad(n + 2);
            }
        };
        attributes(0, [&](std::string_view name, std::uint16_t number) {
            if (name == "queryInputStyle") style_name_ = number;
        });
        attributes(2, [&](std::string_view name, std::uint16_t number) {
            if (name == "inputStyle") input_style_ = number;
            if (name == "clientWindow") client_ = number;
            if (name == "focusWindow") focus_window_ = number;
            if (name == "preeditAttributes") preedit_ = number;
            if (name == "spotLocation") spot_ = number;
        });
        constexpr std::string_view name = "COMPOUND_TEXT"; // which all of them know
        Bytes b;
        u16(b, im_), u16(b, name.size() + 1);
        b.push_back(static_cast<std::uint8_t>(name.size()));
        b.insert(b.end(), name.begin(), name.end());
        pad(b);
        u16(b, 0), u16(b, 0);
        return send(encodings, b);
    }
    case encodings_reply: return ask_for_styles();
    case get_values_reply: {
        if (state_ == State::ready) { // only the end of a key: see filter()
            if (!waiting_.empty()) waiting_.pop_front();
            return release_waiting();
        }
        in.u16(), in.u16(), in.u16(), in.u16(); // which method, the size of all, which attribute, and its size
        std::uint32_t style = draws_nothing | no_status;
        const int count = in.u16();
        in.u16();
        for (int i = 0; i < count; i++)
            if (in.u32() == (draws_here | no_status)) style = draws_here | no_status;
        Bytes values, b;
        auto word = [&](std::uint16_t number, std::uint32_t value) {
            Bytes v;
            u32(v, value);
            attribute(values, number, v);
        };
        word(input_style_, style), word(client_, window_), word(focus_window_, window_);
        u16(b, im_), u16(b, values.size());
        b.insert(b.end(), values.begin(), values.end());
        return send(create_ic, b);
    }
    case create_ic_reply:
        in.u16();
        ic_ = in.u16();
        state_ = State::ready;
        return update_focus();
    case set_event_mask:
        in.u32();
        events_ = in.u32();
        answered_events_ = in.u32();
        return;
    case forward_event: { // back again
        in.u16(), in.u16();
        const bool answer = in.u16() & 1;
        in.u16();
        if (in.left() < 32) return;
        const auto event = read<KeyEvent>(in.at);
        const auto same = std::find_if(waiting_.begin(), waiting_.end(), [&](const Waiting &w) {
            return w.sent && !w.returned && (w.event[0] & 127) == (event[0] & 127) && w.event[1] == event[1];
        });
        if (same != waiting_.end()) same->returned = true;
        if (told_focus_) link_.key(event); // otherwise the program has it, or it is too late
        if (answer) send(sync_reply, context());
        return;
    }
    case sync: return send(sync_reply, context());
    case commit: {
        in.u16(), in.u16();
        const int flags = in.u16();
        if (flags & 4) in.u16(), in.u32(); // a key instead, or as well
        if (flags & 2) {
            const std::string text = from_compound_text(in.text(in.u16()));
            if (std::exchange(shown_, false)) link_.composed("", -1);
            link_.typed(text);
        }
        if (flags & 1) send(sync_reply, context());
        return;
    }
    case preedit_start: {
        Bytes b = context();
        u32(b, 0xffffffff); // of any length
        return send(preedit_start_reply, b);
    }
    case preedit_draw: return draw(body, size);
    case preedit_caret: {
        in.u16(), in.u16();
        const int to = in.number<std::int32_t>();
        constexpr std::uint32_t absolute = 10;
        if (in.u32() == absolute) caret_ = std::clamp(to, 0, static_cast<int>(text_.size())), show();
        Bytes b = context();
        u32(b, static_cast<std::uint32_t>(caret_));
        return send(preedit_caret_reply, b);
    }
    case preedit_done:
        text_.clear();
        return show();
    case error:
        if (state_ != State::ready) disconnect(); // later ones are about details
        return;
    }
}

// Exchanges a part of the text that is being composed.
void Xim::draw(const std::uint8_t *body, std::size_t size) {
    Reader in = {body, body + size};
    in.u16(), in.u16();
    const int caret = in.number<std::int32_t>(), from = in.number<std::int32_t>(), count = in.number<std::int32_t>();
    const bool no_text = in.u32() & 1;
    const std::u32string now = no_text ? std::u32string() : characters(from_compound_text(in.text(in.u16())));
    const std::size_t start = std::min(static_cast<std::size_t>(std::max(from, 0)), text_.size());
    text_.replace(start, std::min(static_cast<std::size_t>(std::max(count, 0)), text_.size() - start), now);
    caret_ = std::clamp(caret, 0, static_cast<int>(text_.size()));
    show();
}
void Xim::show() {
    if (text_.empty() && !std::exchange(shown_, false)) return;
    shown_ = !text_.empty();
    link_.composed(utf8(text_), shown_ ? static_cast<int>(utf8(std::u32string_view(text_).substr(0, static_cast<std::size_t>(caret_))).size()) : -1);
}

void Xim::set_cursor(std::optional<std::array<std::int16_t, 2>> at) {
    const bool moves = at && at != cursor_, begins = at && !cursor_;
    cursor_ = at;
    if (begins && state_ == State::none) connect();
    update_focus();
    if (state_ != State::ready || !moves || !spot_) return;
    Bytes point, inside, values, b = context();
    put(point, *at);
    attribute(inside, spot_, point);
    attribute(values, preedit_, inside);
    u16(b, values.size()), u16(b, 0);
    b.insert(b.end(), values.begin(), values.end());
    send(set_ic_values, b);
}
void Xim::focus(bool now) {
    focused_ = now;
    update_focus();
}
void Xim::update_focus() {
    const bool now = focused_ && cursor_;
    if (state_ != State::ready || now == told_focus_) return;
    told_focus_ = now;
    if (now) {
        send(set_focus, context());
        const auto at = std::exchange(cursor_, std::array<std::int16_t, 2>{-1, -1});
        return set_cursor(at); // which tells it the place
    }
    if (focused_) give_back(); // the text ends, but the window still has the keyboard
    waiting_.clear();
    send(reset_ic, context());
    send(unset_focus, context());
    text_.clear();
    show();
}

void Xim::ask_for_styles() {
    Bytes b;
    u16(b, im_), u16(b, 2), u16(b, style_name_);
    send(get_values, b);
}

bool Xim::filter(const KeyEvent &event) {
    const std::uint32_t kind = (event[0] & 127) == 2 ? 1 : 2;
    const bool wants = told_focus_ && (events_ & kind);
    if (!wants && waiting_.empty()) return false;
    waiting_.push_back({event, wants, false, Clock::now() + std::chrono::seconds(2)});
    if (!wants) return true; // after those before it
    Bytes b = context();
    u16(b, answered_events_ & kind ? 1 : 0), u16(b, 0); // the latter is the upper half of a number that is not needed
    b.insert(b.end(), event.begin(), event.end());
    send(forward_event, b);
    // Many tell nothing about keys that they use. But everything answers this question, and in order,
    // so it tells that the key is done, or that the input method hangs.
    ask_for_styles();
    return true;
}
void Xim::release_waiting() {
    while (!waiting_.empty() && !waiting_.front().sent) {
        const KeyEvent event = waiting_.front().event;
        waiting_.pop_front();
        link_.key(event);
    }
}

double Xim::idle_for() const {
    if (waiting_.empty()) return 1e9;
    return std::max(std::chrono::duration<double>(waiting_.front().until - Clock::now()).count(), 0.0);
}
void Xim::give_up_if_late() {
    if (!waiting_.empty() && waiting_.front().until <= Clock::now()) disconnect(); // the keys belong to the program again
}

} // namespace gesso::window
#endif
