#version 450
// ATI3DCIF C3D_VTCF triangles in framebuffer pixels. The fragment shader reads the triangle's
// three vertices itself (SoftwareFramebuffer::rasterize_triangle's edge functions), so only the
// position and the triangle's index pass through here. The draw is non-indexed with three
// vertices per triangle from a multiple of three, so the first vertex's index / 3 is the
// triangle's index in the frame's vertex buffer.
layout(location = 0) in vec2 in_xy;
layout(push_constant) uniform Push { vec2 inverse_size; uint layer; uint unused; } push;
layout(location = 0) flat out uint v_triangle;
void main() {
    gl_Position = vec4(in_xy * push.inverse_size * 2.0 - 1.0, 0.5, 1.0);
    v_triangle = uint(gl_VertexIndex) / 3u;
}
