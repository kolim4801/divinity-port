#version 100

uniform mat4 u_mvp;   // Includes the model transform.
uniform mat4 u_model;
uniform mat4 u_bones[24]; // DIV_BD_MAX_BONES_PER_BATCH
uniform float u_outline_extrude;

attribute vec3 a_pos;
attribute vec3 a_normal;
attribute vec2 a_uv;
attribute vec4 a_bone_indices;
attribute vec4 a_bone_weights;
attribute vec4 a_color;

#ifdef GL_ES
precision mediump float;
#endif
varying vec3 v_world_normal;
varying vec2 v_uv;
varying vec4 v_color;
varying vec3 v_world_pos;

#ifdef GL_ES
precision highp float;
#endif
vec3 transform_normal(mat4 m, vec3 n)
{
    vec3 c0 = m[0].xyz;
    vec3 c1 = m[1].xyz;
    vec3 c2 = m[2].xyz;
    vec3 r0 = cross(c1, c2);
    vec3 r1 = cross(c2, c0);
    vec3 r2 = cross(c0, c1);
    float det = dot(c0, r0);
    vec3 res = (det != 0.0)
        ? (r0 * n.x + r1 * n.y + r2 * n.z) / det
        : (m * vec4(n, 0.0)).xyz;
    float len_sq = dot(res, res);
    return len_sq > 0.0 ? res * inversesqrt(len_sq) : vec3(0.0, 1.0, 0.0);
}

void main()
{
    vec4 weights = max(a_bone_weights, vec4(0.0));
    float total = dot(weights, vec4(1.0));
    mat4 skin = mat4(1.0);
    if (total > 0.0) {
        weights /= total;
        // ES 1.00 provides floating-point clamp overloads.
        vec4 joints = clamp(a_bone_indices, 0.0, 23.0);
        skin = u_bones[int(joints.x)] * weights.x
             + u_bones[int(joints.y)] * weights.y
             + u_bones[int(joints.z)] * weights.z
             + u_bones[int(joints.w)] * weights.w;
    }

    vec4 pos = skin * vec4(a_pos, 1.0);
    vec3 normal = transform_normal(skin, a_normal);
    if (u_outline_extrude > 0.0) {
        pos.xyz += normal * u_outline_extrude;
    }

    v_world_normal = transform_normal(u_model, normal);
    v_world_pos = (u_model * pos).xyz;
    v_uv = a_uv;
    v_color = a_color;
    gl_Position = u_mvp * pos;
}
