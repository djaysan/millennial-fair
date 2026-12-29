#version 450
#extension GL_GOOGLE_include_directive : require
/* layer: a tile layer's rectangle as two rectangles, one at the depth of each priority, whose dots look their tile up
   themselves (layer.frag). The engine's tiles.vert makes a square for each tile; the Switch takes about a microsecond for
   each square, and a layer that scrolls by the line has 40 to 80 a line. The block is tiles.vert's; no offset-per-tile */
#include "common.glsl"
layout(location = 0) out vec2 v_p;
layout(location = 1) flat out int v_first;      /* 1: the tiles of priority 1 */
void main()
{
    v_first = gl_InstanceIndex == 0 ? 1 : 0;    /* the nearer first, so that it hides the other */
    v_p = mix(u.f[2].xy, u.f[2].zw, corner(gl_VertexIndex));
    gl_Position = clip_at(v_p, v_first != 0 ? u.f[3].z : u.f[3].y);
}
