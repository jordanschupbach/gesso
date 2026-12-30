#include "tables.h"
#include <array>

namespace gesso::font {

// ---- the table ----

Bytes CffOutlines::Index::operator[](int i) const {
    if (i < 0 || i >= count) return {};
    std::size_t size = static_cast<std::size_t>(offset_size), at = static_cast<std::size_t>(i) * size;
    std::size_t from = offsets.number(at, size), to = offsets.number(at + size, size);
    return from && to > from ? data.part(from - 1, to - from) : Bytes{};
}

CffOutlines::Index CffOutlines::read_index(std::size_t at) const {
    Index index;
    std::size_t head = second_ ? 4 : 2, n = table_.number(at, head);
    index.end = at + head;
    if (!n || n > 0xffff) return index;
    std::size_t size = static_cast<std::size_t>(table_.u8(at + head));
    if (size < 1 || size > 4) return index;
    index.count = static_cast<int>(n);
    index.offset_size = static_cast<int>(size);
    index.offsets = table_.part(at + head + 1, (n + 1) * size);
    std::size_t data = at + head + 1 + (n + 1) * size;
    index.data = table_.from(data);
    index.end = data + std::max(index.offsets.number(n * size, size), 1u) - 1;
    return index;
}

namespace {

// The integers in front of an operator in a dictionary; two-byte operators are 1200 and up.
std::array<int, 2> find(Bytes dictionary, int wanted) {
    std::array<int, 2> numbers{};
    for (std::size_t at = 0; at < dictionary.size;) {
        int b = dictionary.u8(at++), v = 0;
        if (b <= 24) {
            if (b == 12) b = 1200 + dictionary.u8(at++);
            if (b == wanted) return numbers;
            numbers = {};
            continue;
        }
        if (b == 28) { v = dictionary.i16(at); at += 2; }
        else if (b == 29) { v = static_cast<int>(dictionary.u32(at)); at += 4; }
        else if (b == 30) { while (at < dictionary.size && (dictionary.u8(at++) & 15) != 15) {} } // a fraction: not needed
        else if (b >= 32 && b <= 246) v = b - 139;
        else if (b >= 247 && b <= 250) v = (b - 247) * 256 + dictionary.u8(at++) + 108;
        else if (b >= 251 && b <= 254) v = -(b - 251) * 256 - dictionary.u8(at++) - 108;
        numbers = {numbers[1], v};
    }
    return {};
}

std::size_t offset(int v) { return v > 0 ? static_cast<std::size_t>(v) : ~std::size_t{0}; }

} // namespace

CffOutlines::CffOutlines(Bytes table, bool second, const Place &place) : table_(table), second_(second) {
    std::size_t header = static_cast<std::size_t>(table.u8(2));
    Bytes top;
    if (second) {
        top = table.part(header, static_cast<std::size_t>(table.u16(3)));
        global_ = read_index(header + static_cast<std::size_t>(table.u16(3)));
    } else {
        Index tops = read_index(read_index(header).end); // after the names
        top = tops[0];
        global_ = read_index(read_index(tops.end).end); // after the strings
    }
    glyphs_ = read_index(offset(find(top, 17)[1]));
    auto add_group = [&](Bytes dictionary) {
        std::array<int, 2> where = find(dictionary, 18); // the private dictionary: size, offset
        Bytes own = table_.part(offset(where[1]), static_cast<std::size_t>(std::max(where[0], 0)));
        int subroutines = find(own, 19)[1]; // from the start of that dictionary
        local_.push_back(subroutines > 0 ? read_index(offset(where[1]) + offset(subroutines)) : Index{});
        variation_.push_back(find(own, 22)[1]);
    };
    if (int groups = find(top, 1236)[1]) {
        Index list = read_index(offset(groups));
        for (int i = 0; i < list.count && i < 256; i++) add_group(list[i]);
        groups_ = table.from(offset(find(top, 1237)[1]));
    } else add_group(top);
    if (int store = find(top, 24)[1]) {
        Bytes data = table.from(offset(store) + 2); // after its size
        VariationStore variations(data, place);
        for (int i = 0; i < data.u16(6) && 8 + 4 * static_cast<std::size_t>(i) < data.size; i++) factors_.push_back(variations.factors(i));
    }
}

int CffOutlines::group(int glyph) const {
    int format = groups_.u8(0);
    if (!groups_) return 0;
    if (format == 0) return groups_.u8(1 + static_cast<std::size_t>(glyph));
    // Ranges, each with its first glyph and its group; format 4 has larger numbers.
    std::size_t wide = format == 4 ? 4 : 2, each = wide + wide / 2;
    std::size_t low = 0, high = groups_.number(1, wide);
    while (low < high) {
        std::size_t middle = (low + high) / 2;
        if (groups_.number(1 + wide + middle * each, wide) <= static_cast<std::uint32_t>(glyph)) low = middle + 1;
        else high = middle;
    }
    return low ? static_cast<int>(groups_.number(1 + wide + (low - 1) * each + wide, wide / 2)) : 0;
}

// ---- outlines ----

// A glyph is a small program for a machine with a stack, which draws.
class Charstring {
public:
    Charstring(const CffOutlines &font, int group, const Affine &to, Path &path) : font_(font), to_(to), path_(path) {
        std::size_t g = static_cast<std::size_t>(group);
        if (g < font.local_.size()) { local_ = font.local_[g]; variation_ = font.variation_[g]; }
        width_seen_ = font.second_;
    }
    void draw(Bytes code) {
        run(code, 0);
        close();
    }

private:
    const CffOutlines &font_;
    CffOutlines::Index local_;
    Affine to_;
    Path &path_;
    std::array<float, 513> stack_{};
    std::size_t n_ = 0;
    int variation_ = 0, hints_ = 0, steps_ = 0;
    bool width_seen_, open_ = false, done_ = false;
    Vec2 pen_;

