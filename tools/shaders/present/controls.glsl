// What present.frag and overlay.frag share: the touch controls' data and their letters.
layout(set = 0, binding = 0) uniform sampler2D src;
layout(set = 0, binding = 1) uniform Overlay {
    vec4 shape[32];
    uvec4 cell[8];
    uvec4 label[8];  // a word per circle: its letters (label_at)
} ov;
// The button's letters: at most two, 5x7 pixels each, centred in its circle. `code` is (first + 1) | (second + 1)
// << 8 into "ABXYRLZ+-" (platform_android_input.cpp), 0: none; `l` the position from the circle's centre in radii (y down).
const uint kGlyphLo[9] = uint[9](0x231fc62eu, 0x231f463eu, 0x22a22a31u, 0x08422a31u, 0x254f463eu, 0x21084210u, 0x2082083fu, 0x084f9080u, 0x000f8000u);  // rows 0-5, 5 bits each
const uint kGlyphHi[9] = uint[9](0x11u, 0x1eu, 0x11u, 0x04u, 0x11u, 0x1fu, 0x1fu, 0x00u, 0x00u);  // row 6
bool label_at(uint code, vec2 l) {
    uint g0 = code & 255u, g1 = (code >> 8) & 255u;
    if (g0 == 0u || g0 > 9u || g1 > 9u) return false;
    float n = g1 != 0u ? 2.0 : 1.0;
    float px = g1 != 0u ? 0.13 : 0.16;              // a font pixel, in radii: the letters stay well inside the circle
    vec2 q = l / px + vec2(6.0 * n - 1.0, 7.0) * 0.5;  // font pixels from the text's top left (a pixel between letters)
    if (q.x < 0.0 || q.y < 0.0 || q.x >= 6.0 * n - 1.0 || q.y >= 7.0) return false;
    int col = int(q.x), row = int(q.y), which = col / 6, c = col - which * 6;
    if (c > 4) return false;
    uint g = (which == 0 ? g0 : g1) - 1u;
    uint bits = row < 6 ? (kGlyphLo[g] >> uint(row * 5)) & 31u : kGlyphHi[g];
    return ((bits >> uint(4 - c)) & 1u) != 0u;
}
