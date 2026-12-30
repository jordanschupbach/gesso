#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_samplerless_texture_functions : require
#include "scene.glsl"

BETWEEN_SHADERS in uint tile_index;
layout(location = 0, index = 0) out vec4 result; // with the alpha multiplied in
// How much of what is there goes away, if the pass replaces it. Direct3D wants another shader for that.
#if defined DIRECT3D && !defined REPLACES
vec4 covered;
#else
layout(location = 0, index = 1) out vec4 covered;
#endif

// The exact area of the pixel that is covered, times the winding number. For each
// edge, that is what lies to its right within the pixel. tests/tiles.cpp has the
// same function.
float coverage(Tile tile, vec2 pixel) {
    float cover = float(tile.winding);
    for (uint i = tile.first; i < tile.first + tile.count; i++) {
        vec4 e = edge_at(i); // x0, y0, x1, y1
        float y0 = clamp(e.y, pixel.y, pixel.y + 1.0), y1 = clamp(e.w, pixel.y, pixel.y + 1.0);
        if (y0 == y1) continue;
        // The distances from the edge to the right side of the pixel, at both ends.
        float slope = (e.z - e.x) / (e.w - e.y), low = min(e.x, e.z), high = max(e.x, e.z);
        float a = pixel.x + 1.0 - clamp(e.x + (y0 - e.y) * slope, low, high);
        float b = pixel.x + 1.0 - clamp(e.x + (y1 - e.y) * slope, low, high);
        // The mean of the distance between them, where only 0 to 1 is in the pixel.
        float from = min(a, b), to = max(a, b), right;
        if (to - from < 1e-3) right = clamp((a + b) / 2.0, 0.0, 1.0);
        else {
            float c = clamp(from, 0.0, 1.0), d = clamp(to, 0.0, 1.0);
            right = ((d - c) * (d + c) / 2.0 + max(to, 1.0) - max(from, 1.0)) / (to - from);
        }
        cover += (y1 - y0) * right;
    }
    return abs(cover);
}

vec4 to_color(uint pixel) { return vec4(pixel & 255u, pixel >> 8 & 255u, pixel >> 16 & 255u, pixel >> 24) / 255.0; }

uint picture_at(uint i, bool is_kept) { return is_kept ? kept_at(i) : data_at(i); }

// The picture at that place, between its four closest pixels, as in src/cpu/sampler.h.
vec4 picture(uint start, bool is_kept, vec2 place) {
    uint sides = picture_at(start, is_kept);
    ivec2 last = ivec2(sides & 65535u, sides >> 16) - 1;
    vec2 p = floor(clamp(place, vec2(-1.0), vec2(last + 1)) * 256.0 + 0.5) / 256.0;
    ivec2 a = ivec2(floor(p)), b = clamp(a + 1, ivec2(0), last);
    vec2 t = p - floor(p);
    a = clamp(a, ivec2(0), last);
    uint row_a = start + 1u + uint(a.y * (last.x + 1)), row_b = start + 1u + uint(b.y * (last.x + 1));
    vec4 top = mix(to_color(picture_at(row_a + uint(a.x), is_kept)), to_color(picture_at(row_a + uint(b.x), is_kept)), t.x);
    vec4 bottom = mix(to_color(picture_at(row_b + uint(a.x), is_kept)), to_color(picture_at(row_b + uint(b.x), is_kept)), t.x);
    return mix(top, bottom, t.y);
}

vec4 layer_at(vec2 place) { return texelFetch(layer, ivec2(place), 0); }

// Between the four closest pixels, which are all there.
vec4 between_layer_at(vec2 place) {
    vec2 p = floor(place * 256.0 + 0.5) / 256.0, a = floor(p), t = p - a;
    return mix(mix(layer_at(a), layer_at(a + vec2(1, 0)), t.x), mix(layer_at(a + vec2(0, 1)), layer_at(a + vec2(1, 1)), t.x), t.y);
}

// See blur_step in src/gpu/tiles.h.
vec4 blurred(Shape shape, vec2 pixel) {
    vec4 sum = vec4(0);
    if (shape.color == 0u) {
        float side = shape.map_x.x;
        vec2 start = pixel * side + shape.map_origin, from = max(start, vec2(0)), to = min(start + side, shape.map_y);
        for (float y = from.y; y < to.y; y++)
            for (float x = from.x; x < to.x; x++) sum += layer_at(vec2(x, y));
        return sum / ((shape.kind & 64u) != 0u ? (to.x - from.x) * (to.y - from.y) : side * side);
    }
    vec2 way = shape.color == 1u ? vec2(1, 0) : vec2(0, 1), place = pixel + shape.map_origin;
    float at = dot(place, way), last = min(shape.map_y.y, shape.map_y.x - 1.0 - at);
    float all = 0.0;
    for (float i = max(-shape.map_y.y, -at); i <= last; i++) {
        float weight = exp(-i * i * shape.map_x.x);
        sum += layer_at(place + way * i) * weight;
        all += weight;
    }
    return (shape.kind & 64u) != 0u ? sum / max(all, 1e-30) : sum * shape.map_x.y;
}

void main() {
    Tile tile = tile_at(tile_index);
    Shape shape = shape_at(tile.shape);
    vec2 pixel = floor(gl_FragCoord.xy) + origin;
    covered = vec4(1);
    if ((shape.kind & 32u) != 0u) {
        result = blurred(shape, pixel);
        return;
    }

    vec2 inside = pixel - place_of(tile);
    float cover;
    if (tile.count == IS_MASK) {
        uint at = tile.first + uint(inside.x) + uint(inside.y) * uint(tile.winding & 65535);
        cover = float(data_at(at >> 2) >> (at & 3u) * 8u & 255u) / 255.0;
    } else cover = coverage(tile, inside);
    if ((shape.kind & 4u) != 0u) cover = 1.0 - abs(cover - 2.0 * floor(cover / 2.0) - 1.0); // evenodd
    cover = min(cover, 1.0);

    if ((shape.kind & 16u) != 0u) { // the layer has its colors in the right order already
        vec2 place = pixel * shape.map_x.x + shape.map_origin;
        vec4 pixel_there = (shape.kind & 64u) != 0u ? between_layer_at(place) : layer_at(place);
        if ((shape.kind & 128u) != 0u) pixel_there = ORDERED(to_color(shape.color)) * pixel_there.a;
        result = pixel_there * cover * float(shape.kind >> 8) / 255.0;
        covered = vec4(cover);
        return;
    }
    uint color = shape.color, kind = shape.kind & 3u;
    if (kind != 0u) {
        vec2 p = shape.map_x * pixel.x + shape.map_y * pixel.y + shape.map_origin;
        if (kind == 3u) {
            result = ORDERED(picture(color, (shape.kind & 8u) != 0u, p) * cover * float(shape.kind >> 8) / 255.0);
            return;
        }
        float t = kind == 1u ? p.x : length(p);
        color = data_at(color + uint(clamp(t, 0.0, 1.0) * 1023.0 + 0.5));
    }
    result = ORDERED(to_color(color) * cover);
}
