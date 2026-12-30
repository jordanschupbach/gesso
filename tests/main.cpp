// The test runner. Usage: gesso-test [-v] [NAME...]
//   -v     print the name of each test before it runs, which also finds a crash
//   NAME   only run tests with NAME in their name
#include "test.h"
#include <cstring>
#include <exception>

static test::Case *first, **last = &first;
static int checks, failures;

test::Case::Case(const char *name, void (*run)()) : name(name), run(run) {
    *last = this;
    last = &next;
}

void test::report(bool ok, const char *file, int line, const std::string &message) {
    checks++;
    if (ok) return;
    failures++;
    std::printf("%s:%d: %s\n", file, line, message.c_str());
}

static bool selected(const char *name, char **filters) {
    if (!*filters) return true;
    for (; *filters; filters++)
        if (std::strstr(name, *filters)) return true;
    return false;
}

int main(int, char **argv) {
    int ran = 0, failed = 0;
    bool verbose = argv[1] && !std::strcmp(argv[1], "-v");
    char **filters = argv + 1 + verbose;
    for (test::Case *c = first; c; c = c->next) {
        if (!selected(c->name, filters)) continue;
        int before = failures;
        if (verbose) std::printf("%s\n", c->name), std::fflush(stdout);
        try {
            c->run();
        } catch (const std::exception &e) {
            failures++;
            std::printf("uncaught exception: %s\n", e.what());
        } catch (...) {
            failures++;
            std::printf("uncaught exception\n");
        }
        ran++;
        if (failures > before) {
            failed++;
            std::printf("FAILED %s\n", c->name);
        }
    }
    std::printf("%d tests, %d checks, %d failed\n", ran, checks, failed);
    if (!ran) std::printf("no test has such a name\n");
    return failed || !ran;
}
