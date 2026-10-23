#version 450
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_samplerless_texture_functions : require
// SoftwareFramebuffer::rasterize_triangle per pixel: the same edge-function barycentrics at the
// pixel centre, the same inclusive coverage test (-1e-5), the same interpolation, depth, shading
// and sample_texture rules. Conservative rasterisation brings every pixel the triangle touches
// here; the coverage test then keeps exactly the software rasteriser's pixels. `precise` keeps
// the compiler from fusing or reordering the arithmetic, so it rounds as the CPU's does.
//
// One draw holds triangles with different textures, so a subgroup can index the array with
// different slots. Fetches go straight to the array element: wrapping it in a sampler2D
// constructor leaves the image operand undecorated, and drivers then take one lane's descriptor
// for the whole subgroup (out-of-bounds fetches and VK_ERROR_DEVICE_LOST on NVIDIA).
struct Vertex { float x, y, z, w, s, t, r, g, b, a; uint texture, flags; };
layout(set = 0, binding = 2) uniform texture2D textures[];
layout(std430, set = 0, binding = 1) readonly buffer Vertices { Vertex vertices[]; };
layout(location = 0) flat in uint v_triangle;
layout(location = 0) out vec4 out_color;

const uint PERSPECTIVE = 1u, BILINEAR = 2u, MASKED = 4u, DECAL = 8u, TEXTURED = 16u;
// Depth is the camera depth (plus the decal bias) scaled by 2^-32, an exact power of two.
const float DEPTH_SCALE = 1.0 / 4294967296.0;

vec4 fetch(uint index, int x, int y) {
    return texelFetch(textures[nonuniformEXT(index)], ivec2(x, y), 0);
}
// Euclidean remainder in integers (GLSL's % is undefined for negative operands, and a float
// floor(c / dim) can land one below an exact quotient).
int wrap(int c, int dim) { return c >= 0 ? c % dim : dim - 1 - ((-c - 1) % dim); }

// a / b rounded as IEEE division rounds it (the CPU's): GPU division is only accurate to a few
// ULP, which is enough to land a texel on the other side of a wrap seam. One residual step
// with exact fused multiply-adds corrects the approximate quotient.
float div(float a, float b) {
    precise float y = 1.0 / b;
    precise float q = a * y;
    precise float r = fma(-q, b, a);
    precise float result = fma(r, y, q);
    return result;
}

// sample_texture: nearest or bilinear with wrapping; a masked texel (alpha 0, a CEL texel with
// bit 15 clear) under the nearest quadrant rejects the pixel, and masked neighbours drop out of
// the bilinear weights.
bool sample_texture(uint index, float u, float v, bool bilinear, bool masked, out vec3 color) {
    ivec2 size = textureSize(textures[nonuniformEXT(index)], 0);
    int w = size.x, h = size.y;
    precise float uf = u - floor(u);
    precise float vf = v - floor(v);
    if (!bilinear) {
        vec4 t = fetch(index, clamp(int(uf * float(w)), 0, w - 1), clamp(int(vf * float(h)), 0, h - 1));
        if (masked && t.a < 0.5) return false;
        color = round(t.rgb * 255.0);
        return true;
    }
    precise float fx = uf * float(w) - 0.5;
    precise float fy = vf * float(h) - 0.5;
    int x0 = int(floor(fx)), y0 = int(floor(fy));
    precise float tx = fx - float(x0);
    precise float ty = fy - float(y0);
    int xa = wrap(x0, w), xb = wrap(x0 + 1, w), ya = wrap(y0, h), yb = wrap(y0 + 1, h);
    vec4 t0 = fetch(index, xa, ya), t1 = fetch(index, xb, ya), t2 = fetch(index, xa, yb), t3 = fetch(index, xb, yb);
    vec4 alphas = vec4(t0.a, t1.a, t2.a, t3.a);
    int nearest = (tx < 0.5 ? 0 : 1) + (ty < 0.5 ? 0 : 2);
    if (masked && alphas[nearest] < 0.5) return false;
    precise vec4 weights = vec4((1.0 - tx) * (1.0 - ty), tx * (1.0 - ty), (1.0 - tx) * ty, tx * ty);
    if (masked) weights *= step(vec4(0.5), alphas);
    precise vec3 sum = vec3(0.0);
    precise float total = 0.0;
    sum += weights.x * round(t0.rgb * 255.0); total += weights.x;
    sum += weights.y * round(t1.rgb * 255.0); total += weights.y;
    sum += weights.z * round(t2.rgb * 255.0); total += weights.z;
    sum += weights.w * round(t3.rgb * 255.0); total += weights.w;
    color = floor(clamp(vec3(div(sum.x, total), div(sum.y, total), div(sum.z, total)), 0.0, 255.0));
    return true;
}

void main() {
    const Vertex v0 = vertices[v_triangle * 3u];
    const Vertex v1 = vertices[v_triangle * 3u + 1u];
    const Vertex v2 = vertices[v_triangle * 3u + 2u];
    precise float area = (v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x);
    if (abs(area) < 1e-5) discard;
    precise float inv_area = div(1.0, area);
    const float fx = gl_FragCoord.x, fy = gl_FragCoord.y; // The pixel centre, px + 0.5.
    precise float w0 = ((v1.x - fx) * (v2.y - fy) - (v1.y - fy) * (v2.x - fx)) * inv_area;
    precise float w1 = ((v2.x - fx) * (v0.y - fy) - (v2.y - fy) * (v0.x - fx)) * inv_area;
    precise float w2 = 1.0 - w0 - w1;
    if (w0 < -1e-5 || w1 < -1e-5 || w2 < -1e-5) discard;

    const uint flags = v0.flags;
    const bool perspective = (flags & PERSPECTIVE) != 0u;
    precise float w_interp = w0 * v0.w + w1 * v1.w + w2 * v2.w;
    precise float depth = (perspective && w_interp > 1e-7) ? div(1.0, w_interp) : (w0 * v0.z + w1 * v1.z + w2 * v2.z);
    if ((flags & DECAL) != 0u) depth = depth + -1e-3;
    gl_FragDepth = clamp(depth * DEPTH_SCALE, 0.0, 1.0);

    precise vec3 shade = clamp(vec3(w0 * v0.r + w1 * v1.r + w2 * v2.r, w0 * v0.g + w1 * v1.g + w2 * v2.g,
                                    w0 * v0.b + w1 * v1.b + w2 * v2.b), 0.0, 255.0);
    vec3 color = floor(shade);
    if ((flags & TEXTURED) != 0u) {
        precise float s_interp = w0 * v0.s + w1 * v1.s + w2 * v2.s;
        precise float t_interp = w0 * v0.t + w1 * v1.t + w2 * v2.t;
        const bool divide = perspective && abs(w_interp) > 1e-8;
        precise float u = divide ? div(s_interp, w_interp) : s_interp;
        precise float v = divide ? div(t_interp, w_interp) : t_interp;
        vec3 texel;
        if (!sample_texture(v0.texture, u, v, (flags & BILINEAR) != 0u, (flags & MASKED) != 0u, texel)) discard;
        precise vec3 lit = (texel * shade) * (1.0 / 255.0);
        color = floor(clamp(lit, 0.0, 255.0));
    }
    // The blend unit applies alpha (only the alpha-blend pipelines read it).
    precise float alpha = clamp((w0 * v0.a + w1 * v1.a + w2 * v2.a) * (1.0 / 255.0), 0.0, 1.0);
    out_color = vec4(color * (1.0 / 255.0), alpha);
}
