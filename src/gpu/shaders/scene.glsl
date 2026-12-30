// The data of src/gpu/tiles.h, which explains it. Vulkan reads it from memory,
// Direct3D 12 from buffers, and OpenGL 3.3 from textures; the rest of the shaders
// is the same for all.
//
// Canvas is the size of the image to draw into, and origin the place of its first pixel.
struct Tile {
    uint place, width, first, count;
    int winding;
    uint shape;
};
#define IS_MASK 0xffffffffu // as the count
vec2 place_of(Tile tile) { return vec2(tile.place & 65535u, tile.place >> 16) - 16384.0; }
struct Shape {
    vec2 map_x, map_y, map_origin;
    uint color, kind;
};

#if defined DIRECT3D // compiled like for Vulkan, then translated

#define VERTEX (gl_VertexIndex + int(first_vertex)) // there, it is counted from 0 in each pass
#define BETWEEN_SHADERS layout(location = 0) flat
#define ORDERED(c) (c)

layout(binding = 0, std430) readonly buffer Tiles { Tile tiles[]; };
layout(binding = 1, std430) readonly buffer Edges { vec4 edges[]; };
layout(binding = 2, std430) readonly buffer Shapes { Shape shapes[]; };
layout(binding = 3, std430) readonly buffer Data { uint data[]; };
layout(binding = 4, std430) readonly buffer Kept { uint kept[]; };
layout(binding = 5) uniform texture2D layer; // the source of the pass
layout(push_constant, std430) uniform Constants { vec2 canvas, origin; uint first_vertex; };

Tile tile_at(uint i) { return tiles[i]; }
vec4 edge_at(uint i) { return edges[i]; }
Shape shape_at(uint i) { return shapes[i]; }
uint data_at(uint i) { return data[i]; }
uint kept_at(uint i) { return kept[i]; }

#elif defined VULKAN

#define VERTEX gl_VertexIndex
#define BETWEEN_SHADERS layout(location = 0) flat
#define ORDERED(c) (c)

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Tiles { Tile at[]; };
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Edges { vec4 at[]; };
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Shapes { Shape at[]; };
layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Data { uint at[]; };

layout(binding = 0) uniform texture2D layer; // the source of the pass
layout(push_constant, std430) uniform Constants {
    Tiles tiles;
    Edges edges;
    Shapes shapes;
    Data data, kept;
    vec2 canvas, origin;
};

Tile tile_at(uint i) { return tiles.at[i]; }
vec4 edge_at(uint i) { return edges.at[i]; }
Shape shape_at(uint i) { return shapes.at[i]; }
uint data_at(uint i) { return data.at[i]; }
uint kept_at(uint i) { return kept.at[i]; }

#else

#define VERTEX gl_VertexID
#define BETWEEN_SHADERS flat

uniform usamplerBuffer tiles, shapes, data, kept;
uniform samplerBuffer edges;
uniform sampler2D layer; // the source of the pass
uniform vec2 canvas, origin;
uniform bool bgra; // draw into an image where red and blue are swapped
#define ORDERED(c) (bgra ? (c).bgra : (c))

Tile tile_at(uint i) {
    int at = int(i) * 3;
    uvec2 a = texelFetch(tiles, at).xy, b = texelFetch(tiles, at + 1).xy, c = texelFetch(tiles, at + 2).xy;
    return Tile(a.x, a.y, b.x, b.y, int(c.x), c.y);
}
vec4 edge_at(uint i) { return texelFetch(edges, int(i)); }
Shape shape_at(uint i) {
    uvec4 a = texelFetch(shapes, int(i) * 2), b = texelFetch(shapes, int(i) * 2 + 1);
    return Shape(uintBitsToFloat(a.xy), uintBitsToFloat(a.zw), uintBitsToFloat(b.xy), b.z, b.w);
}
uint data_at(uint i) { return texelFetch(data, int(i)).x; }
uint kept_at(uint i) { return texelFetch(kept, int(i)).x; }

#endif
