// Groups of draws, for every backend.
#pragma once
#include "flatten.h"
#include "gesso.h"
#include <vector>

namespace gesso {

inline bool begins_group(const Scene::Draw &draw) {
    return draw.kind == Scene::Draw::Kind::group || draw.kind == Scene::Draw::Kind::clipped_group;
}
unsigned group_alpha(const Scene::Draw &draw); // from 0 to 255
// Whether the group looks the same as its draws do without it.
bool is_plain_group(const Scene::Draw &draw);
// The index of the draw that ends the group which this one begins, or of the last draw.
std::size_t end_of_group(const Scene &scene, std::size_t begin);

// For each draw that begins a group, whether something in it blurs what is behind, so that the
// group has to be read before it is complete. The last one is for the scene itself. Empty if
// nothing does that.
std::vector<char> find_read_groups(const Scene &scene);

// The blur of a group itself, or of what is behind, or 0, and its shadow, or null if there is none to be seen.
float group_blur(const Scene::Draw &draw);
const Shadow *group_shadow(const Scene::Draw &draw);
inline bool has_effects(const Scene::Draw &draw) { return group_blur(draw) > 0 || group_shadow(draw); }
// Of the shadow, of what is blurred already.
float shadow_blur(const Scene::Draw &draw);

// Makes the polygon in which the group, or what is behind, is shown, and returns what it covers of that area.
// Lines is only memory to use again.
Area outline_group(const Scene::Draw &draw, const Area &within, Polylines &lines, Polylines &polygon);

// What of a group with effects matters for that area, which may be outside of the canvas.
Area area_with_effects(const Scene::Draw &draw, const Area &shown, const Area &canvas);

// How to blur. If factor is not 1, the picture is made smaller first: each pixel becomes the mean
// of a square of so many pixels, one of whose corners is at (0, 0). Then it is filtered in both
// directions with the weights exp(-i * i / (2 * sigma * sigma)) for i up to the radius, and
// shown in its old size, as pictures are.
struct Blur {
    explicit Blur(float of); // from 0 to 300
    int factor, radius;
    float sigma; // in smaller pixels
};

// The pixels to work out, in smaller ones. The last area has a border of pixels that are 0,
// except where nothing further outside is shown.
struct BlurSteps {
    Area small;  // the picture, made smaller
    Area across; // filtered from left to right
    Area result; // and then from top to bottom
    // Whether nothing is known about pixels outside of the picture, so that means are only taken of
    // those inside. Otherwise the ones outside are 0.
    bool only_inside = false;
    bool empty() const { return across.empty() || result.empty(); }
};
// For what is drawn in that area, moved by the offset.
BlurSteps blur_steps(const Blur &blur, const Area &drawn, const Area &shown, Vec2 offset);
// To blur what is behind a shape that covers the area shown, which is part of all there is.
BlurSteps blur_steps_behind(const Blur &blur, const Area &shown, const Area &all);
// The place in smaller pixels, from the start of the result, of the pixel (0, 0) of the canvas.
Vec2 place_of_result(const Blur &blur, const Area &result, Vec2 offset);
// Where the result can be shown: all four pixels that are closest exist.
Area reach_of_result(const Blur &blur, const Area &result, Vec2 offset);

} // namespace gesso
