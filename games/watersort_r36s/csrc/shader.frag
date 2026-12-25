#version 300 es
precision highp float;
precision highp int;

// The GLES translation of `watersort_kit/shader.blood`, with the same signed
// distance shapes, text, liquid and backdrop.

uniform highp sampler2D atlas;
uniform float u_height;

in vec2 v_world;
in vec2 v_local;
in vec4 v_shape;
in vec4 v_params;
in vec4 v_color;
in vec4 v_color2;
flat in float v_kind;
flat in float v_dim;

out vec4 out_color;

const float TAU = 6.28318530718;
const vec3 WHITE = vec3(1.0, 1.0, 1.0);
// What `dim` darkens towards.
const vec3 SHADE = vec3(0.012, 0.039, 0.082);

float coverage(float d, float px) {
    return clamp(0.5 - d / px, 0.0, 1.0);
}

float box_sd(vec2 p, vec2 half_size, float r) {
    vec2 q = abs(p) - half_size + vec2(r, r);
    return length(max(q, vec2(0.0, 0.0))) + min(max(q.x, q.y), 0.0) - r;
}

// A test tube: small corners at the top, a half circle at the bottom.
float tube_sd(vec2 p, vec2 half_size, float top) {
    float r = top;
    if (p.y > 0.0) {
        r = half_size.x;
    }
    return box_sd(p, half_size, r);
}

float star_sd(vec2 point, float r, float inner) {
    vec2 k1 = vec2(0.809016994, -0.587785252);
    vec2 k2 = vec2(-k1.x, k1.y);
    vec2 p = vec2(abs(point.x), -point.y);
    p -= 2.0 * max(dot(k1, p), 0.0) * k1;
    p -= 2.0 * max(dot(k2, p), 0.0) * k2;
    p.x = abs(p.x);
    p.y -= r;
    vec2 ba = inner * vec2(-k1.y, k1.x) - vec2(0.0, 1.0);
    float h = clamp(dot(p, ba) / dot(ba, ba), 0.0, r);
    return length(p - ba * h) * sign(p.y * ba.x - p.x * ba.y);
}

float triangle_sd(vec2 p, vec2 a, vec2 b, vec2 c) {
    vec2 e0 = b - a;
    vec2 e1 = c - b;
    vec2 e2 = a - c;
    vec2 v0 = p - a;
    vec2 v1 = p - b;
    vec2 v2 = p - c;
    vec2 q0 = v0 - e0 * clamp(dot(v0, e0) / dot(e0, e0), 0.0, 1.0);
    vec2 q1 = v1 - e1 * clamp(dot(v1, e1) / dot(e1, e1), 0.0, 1.0);
    vec2 q2 = v2 - e2 * clamp(dot(v2, e2) / dot(e2, e2), 0.0, 1.0);
    float s = sign(e0.x * e2.y - e0.y * e2.x);
    vec2 d = min(min(
        vec2(dot(q0, q0), s * (v0.x * e0.y - v0.y * e0.x)),
        vec2(dot(q1, q1), s * (v1.x * e1.y - v1.y * e1.x))),
        vec2(dot(q2, q2), s * (v2.x * e2.y - v2.y * e2.x)));
    return -sqrt(d.x) * sign(d.y);
}

