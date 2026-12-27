#ifdef GL_ES
precision mediump float;
#endif

attribute vec2 a_pos;
attribute vec2 a_uv;
attribute vec4 a_color;
uniform mat4 u_mvp;
uniform vec2 u_light_uv_scale;
varying vec2 v_uv;
varying vec2 v_light_uv;
varying vec4 v_color;

void main(void)
{
    v_uv = a_uv;
    v_light_uv = a_pos * u_light_uv_scale;
    v_color = a_color;
    gl_Position = u_mvp * vec4(a_pos, 0.0, 1.0);
}
