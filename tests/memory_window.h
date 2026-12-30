// A window that only exists in memory, for tests and benchmarks of renderers.
#pragma once
#include "gesso_window.h"

struct MemoryWindow : gesso::Window {
    MemoryWindow(int width, int height, bool bgra) : image(width, height), shown(image.pixels.size()), bgra(bgra) {}
    bool next_frame() override { return true; }
    bool next_event(double) override { return true; }
    const std::vector<gesso::Event> &events() const override { return none; }
    gesso::Image &frame() override { return image; }
    void present() override { shown = image.pixels; }
    void present(const std::function<void(std::uint32_t *, bool)> &draw) override { draw(shown.data(), bgra); }
    std::string clipboard() override { return copied; }
    void set_clipboard(const std::string &text) override { copied = text; }
    float scale() const override { return 1; }

    gesso::Image image;
    std::vector<std::uint32_t> shown;
    bool bgra;
    std::string copied;
    std::vector<gesso::Event> none;
};