float hash(vec2 p) {
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

vec3 backdrop(vec2 world, vec3 top, vec3 bottom, float time, vec2 size) {
    float t = clamp(world.y / size.y, 0.0, 1.0);
    vec3 col = mix(top, bottom, smoothstep(0.0, 1.0, t));

    // Light filtering through the surface.
    vec2 q = world * 0.0125;
    q += vec2(sin(q.y * 0.71 + time * 0.33), cos(q.x * 0.57 - time * 0.27)) * 1.35;
    float web = abs(sin(q.x + time * 0.19) + sin(q.y * 1.13 - time * 0.16));
    float lines = pow(1.0 - clamp(web * 0.75, 0.0, 1.0), 4.0);
    col += vec3(0.30, 0.75, 0.78) * lines * 0.075 * (1.0 - smoothstep(0.0, 0.7, t));

    float slant = world.x + world.y * 0.34;
    float ray = max(sin(slant * 0.0115 + time * 0.11) * sin(slant * 0.0269 - time * 0.07), 0.0);
    col += vec3(0.22, 0.55, 0.66) * ray * ray * 0.13 * (1.0 - t);

    vec2 reach = vec2(max(size.x, size.y) * 0.703, size.y * 0.8);
    float edge = length((world - size * vec2(0.5, 0.4625)) / reach);
    col *= 1.0 - 0.40 * smoothstep(0.45, 1.3, edge);
    return col;
}

vec4 liquid(vec2 world, vec2 local, vec4 shape, vec4 params, vec4 color, float px) {
    float hw = shape.x;
    float hh = shape.y;
    float wall = shape.z;
    float unit = shape.w;
    float inner = hw - wall;
    // The interior runs from the open top down to the glass floor.
    vec2 p = local + vec2(0.0, wall * 0.5);
    float d = tube_sd(p, vec2(inner, hh - wall * 0.5), 2.0 * unit);

    float level = params.x;
    float amp = params.y;
    float phase = params.z;
    float time = params.w;
    float x = world.x / unit;
    float wave = level + sin(x * 0.085 + phase) * amp + sin(x * 0.19 - phase * 1.4) * amp * 0.35;
    float alpha = coverage(d, px) * clamp((world.y - wave) / px + 0.5, 0.0, 1.0);

    float u = local.x / inner;
    float depth = (world.y - wave) / unit;
    vec3 col = color.rgb * (1.09 - 0.10 * u * u - 0.26 * u * u * u * u);
    col *= 1.0 - 0.14 * smoothstep(0.0, 110.0, depth);
    col += WHITE * 0.15 * (1.0 - smoothstep(0.0, 0.17, abs(u + 0.56)));
    col = mix(col, WHITE, 0.45 * (1.0 - smoothstep(1.0, 6.5, depth)));

    // Small bubbles rising through the liquid.
    vec2 cell = vec2(25.0, 38.0) * unit;
    vec2 q = world + vec2(0.0, time * 24.0 * unit);
    vec2 id = floor(q / cell);
    float h = hash(id);
    if (h > 0.76) {
        vec2 center = (id + vec2(0.25 + 0.5 * fract(h * 7.31), 0.5)) * cell;
        float r = (1.4 + 2.8 * fract(h * 13.7)) * unit;
        float ring = coverage(abs(length(q - center) - r) - 0.6 * unit, px);
        col = mix(col, WHITE, ring * 0.42);
    }
    return vec4(col, alpha * color.a);
}

vec4 glass_front(vec2 local, vec4 shape, vec4 color, float px) {
    float hw = shape.x;
    float hh = shape.y;
    vec2 p = local;
    float d = tube_sd(p, vec2(hw, hh), hw * 0.16);
    float thick = hw * 0.036;

    float edge = coverage(abs(d + thick) - thick, px) * color.a;
    // The mouth is open; the lip is drawn on top of it.
    if (p.y < -hh + thick * 3.0 && abs(p.x) < hw - thick * 3.0) {
        edge = 0.0;
    }
    float inside = coverage(d, px);
    float rim = smoothstep(-hw * 0.34, 0.0, d) * 0.13 * inside;

    float left = box_sd(p - vec2(-hw * 0.60, hh * 0.02), vec2(hw * 0.078, hh * 0.76), hw * 0.078);
    float shine = coverage(left, px) * (0.34 - 0.16 * clamp(p.y / hh, -1.0, 1.0));
    float right = box_sd(p - vec2(hw * 0.67, hh * 0.16), vec2(hw * 0.034, hh * 0.52), hw * 0.034);
    float glint = coverage(right, px) * 0.19;

    float alpha = 1.0 - (1.0 - edge) * (1.0 - rim) * (1.0 - shine) * (1.0 - glint);
    vec3 col = mix(color.rgb, WHITE, clamp((shine + glint) * 2.5, 0.0, 1.0));
    return vec4(col, alpha);
}

vec4 shade() {
    // Derivatives and samples must run for every fragment.
    // Only text and the backdrop copy read a texture. Other shapes keep design
    // units in `local`, which would wrap all over the texture and miss the cache
    // on every pixel.
    bool sampled = (v_kind > 2.5 && v_kind < 4.5) || v_kind > 11.5;
    vec2 uv = sampled ? v_local : vec2(0.0, 0.0);
    vec4 texel = texture(atlas, uv);
    float texel_width = fwidth(texel.a);
    float px = max(max(fwidth(v_world.x), fwidth(v_world.y)), 0.0001);
    int kind = int(v_kind + 0.5);
    vec2 p = v_local;

    switch (kind) {
        // Rounded box with a vertical gradient; shape.w blurs the edge.
        case 0: {
            float d = box_sd(p, v_shape.xy, v_shape.z);
            vec3 col = mix(v_color.rgb, v_color2.rgb, clamp(p.y / (2.0 * v_shape.y) + 0.5, 0.0, 1.0));
            float a = coverage(d, px);
            if (v_shape.w > 0.0) {
                a = 1.0 - smoothstep(-v_shape.w, v_shape.w, d);
            }
            return vec4(col.rgb, v_color.a * a);
        }
        // Outline.
        case 1: {
            float d = box_sd(p, v_shape.xy, v_shape.z);
            float ring = abs(d + v_shape.w * 0.5) - v_shape.w * 0.5;
            return vec4(v_color.rgb, v_color.a * coverage(ring, px));
        }
        // Glow.
        case 2: {
            float v = clamp(1.0 - length(p) / v_shape.x, 0.0, 1.0);
            return vec4(v_color.rgb, v_color.a * v * v);
        }
        // Text.
        case 3:
        case 4: {
            float w = max(texel_width * 0.7, 0.012) + v_params.x;
            float a = smoothstep(v_params.y - w, v_params.y + w, texel.a);
            vec3 col = v_color.rgb;
            if (kind == 4) {
                float wave = v_params.z + sin(v_world.x * 0.055 + v_params.w) * 5.0;
                float under = clamp((v_world.y - wave) / px + 0.5, 0.0, 1.0);
                col = mix(col, v_color2.rgb, under);
                float crest = under * (1.0 - smoothstep(1.0, 5.0, v_world.y - wave));
                col = mix(col, WHITE, crest * 0.55);
            }
            return vec4(col, v_color.a * a);
        }
        case 5: {
            return liquid(v_world, v_local, v_shape, v_params, v_color, px);
        }
        // Back glass.
        case 6: {
            float d = tube_sd(p, v_shape.xy, v_shape.x * 0.16);
            float shade = 0.7 + 0.6 * clamp(p.y / v_shape.y * 0.5 + 0.5, 0.0, 1.0);
            return vec4(v_color.rgb, v_color.a * shade * coverage(d, px));
        }
        case 7: {
            return glass_front(v_local, v_shape, v_color, px);
        }
        // Star with softened points.
        case 8: {
            float r = v_shape.x;
            float d = star_sd(p, r * 0.92, 0.50) - r * 0.07;
            return vec4(v_color.rgb, v_color.a * coverage(d, px));
        }
        // Arc: radius, width, start, sweep.
        case 9: {
            float r = v_shape.x;
            float start = v_shape.z;
            float a = atan(p.y, p.x) - start;
            a -= TAU * floor(a / TAU);
            float d = abs(length(p) - r);
            if (a > v_shape.w) {
                vec2 e0 = vec2(cos(start), sin(start)) * r;
                vec2 e1 = vec2(cos(start + v_shape.w), sin(start + v_shape.w)) * r;
                d = min(length(p - e0), length(p - e1));
            }
            return vec4(v_color.rgb, v_color.a * coverage(d - v_shape.y * 0.5, px));
        }
        case 10: {
            float d = triangle_sd(p, v_shape.xy, v_shape.zw, v_params.xy) - 1.0;
            return vec4(v_color.rgb, v_color.a * coverage(d, px));
        }
        // The backdrop, painted into a small texture.
        case 11: {
            vec3 col = backdrop(v_world, v_color.rgb, v_color2.rgb, v_params.x, v_params.yz);
            vec2 frag = vec2(gl_FragCoord.x, u_height - gl_FragCoord.y);
            float grain = (hash(frag) - 0.5) / 255.0;
            return vec4(col + vec3(grain), 1.0);
        }
        // That texture stretched over the window.
        default: {
            return vec4(texel.rgb, 1.0);
        }
    }
}

void main() {
    vec4 col = shade();
    out_color = vec4(mix(col.rgb, SHADE, v_dim), col.a);
}
