#version 450
#extension GL_GOOGLE_include_directive : require
// One touch control, drawn over the picture already on the target, with the scissor around its circle: most of the
// screen has no control, and testing them at every pixel took 3% of a Mali-G57's fragment work. White (crop.x: 1 in SDR,
// the UI's white as the HDR target encodes it), with the circle's coverage as alpha, blended over the target (src
// alpha, 1 - src alpha): the same result as present.frag's mix() of each circle. Same set and push constants.
#include "controls.glsl"
layout(push_constant) uniform P {
    vec4 rot;   // mat2 columns (x, y) (z, w)
    vec4 off;   // xy: rot offset; z: number of circles; w: target width / height (upright)
    vec4 box;
    vec4 crop;  // x: the target's white; y: which circle
} p;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
void main() {
    vec2 up = mat2(p.rot.xy, p.rot.zw) * uv + p.off.xy;
    int i = int(p.crop.y);
    vec4 s = ov.shape[i];
    vec2 v = vec2((up.x - s.x) * p.off.w, up.y - s.y);
    float d = length(v), a = 0.0;
    if (d < s.z)
        a = label_at(ov.label[i >> 2][i & 3], v / s.z) ? min(1.0, s.w * 3.0) : s.w;
    else if (d < s.z + 0.005)
        a = min(1.0, s.w * 3.0);
    color = vec4(vec3(p.crop.x), a);
}
