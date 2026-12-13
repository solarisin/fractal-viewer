#version 460
// Maps smooth iteration counts to colors. Runs every frame, so palette changes
// never recompute the fractal. When the iteration buffer is larger than the
// output (supersampling) the covered texels are colored first, then averaged.
layout(location = 0) out vec4 o_color;

uniform sampler2D u_iter;      // R32F smooth iteration counts, -1 = interior
uniform sampler1D u_palette;   // cyclic gradient
uniform vec2  u_texPerPixel;   // iteration texels per output pixel
uniform float u_density;
uniform float u_offset;
uniform int   u_mapping;       // 0 linear, 1 sqrt, 2 log
uniform vec3  u_interior;

vec3 shade(float mu) {
    if (mu < 0.0) return u_interior;
    float x = mu;
    if (u_mapping == 1)      x = sqrt(mu) * 8.0;
    else if (u_mapping == 2) x = log(mu + 1.0) * 32.0;
    float t = fract(x * u_density / 64.0 + u_offset);
    return texture(u_palette, t).rgb;
}

void main() {
    ivec2 texSize = textureSize(u_iter, 0);
    ivec2 t0 = ivec2(floor(gl_FragCoord.xy - 0.5) * u_texPerPixel);
    ivec2 t1 = ivec2(floor((gl_FragCoord.xy + 0.5) * u_texPerPixel));
    t1 = clamp(t1, t0 + 1, t0 + 4);
    t0 = clamp(t0, ivec2(0), texSize - 1);
    t1 = clamp(t1, t0 + 1, texSize);

    vec3 sum = vec3(0.0);
    for (int y = t0.y; y < t1.y; ++y)
        for (int x = t0.x; x < t1.x; ++x)
            sum += shade(texelFetch(u_iter, ivec2(x, y), 0).r);
    o_color = vec4(sum / float((t1.x - t0.x) * (t1.y - t0.y)), 1.0);
}
