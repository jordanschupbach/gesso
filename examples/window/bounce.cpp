// An animation. Click to add balls, Space pauses, Escape ends.
#include "gesso_window.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>

using namespace gesso;

struct Ball {
    Vec2 at, speed;
    float radius;
    Color color;
};

static float random(float from, float to) {
    return from + (to - from) * static_cast<float>(std::rand()) / static_cast<float>(RAND_MAX);
}

static Ball new_ball(Vec2 at) {
    const std::uint32_t colors[] = {0xd1495b, 0x00798c, 0xedae49, 0x2e4057, 0x66a182};
    return {at, {random(-300, 300), random(-300, 0)}, random(15, 50), rgb(colors[std::rand() % 5])};
}

static void move(Ball &b, float seconds, Vec2 size) {
    b.speed.y += 600 * seconds;
    b.at = b.at + b.speed * seconds;
    if (b.at.x < b.radius) b.at.x = b.radius, b.speed.x = -b.speed.x;
    if (b.at.x > size.x - b.radius) b.at.x = size.x - b.radius, b.speed.x = -b.speed.x;
    if (b.at.y > size.y - b.radius) b.at.y = size.y - b.radius, b.speed.y = -std::max(b.speed.y * 0.9f, 500.0f);
}

static void draw(Scene &scene, const Ball &b, float floor) {
    float height = std::max(floor - b.at.y - b.radius, 0.0f), fade = 1 / (1 + height / 80);
    scene.fill(Path().circle({0, 0}, 1), RadialGradient{{0, 0}, 1, {{0, rgb(0, 0.4f * fade)}, {1, rgb(0, 0)}}},
               Affine::translate({b.at.x, floor - 4}) * Affine::scale(b.radius * (1.6f - 0.5f * fade), 7));
    Color c = b.color, light = {c.r * 0.4f + 0.6f, c.g * 0.4f + 0.6f, c.b * 0.4f + 0.6f};
    scene.fill(Path().circle(b.at, b.radius),
               RadialGradient{b.at - Vec2{0.35f, 0.4f} * b.radius, b.radius * 1.4f, {{0, light}, {0.6f, c}, {1, c}}});
}

int main() {
    auto window = open_window({.title = "gesso: bounce"});
    auto renderer = best_renderer(*window);
    std::printf("%s\n", renderer->name().c_str());
    std::vector<Ball> balls;
    for (int i = 0; i < 12; i++) balls.push_back(new_ball({random(100, 700), random(50, 300)}));

    using Clock = std::chrono::steady_clock;
    Clock::time_point last = Clock::now();
    bool paused = false;
    while (window->next_frame()) {
        for (const Event &e : window->events()) {
            if (e.type == Event::Type::button_down) balls.push_back(new_ball(e.position));
            if (e.type == Event::Type::key_down && e.key == Key::space) paused = !paused;
            if (e.type == Event::Type::key_down && e.key == Key::escape) return 0;
        }
        const Image &frame = window->frame();
        Vec2 size = {static_cast<float>(frame.width), static_cast<float>(frame.height)};
        Clock::time_point now = Clock::now();
        // A window that was hidden for a while must not make one huge step.
        float seconds = std::min(std::chrono::duration<float>(now - last).count(), 0.05f);
        last = now;

        Scene scene;
        for (Ball &b : balls) {
            if (!paused) move(b, seconds, size);
            draw(scene, b, size.y);
        }
        renderer->show(scene, rgb(0xfaf6ee), *window);
    }
}
