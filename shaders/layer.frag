#version 450
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_samplerless_texture_functions : require
// A CPU layer: the pixels the framebuffer wrote between triangle batches (alpha 1), drawn over
// the frame without touching depth.
layout(set = 0, binding = 2) uniform texture2D textures[];
layout(push_constant) uniform Push { vec2 inverse_size; uint layer; uint unused; } push;
layout(location = 0) out vec4 out_color;
void main() {
    vec4 c = texelFetch(textures[push.layer], ivec2(gl_FragCoord.xy), 0);
    if (c.a < 0.5) discard;
    out_color = vec4(c.rgb, 1.0);
}
