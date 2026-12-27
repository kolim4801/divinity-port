#ifdef GL_ES
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif
#endif

uniform sampler2D u_atlas;
uniform sampler2D u_normal_map;
uniform sampler2D u_light_map;
uniform vec3 u_ambient_color;
uniform float u_time_of_day;
uniform float u_lightning;
uniform float u_spec_power;
uniform float u_exposure;
uniform float u_use_hd2d;
varying vec2 v_uv;
varying vec2 v_light_uv;
varying vec4 v_color;

void main(void)
{
    vec4 base = texture2D(u_atlas, v_uv) * v_color;
    if (u_use_hd2d < 0.5) {
        gl_FragColor = base;
        return;
    }

    vec3 normal = texture2D(u_normal_map, v_uv).xyz * 2.0 - 1.0;
    normal = normalize(normal + vec3(0.0, 0.0, 0.0001));
    vec3 light_dir = normalize(vec3(-0.4, 0.5, 1.0));
    vec3 half_dir = normalize(light_dir + vec3(0.0, 0.0, 1.0));
    vec3 irradiance = texture2D(u_light_map, v_light_uv).rgb;
    float diffuse = max(dot(normal, light_dir), 0.0);
    float specular = pow(max(dot(normal, half_dir), 0.0),
                         max(u_spec_power, 0.0001)) * step(0.0001, diffuse);
    vec3 tint = mix(vec3(0.45, 0.55, 0.85), vec3(1.0, 0.95, 0.85),
                    clamp(u_time_of_day, 0.0, 1.0));
    vec3 color = (base.rgb * (u_ambient_color + irradiance * diffuse) +
                  irradiance * specular) * tint;
    color = (color + base.rgb * max(u_lightning, 0.0)) * max(u_exposure, 0.0);
    color = clamp(color, 0.0, 32.0);
    color = clamp((color * (2.51 * color + 0.03)) /
                  (color * (2.43 * color + 0.59) + 0.14), 0.0, 1.0);

    // CRT scanlines and LCD grid run in the exact integer post-process pass.
    gl_FragColor = vec4(color, base.a);
}
