#version 450
#extension GL_GOOGLE_include_directive : require
/* layer: see layer.vert; the same dot as tiles.vert and tiles.frag give, one texel a pixel */
#include "common.glsl"
layout(location = 0) in vec2 v_p;
layout(location = 1) flat in int v_first;
layout(location = 0) out vec4 o;
#include "tiles_colour.glsl"

/* a / b rounded down, b > 0; both far below 2^21, so the half keeps a rounded quotient on the right side */
int down(int a, int b) { return int(floor((float(a) + 0.5) / float(b))); }

void main()
{
    vec2 hh = nshvc_half(v_p);    /* before anything discards */
    vec2 at = u.f[4].xy * v_p + u.f[4].zw;
    ivec2 at8 = ivec2(floor(at / 8.0)), map = u.i[1].xy, big = u.i[1].zw >> 4;    /* big: 1 where a tile is 16 */
    ivec2 t = at8 >> big, sub = at8 & big;
    if (u.i[2].z != 0)
        t -= map * ivec2(down(t.x, map.x), down(t.y, map.y));
    else if (t.x < 0 || t.y < 0 || t.x >= map.x || t.y >= map.y)
        discard;
    uint e = texelFetch(ti1, t, 0).r;
    if (int((e >> 19) & 1u) != v_first)
        discard;
    vec2 in8 = at - vec2(at8 * 8);
    if (((e >> 20) & 1u) != 0u) {
        sub.x = big.x - sub.x;
        in8.x = 8.0 - in8.x;
    }
    if (((e >> 21) & 1u) != 0u) {
        sub.y = big.y - sub.y;
        in8.y = 8.0 - in8.y;
    }
    int tile = int(e & 0xFFFFu) + sub.x + 16 * sub.y, side = 8 * u.i[2].x;
    if (tile >= u.i[6].z)
        discard;
    int row = down(tile, u.i[2].y);
    ivec2 q = clamp(ivec2(floor(in8 * float(u.i[2].x))), ivec2(0), ivec2(side - 1));
    uint c = texelFetch(ti0, ivec2(tile - row * u.i[2].y, row) * side + q, 0).r;
    if (c == 0u)
        discard;
    o = nshvc_maths(colour(c, (e >> 16) & 7u, row_palette(v_p)), u.f[3].x, v_p, hh);
}
