#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_samplerless_texture_functions : require
#include "scene.glsl"

// Two triangles for each tile.
BETWEEN_SHADERS out uint tile_index;

void main() {
    const vec2 corners[6] = vec2[](vec2(0, 0), vec2(1, 0), vec2(0, 1), vec2(0, 1), vec2(1, 0), vec2(1, 1));
    tile_index = uint(VERTEX / 6);
    Tile tile = tile_at(tile_index);
    vec2 place = place_of(tile) - origin + corners[VERTEX % 6] * vec2(tile.width, tile.count == IS_MASK ? tile.winding >> 16 : 16);
    gl_Position = vec4(place / canvas * 2 - 1, 0, 1);
#ifdef DIRECT3D
    gl_Position.y = -gl_Position.y; // there, y goes up
#endif
}
