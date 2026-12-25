#version 300 es
precision highp float;

in vec2 a_clip;
in vec2 a_world;
in vec2 a_local;
in vec4 a_shape;
in vec4 a_params;
in vec4 a_color;
in vec4 a_color2;
in float a_kind;
in float a_dim;

// The backdrop pass flips Y so its texture has v=0 at the world's top edge,
// which is what the copy quad's UVs expect; the screen pass leaves the
// encoded clip coordinates alone.
uniform float u_flip;

out vec2 v_world;
out vec2 v_local;
out vec4 v_shape;
out vec4 v_params;
out vec4 v_color;
out vec4 v_color2;
flat out float v_kind;
flat out float v_dim;

void main() {
    gl_Position = vec4(a_clip.x, mix(a_clip.y, -a_clip.y, u_flip), 0.0, 1.0);
    v_world = a_world;
    v_local = a_local;
    v_shape = a_shape;
    v_params = a_params;
    v_color = a_color;
    v_color2 = a_color2;
    v_kind = a_kind;
    v_dim = a_dim;
}