    float arg(std::size_t i) const { return i < n_ ? stack_[i] : 0; }
    void push(float v) { if (n_ < stack_.size()) stack_[n_++] = v; }
    float pop() { return n_ ? stack_[--n_] : 0; }
    void close() {
        if (open_) path_.close();
        open_ = false;
    }
    void move(float x, float y) {
        close();
        pen_ = pen_ + Vec2{x, y};
        path_.move_to(to_ * pen_);
        open_ = true;
    }
    void line(float x, float y) {
        if (!open_) move(0, 0);
        pen_ = pen_ + Vec2{x, y};
        path_.line_to(to_ * pen_);
    }
    void curve(Vec2 a, Vec2 b, Vec2 c) { // each from the one before
        if (!open_) move(0, 0);
        a = pen_ + a;
        b = a + b;
        pen_ = b + c;
        path_.cubic_to(to_ * a, to_ * b, to_ * pen_);
    }
    void curve(std::size_t i) { curve({arg(i), arg(i + 1)}, {arg(i + 2), arg(i + 3)}, {arg(i + 4), arg(i + 5)}); }

    // The first operator may have the width of the glyph in front of its arguments.
    void drop_width(bool there) {
        if (!width_seen_ && there && n_) {
            std::copy(stack_.begin() + 1, stack_.begin() + static_cast<std::ptrdiff_t>(n_), stack_.begin());
            n_--;
        }
        width_seen_ = true;
    }
    void hints() {
        drop_width(n_ % 2);
        hints_ += static_cast<int>(n_ / 2);
    }
    // Curves that begin and end horizontally or vertically, in turn.
    void turning(bool horizontal) {
        for (std::size_t i = 0; i + 4 <= n_; i += 4, horizontal = !horizontal) {
            float last = n_ - i == 5 ? arg(i + 4) : 0; // the end may be slanted
            if (horizontal) curve({arg(i), 0}, {arg(i + 1), arg(i + 2)}, {last, arg(i + 3)});
            else curve({0, arg(i)}, {arg(i + 1), arg(i + 2)}, {arg(i + 3), last});
        }
    }
    void flex(int op) {
        if (op == 35) { curve(0); curve(6); }
        else if (op == 34) {
            curve({arg(0), 0}, {arg(1), arg(2)}, {arg(3), 0});
            curve({arg(4), 0}, {arg(5), -arg(2)}, {arg(6), 0});
        } else if (op == 36) {
            curve({arg(0), arg(1)}, {arg(2), arg(3)}, {arg(4), 0});
            curve({arg(5), 0}, {arg(6), arg(7)}, {arg(8), -(arg(1) + arg(3) + arg(7))});
        } else if (op == 37) {
            Vec2 sum = {arg(0) + arg(2) + arg(4) + arg(6) + arg(8), arg(1) + arg(3) + arg(5) + arg(7) + arg(9)};
            bool wide = std::max(sum.x, -sum.x) > std::max(sum.y, -sum.y);
            curve(0);
            curve({arg(6), arg(7)}, {arg(8), arg(9)}, wide ? Vec2{arg(10), -sum.y} : Vec2{-sum.x, arg(10)});
        }
    }
    void call(const CffOutlines::Index &subroutines, int depth) {
        int bias = subroutines.count < 1240 ? 107 : subroutines.count < 33900 ? 1131 : 32768;
        run(subroutines[static_cast<int>(pop()) + bias], depth + 1);
    }

