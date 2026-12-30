// The benchmark harness. A benchmark file includes this and defines benchmarks:
//
//     BENCH(fill_circle) {
//         Canvas canvas(256, 256);          // set up once, not timed
//         b.items(256 * 256);               // optional: also report items per second
//         while (b.next()) {                // the timed part
//             canvas.fill_circle(128, 128, 100);
//             bench::keep(canvas.pixels()); // the compiler must assume this is used
//         }
//     }
#pragma once

namespace bench {

struct Runner;

class Bench {
public:
    void items(double per_iteration) { items_ = per_iteration; }
    bool next() {
        if (left_ > 0) {
            left_--;
            return true;
        }
        return lap();
    }

private:
    friend struct Runner; // in main.cpp
    bool lap();
    long long left_ = 0, count_ = 0;
    double items_ = 0;
};

struct Case {
    const char *name;
    void (*run)(Bench &);
    Case *next = nullptr;
    Case(const char *name, void (*run)(Bench &));
};

// Defined in another file, so the compiler cannot see that it does nothing
// (r++ has no inline assembly, the usual way). For a plain value, pass its address.
void keep(const void *p);

} // namespace bench

#define BENCH(name)                                          \
    static void bench_##name(bench::Bench &b);               \
    static bench::Case case_##name(#name, bench_##name);     \
    static void bench_##name(bench::Bench &b)
