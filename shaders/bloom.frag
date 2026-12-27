#ifdef GL_ES
precision mediump float;
#endif

uniform sampler2D u_tex;
uniform sampler2D u_scene_tex;
uniform vec2 u_texel_size;
uniform vec2 u_dir;
uniform float u_threshold;
uniform float u_intensity;
uniform float u_pass_mode;
varying vec2 v_uv;

vec3 tap(vec2 uv)
{
    vec2 edge = 0.5 * u_texel_size;
    return texture2D(u_tex, clamp(uv, edge, 1.0 - edge)).rgb;
}

void main(void)
{
    vec3 color = tap(v_uv);
    if (u_pass_mode < 0.5) {
        color = max(color, vec3(0.0));
        float peak = max(color.r, max(color.g, color.b));
        float threshold = max(u_threshold, 0.0);
        float knee = max(0.5 * threshold, 0.001);
        float excess = peak - threshold;
        float soft = clamp(0.5 * (excess / knee + 1.0), 0.0, 1.0);
        color *= max(excess, knee * soft * soft) / max(peak, 0.001);
    } else if (u_pass_mode < 1.5) {
        vec2 delta = u_dir * u_texel_size;
        color *= 0.375;
        color += 0.25 * (tap(v_uv - delta) + tap(v_uv + delta));
        color += 0.0625 * (tap(v_uv - 2.0 * delta) + tap(v_uv + 2.0 * delta));
    } else {
        // Composite the scene before drawing the HUD.
        vec4 scene = texture2D(u_scene_tex, v_uv);
        gl_FragColor = vec4(scene.rgb + color * max(u_intensity, 0.0), scene.a);
        return;
    }
    gl_FragColor = vec4(color, 1.0);
}
