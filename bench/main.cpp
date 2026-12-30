// The benchmark runner. Usage: gesso-bench [NAME...]
//   NAME   only run benchmarks with NAME in their name
//
// Each benchmark runs in batches long enough for the clock, many times over.
// The best batch is the figure to compare: other programs only ever add time.
// The median shows how much they did.
#include "bench.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

using Clock = std::chrono::steady_clock;

static constexpr double batch_ns = 10e6;
static constexpr std::size_t batches = 30;

static bench::Case *first, **last = &first;
static std::vector<double> times; // nanoseconds per iteration, one for each batch
static Clock::time_point start;

bench::Case::Case(const char *name, void (*run)(Bench &)) : name(name), run(run) {
    *last = this;
    last = &next;
}

void bench::keep(const void *) {}

// Ends a batch and starts the next one; false after the last.
bool bench::Bench::lap() {
    double ns = std::chrono::duration<double, std::nano>(Clock::now() - start).count();
    if (!count_) count_ = 1; // the first call: nothing has run yet
    else if (times.empty() && ns < batch_ns / 2) // still looking for the size of a batch
        count_ = std::max(count_ * 2, static_cast<long long>(static_cast<double>(count_) * std::min(batch_ns / std::max(ns, 1.0), 100.0)));
    else times.push_back(ns / static_cast<double>(count_));
    if (times.size() == batches) return false;
    left_ = count_ - 1;
    start = Clock::now();
    return true;
}

struct bench::Runner {
    static void run(const Case &c) {
        Bench b;
        times.clear();
        c.run(b);
        if (times.empty()) {
            std::printf("%-32s never called b.next()\n", c.name);
            return;
        }
        std::sort(times.begin(), times.end());
        double best = times.front(), median = times[times.size() / 2];
        std::printf("%-32s %14.2f %14.2f", c.name, best, median);
        if (b.items_ > 0) std::printf(" %14.1f", b.items_ / best * 1e3);
        std::printf("\n");
        std::fflush(stdout);
    }
};

static bool selected(const char *name, char **filters) {
    if (!*filters) return true;
    for (; *filters; filters++)
        if (std::strstr(name, *filters)) return true;
    return false;
}

int main(int, char **argv) {
    int ran = 0;
    std::printf("%-32s %14s %14s %14s\n", "benchmark", "best ns", "median ns", "M items/s");
    for (bench::Case *c = first; c; c = c->next)
        if (selected(c->name, argv + 1)) bench::Runner::run(*c), ran++;
    if (!ran) std::printf("no benchmark has such a name\n");
    return !ran;
}
