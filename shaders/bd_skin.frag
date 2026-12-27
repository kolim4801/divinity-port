#version 100
#ifdef GL_ES
precision mediump float;
#endif

uniform vec3 u_light_tint; // Sampled from the sprite light grid at the foot anchor.
uniform vec3 u_ambient;
uniform vec3 u_key_dir;
uniform float u_outline_mode;
uniform vec4 u_outline_color;
uniform sampler2D u_tex;
uniform float u_use_tex;

varying vec3 v_world_normal;
varying vec2 v_uv;
varying vec4 v_color;
varying vec3 v_world_pos;

void main()
{
    if (u_outline_mode > 0.5) {
        gl_FragColor = u_outline_color;
        return;
    }

    vec4 base = v_color;
    if (u_use_tex > 0.5) {
        base *= texture2D(u_tex, v_uv);
    }

    vec3 normal = v_world_normal * inversesqrt(max(dot(v_world_normal, v_world_normal), 0.0001));
    vec3 key = u_key_dir * inversesqrt(max(dot(u_key_dir, u_key_dir), 0.0001));
    float diffuse = max(dot(normal, key), 0.0);
    // Fixed orthographic isometric view, with Y pointing up.
    vec3 view = vec3(0.612372, 0.5, 0.612372);
    float edge = 1.0 - clamp(dot(normal, view), 0.0, 1.0);
    float hemisphere = 0.5 + 0.5 * normal.y;
    float rim = 0.12 * hemisphere * edge * edge;
    vec3 light = u_ambient + u_light_tint * (0.85 * diffuse + rim);
    gl_FragColor = vec4(base.rgb * light, base.a);
}
