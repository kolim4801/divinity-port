#ifdef GL_ES
precision mediump float;
#endif

uniform sampler2D u_reflection_tex;
uniform sampler2D u_foam_mask;
uniform float u_time;
uniform float u_wind_x;
uniform float u_use_hd2d;
uniform float u_lightning;
uniform int u_light_count;
uniform vec2 u_light_pos[4];
uniform vec3 u_light_color[4];
varying vec2 v_uv;
varying vec2 v_world_pos;
varying vec4 v_color;

void main(void)
{
    vec3 pond = vec3(0.035, 0.25, 0.32);
    float t = u_time;
    if (u_use_hd2d < 0.5) {
        vec2 pixel = floor(v_uv * 256.0);
        float wave = sin(pixel.y * 0.32 + t * 2.0 + u_wind_x * t);
        pixel.x += floor(2.0 * wave + 0.5);
        vec2 uv = (clamp(pixel, 0.0, 255.0) + 0.5) / 256.0;
        vec3 reflection = texture2D(u_reflection_tex, uv).rgb;
        gl_FragColor = vec4(mix(pond, reflection, 0.38), 1.0) * v_color;
        return;
    }

    vec2 p = v_world_pos * 0.08 + vec2(u_wind_x * t, 0.0);
    vec2 slope = sin(p + vec2(1.1, -1.4) * t);
    slope += 0.5 * sin(2.1 * p.yx + vec2(-1.7, 2.3) * t);
    slope += 0.25 * sin(4.3 * p + vec2(3.2, -2.8) * t);
    vec3 n = normalize(vec3(0.22 * slope, 1.0));
    vec2 uv = clamp(v_uv + n.xy * 0.045, 0.0, 1.0);
    vec3 water = mix(pond, texture2D(u_reflection_tex, uv).rgb, 0.55);
    vec3 sunHalf = normalize(vec3(-0.2, 0.24, 1.0));
    float sun = pow(clamp(dot(n, sunHalf), 0.0, 1.0), 64.0);
    water += vec3(1.0, 0.89, 0.65) * sun + vec3(0.4, 0.65, 1.0) * (1.0 - n.z);

    for (int i = 0; i < 4; ++i) {
        if (i < u_light_count) {
            vec2 d = (u_light_pos[i] - v_world_pos) * vec2(0.04, 0.016);
            d = clamp(d, -8.0, 8.0) + n.xy * 1.5;
            float glint = max(1.0 - dot(d, d), 0.0);
            water += u_light_color[i] * glint * glint;
        }
    }
    float foam = texture2D(u_foam_mask, v_uv).r;
    water = mix(water, vec3(0.88, 0.97, 1.0), foam * (0.8 + 0.4 * n.y));
    water += vec3(0.7, 0.85, 1.0) * max(u_lightning, 0.0);
    gl_FragColor = vec4(water, 1.0) * v_color;
}