    void run(Bytes code, int depth) {
        if (depth > 10) return;
        for (std::size_t at = 0; at < code.size && !done_;) {
            if (++steps_ > 1000000) { done_ = true; return; } // damaged
            int b = code.u8(at++);
            if (b >= 32 || b == 28) {
                if (b == 28) { push(static_cast<float>(code.i16(at))); at += 2; }
                else if (b <= 246) push(static_cast<float>(b - 139));
                else if (b <= 250) push(static_cast<float>((b - 247) * 256 + code.u8(at++) + 108));
                else if (b <= 254) push(static_cast<float>(-(b - 251) * 256 - code.u8(at++) - 108));
                else { push(static_cast<float>(static_cast<std::int32_t>(code.u32(at))) / 65536); at += 4; }
                continue;
            }
            std::size_t i = 0;
            switch (b) {
            case 1: case 3: case 18: case 23: hints(); break;
            case 19: case 20: hints(); at += static_cast<std::size_t>(hints_ + 7) / 8; break;
            case 21: drop_width(n_ > 2); move(arg(0), arg(1)); break;
            case 22: drop_width(n_ > 1); move(arg(0), 0); break;
            case 4: drop_width(n_ > 1); move(0, arg(0)); break;
            case 5: for (; i + 2 <= n_; i += 2) line(arg(i), arg(i + 1)); break;
            case 6: case 7: for (; i < n_; i++) if ((b == 6) == (i % 2 == 0)) line(arg(i), 0); else line(0, arg(i)); break;
            case 8: for (; i + 6 <= n_; i += 6) curve(i); break;
            case 24: for (; i + 8 <= n_; i += 6) curve(i); line(arg(i), arg(i + 1)); break;
            case 25: for (; i + 8 <= n_; i += 2) line(arg(i), arg(i + 1)); curve(i); break;
            case 26: case 27: { // nearly vertical or horizontal curves, the first maybe slanted
                float slant = n_ % 4 ? arg(i++) : 0;
                for (; i + 4 <= n_; i += 4, slant = 0)
                    if (b == 26) curve({slant, arg(i)}, {arg(i + 1), arg(i + 2)}, {0, arg(i + 3)});
                    else curve({arg(i), slant}, {arg(i + 1), arg(i + 2)}, {arg(i + 3), 0});
                break;
            }
            case 30: turning(false); break;
            case 31: turning(true); break;
            case 10: call(local_, depth); continue; // these keep the stack
            case 29: call(font_.global_, depth); continue;
            case 11: return;
            case 14: drop_width(n_ == 1 || n_ == 5); done_ = true; break;
            case 15: variation_ = static_cast<int>(pop()); break;
            case 16: { // numbers that vary, then the changes of the first one, of the second one and so on
                const std::size_t v = static_cast<std::size_t>(std::max(variation_, 0)), n = static_cast<std::size_t>(std::max(pop(), 0.0f));
                static const std::vector<float> none;
                const std::vector<float> &factors = v < font_.factors_.size() ? font_.factors_[v] : none;
                const std::size_t all = n * (factors.size() + 1), first = n_ - std::min(n_, all);
                if (all <= n_)
                    for (std::size_t j = 0; j < n; j++)
                        for (std::size_t r = 0; r < factors.size(); r++) stack_[first + j] += factors[r] * stack_[first + n + j * factors.size() + r];
                n_ = std::min(n_, first + n);
                continue;
            }
            case 12: flex(code.u8(at++)); break;
            default: break;
            }
            n_ = 0;
        }
    }
};

void CffOutlines::add(int glyph, const Affine &to, Path &path) const {
    Charstring(*this, group(glyph), to, path).draw(glyphs_[glyph]);
}

} // namespace gesso::font
