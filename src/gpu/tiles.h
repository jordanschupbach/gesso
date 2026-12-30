// Prepares scenes for GPUs. Every GPU backend uses this and the same shader code.
//
// Each shape is cut into tiles of 16 x 16 pixels. A tile has the parts of the
// edges that are inside it, and the winding number at its top left corner. Both
// together give the exact area that is covered in each of its pixels, without
// looking at the rest of the shape: see coverage in shaders/. Tiles without
// edges are left out if they are empty, and joined to wide ones if they are full.
//
// A group of draws is drawn into a layer, an image of its own. Then the tiles of the shape in
// which it is shown copy it to the layer below. So the tiles are drawn in several passes. Blurs
// are more passes in between, each with a single tile.
//
// Small letters have one tile each, of any size, and a mask with an alpha for each pixel.
#pragma once
#include "flatten.h"
#include "gesso.h"
#include "glyphs.h"
#include "gradient.h"
#include "groups.h"
#include "gpu/pictures.h"
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace gesso::gpu {

constexpr int tile_size = 16;

// These have the same layout in shaders.
struct Tile {
    std::uint32_t place;    // of the top left corner, in pixels: see place_of
    std::uint32_t width;    // in pixels; the height is tile_size, except for masks
    std::uint32_t first;    // of its edges, or the first byte of a mask in Frame::data
    std::uint32_t count;    // or is_mask
    std::int32_t winding;   // at the top left corner; or the bytes in a row of the mask + 65536 * height
    std::uint32_t shape;    // its index
};
constexpr std::uint32_t is_mask = 0xffffffff;
// Places can be outside of the canvas, since blurs show what is there.
constexpr int place_offset = 16384;
constexpr std::uint32_t place_of(int x, int y) { return static_cast<std::uint32_t>(x + place_offset) | static_cast<std::uint32_t>(y + place_offset) << 16; }
constexpr int left_of(const Tile &t) { return static_cast<int>(t.place & 65535) - place_offset; }
constexpr int top_of(const Tile &t) { return static_cast<int>(t.place >> 16) - place_offset; }
constexpr int height_of(const Tile &t) { return t.count == is_mask ? t.winding >> 16 : tile_size; }
// A part of an edge, from the top left corner of its tile. One that goes down
// adds 1 to the winding number to its right, one that goes up subtracts 1.
struct Edge {
    float x0, y0, x1, y1;
};
struct Shape {
    float map[6];        // Shading::map
    std::uint32_t color; // a pixel, or the index in Frame::data of its ramp or picture
    std::uint32_t kind;  // Shading::Kind, + 4 for FillRule::evenodd, + 8 if the index is one of
                         // the kept pictures instead, + 256 * the alpha of a picture or layer,
                         // + some of these:
};
constexpr std::uint32_t show_layer = 16;     // the source of the pass, at pixel * map[0] + (map[4], map[5])
constexpr std::uint32_t between_pixels = 64; // where the place there is between pixels
constexpr std::uint32_t only_alpha = 128;    // and in the color of the shape
// A step of a blur; the color says which one. The place in the source is pixel * f + (map[4], map[5]).
//   0  the mean of squares: map has f = the length of their sides, 0, and the size of the source
//   1  the filter from left to right, f = 1: map has 1 / (2 * sigma^2), 1 / the sum of the
//      weights, the size of the source in that direction, and the radius
//   2  the same from top to bottom
constexpr std::uint32_t blur_step = 32;
constexpr std::uint32_t only_inside = 64; // for steps: see BlurSteps

// Tiles that are drawn one after the other into the same layer.
struct Pass {
    std::uint32_t first, count; // there can be none
    int layer;                  // 0 is the target
    int source;                 // another layer, or the target, which its tiles show
    bool clear;                 // whether this area has to be cleared first
    Area area;                  // nothing may be drawn outside; it can be empty
    int x, y;                   // the pixel of the canvas that is the first one of the layer
    bool replace = false;       // tiles take the place of what is there, also if they are translucent
};

struct Frame {
    std::vector<Tile> tiles; // in the order in which they have to be drawn
    std::vector<Pass> passes; // the first and the last one are for the target
    bool reads_target;        // whether that is the source of a pass
    int layers;               // that are needed, without the target
    int layer_width, layer_height; // at least
    std::vector<Edge> edges;
    std::vector<Shape> shapes;
    // 1024 colors for each gradient, masks, and the part that is seen of pictures that are not
    // kept: its width + 65536 * height, and the pixels.
    std::vector<std::uint32_t> data;
    // The backend has a buffer that keeps pictures from frame to frame. If its size, in units
    // of 32 bits, is another one now, it needs a new buffer. Then it writes the uploads.
    std::uint32_t kept_size = 0;
    std::vector<KeptPictures::Upload> uploads;
};

// How large to make layers: a little larger, so that they do not have to grow in every frame.
constexpr int layer_side(int needed, int limit) {
    const int side = (needed + 255) / 256 * 256;
    return side > limit && needed <= limit ? limit : side;
}

class Tiler {
public:
    // Replaces what is in the frame. The sides may have up to 32768 pixels. If shaders cannot read
    // the target, scenes that need that are drawn into a layer first. That makes no difference
    // if there is only a single color below the scene.
    void build(const Scene &scene, int width, int height, Frame &frame, bool can_read_target = true);
    // To be called once the frame has been drawn. Without that, the next one writes all
    // pictures again.
    void finished() { finished_ = true; }
    void limit_kept(std::uint32_t size) { kept_.limit(size); } // of the buffer with the pictures

private:
    struct Cell {
        std::int32_t change; // of the winding number, compared with the cell to the left
        std::uint32_t count; // of edges
        std::uint32_t next;  // where the next edge goes in the frame
    };
    struct Part {
        std::size_t cell;
        Edge edge;
    };

    struct Group {
        const Scene::Draw *draw; // null if the group makes no difference
        Area outside, shown;     // what could be drawn before, and what the shape covers of it
        Polylines shape;
        std::size_t first_tile, first_pass, first_use;
        bool read; // before it is complete, so the layer has all that could be drawn
    };

    bool begin();
    bool begin_group(const Scene::Draw &draw, bool read, Frame &frame);
    void open_layer(const Scene::Draw &draw, const Area &shown, bool read, Frame &frame);
    void blur_behind(const Scene::Draw &draw, Frame &frame);
    void end_group(Frame &frame);
    void start_pass(Frame &frame, int layer, int source, bool clear, const Area &area);
    void place_layer(Frame &frame, std::size_t first_pass, int layer, const Area &area);
    bool show_plain(const Group &group, const Area &drawn, Frame &frame);
    bool show_effects(const Group &group, const Area &drawn, Frame &frame);
    bool show_blurred(const Group &group, float amount, Vec2 offset, const Color *color, const Area &drawn, Frame &frame);
    bool show_steps(const Group &group, const Blur &blur, const BlurSteps &steps, Vec2 offset, const Color *color, int source, const Area &in_source,
                    Frame &frame);
    bool show_exactly(const Group &group, int source, const Area &area, Shape shape, Frame &frame);
    void add_step(int layer, int source, const Area &area, const Shape &shape, Frame &frame);
    static void finish_pass(Frame &frame) {
        frame.passes.back().count = static_cast<std::uint32_t>(frame.tiles.size()) - frame.passes.back().first;
    }
    static Area area_of(const Frame &frame, std::size_t first_tile, std::size_t last_tile);
    void line(Vec2 a, Vec2 b);
    void clip_x(double x0, double y0, double x1, double y1);
    void walk(double x0, double y0, double x1, double y1);
    void finish(Frame &frame, FillRule rule);
    void polygon(FillRule rule, Frame &frame);
    void pictures(Frame &frame);
    void mask(Glyphs::Mask &mask, int x, int y, bool is_new, Frame &frame);

    bool row_exists(int y) const { return y >= top_ && y < bottom_; }
    Cell &cell(int x, int y) {
        return cells_[static_cast<std::size_t>(y - top_) * static_cast<std::size_t>(right_ - left_) +
                      static_cast<std::size_t>(x - left_)];
    }
    void add(int x, int y, double x0, double y0, double x1, double y1);

    std::vector<Group> groups_; // that have not ended
    int layer_ = 0;             // that is drawn into
    Area canvas_ = {}, limits_ = {}; // all of it, and the part that can be seen of the current group

    Polylines lines_, polygon_;
    int left_ = 0, top_ = 0, right_ = 0, bottom_ = 0; // of the cells that the polygon can touch, in tiles
    std::vector<Cell> cells_;
    std::vector<Part> parts_;
    Glyphs glyphs_;

    struct PictureUse {
        Shading shading;
        Area limits;
        std::size_t shape, first_tile, last_tile; // in the frame
    };
    std::vector<PictureUse> uses_;
    KeptPictures kept_;
    KeptPictures::Needs needs_;
    bool finished_ = true;

    struct Piece {
        int left, top, right, bottom;
        std::uint32_t place; // in Frame::data
    };
    struct Used {
        std::size_t pixels = 0; // of all pieces
        std::vector<Piece> pieces;
    };
    std::unordered_map<const Image *, Used> images_; // those in Frame::data
    void piece(const PictureUse &use, Frame &frame);
};

} // namespace gesso::gpu
