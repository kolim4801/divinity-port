#include "divinity/audio.h"
#include <math.h>
#include <string.h>

static const div_eax_params_t presets[DIV_EAX_PRESET_COUNT] = {
    {2.8f, .55f, .45f, .38f, .75f, 22.f, .85f},
    {1.8f, .48f, .38f, .30f, .70f, 18.f, .78f},
    {3.4f, .62f, .35f, .42f, .80f, 28.f, .90f},
    {.55f, .12f, .65f, .12f, .45f, 8.f, .35f},
    {1.1f, .23f, .75f, .22f, .55f, 14.f, .55f},
    {1.2f, .38f, .58f, .24f, .60f, 12.f, .68f},
    {2.5f, .60f, .52f, .40f, .75f, 19.f, .82f},
    {2.1f, .52f, .32f, .34f, .70f, 16.f, .88f},
    {.85f, .20f, .48f, .18f, .50f, 10.f, .48f}
};
static const char *const names[DIV_EAX_PRESET_COUNT] = {
    "Catacombs", "Aleroth Hall", "Dwarven Halls", "Forest Plains",
    "Dark Forest", "Tavern", "Verdistis Sewers", "Imp Citadel", "Battlefields"
};

static float clampf_safe(float x, float lo, float hi)
{
    if (isnan(x)) return lo;
    return x < lo ? lo : (x > hi ? hi : x);
}
static bool valid_preset(div_eax_preset_t p)
{
    return (unsigned int)p < DIV_EAX_PRESET_COUNT;
}
static float finite_or(float x, float fallback)
{
    return isfinite(x) ? x : fallback;
}
static double svf_decimate_step(div_audio_voice_t *v, double x_in,
                                const double a1[6], const double a2[6],
                                const double a3[6])
{
    double x = x_in;
    for (size_t m = 0; m < 6u; ++m) {
        if (!isfinite(v->aa_ic1[m])) v->aa_ic1[m] = 0.0;
        if (!isfinite(v->aa_ic2[m])) v->aa_ic2[m] = 0.0;
        double v3 = x - v->aa_ic2[m];
        double v1 = a1[m] * v->aa_ic1[m] + a2[m] * v3;
        double v2 = v->aa_ic2[m] + a2[m] * v->aa_ic1[m] + a3[m] * v3;
        v->aa_ic1[m] = 2.0 * v1 - v->aa_ic1[m];
        v->aa_ic2[m] = 2.0 * v2 - v->aa_ic2[m];
        x = v2;
    }
    return isfinite(x) ? x : 0.0;
}
static double voice_pcm_at(const div_audio_voice_t *v, size_t idx)
{
    if (idx >= v->desc.frame_count) return 0.0;
    return (double)clampf_safe(finite_or(v->desc.pcm[idx], 0.f), -1.f, 1.f);
}
static bool svf_is_quiet(const div_audio_voice_t *v)
{
    if (!isfinite(v->aa_prev_sample) || !isfinite(v->aa_curr_sample)) return true;
    if (fabs(v->aa_prev_sample) >= 1e-5 || fabs(v->aa_curr_sample) >= 1e-5) return false;
    for (size_t m = 0; m < 6u; ++m) {
        if (fabs(v->aa_ic1[m]) >= 1e-5 || fabs(v->aa_ic2[m]) >= 1e-5) return false;
    }
    return true;
}
static void voice_deactivate(div_audio_voice_t *v)
{
    v->active = false;
    v->aa_primed = false;
    v->aa_blend = 0.0;
    v->aa_tail_active = false;
    v->aa_tail_frames = 0u;
}
static float compute_voice_attenuation(const div_audio_listener_t *listener, const div_audio_voice_desc_t *desc,
                                       double *out_dx, double *out_dy, double *out_dz, double *out_dist)
{
    double dx = (double)desc->pos[0] - (double)listener->pos[0];
    double dy = (double)desc->pos[1] - (double)listener->pos[1];
    double dz = (double)desc->pos[2] - (double)listener->pos[2];
    if (!isfinite(dx)) dx = 0.0;
    if (!isfinite(dy)) dy = 0.0;
    if (!isfinite(dz)) dz = 0.0;
    double dist = hypot(hypot(dx, dy), dz);
    float ref = clampf_safe(desc->ref_dist, .001f, 1e20f);
    float max = clampf_safe(desc->max_dist, ref, 1e20f);
    float roll = clampf_safe(desc->rolloff, 0.f, 100.f);
    float d = (float)fmin(fmax(dist, (double)ref), (double)max);
    if (out_dx) *out_dx = dx;
    if (out_dy) *out_dy = dy;
    if (out_dz) *out_dz = dz;
    if (out_dist) *out_dist = dist;
    return ref / (ref + roll * (d - ref));
}

div_status_t div_eax_get_preset_params(div_eax_preset_t p, div_eax_params_t *out)
{
    if (!out || !valid_preset(p)) return DIV_ERR_INVALID;
    *out = presets[p];
    return DIV_OK;
}
const char *div_eax_preset_name(div_eax_preset_t p)
{
    return valid_preset(p) ? names[p] : NULL;
}
div_status_t div_eax_dsp_init(div_eax_dsp_t *dsp, uint32_t rate, div_eax_preset_t p)
{
    if (!dsp || rate < 8000u || rate > 192000u || !valid_preset(p)) return DIV_ERR_INVALID;
    memset(dsp, 0, sizeof(*dsp));
    dsp->preset_weights[p] = 1.f;
    dsp->preset_start_weights[p] = 1.f;
    dsp->sample_rate = rate;
    dsp->current_preset = dsp->target_preset = p;
    dsp->blended_params = presets[p];
    dsp->listener.forward[2] = -1.f;
    dsp->listener.up[1] = 1.f;
    dsp->next_voice_id = 1;
    return DIV_OK;
}
div_status_t div_eax_dsp_set_preset(div_eax_dsp_t *dsp, div_eax_preset_t p, uint32_t ms)
{
    if (!dsp || !valid_preset(p) || dsp->sample_rate < 8000 || dsp->sample_rate > 192000) return DIV_ERR_INVALID;
    memcpy(dsp->preset_start_weights, dsp->preset_weights, sizeof(dsp->preset_weights));
    dsp->crossfade_start_params = dsp->blended_params;
    dsp->target_preset = p;
    uint64_t frames = (uint64_t)ms * dsp->sample_rate / 1000u;
    dsp->crossfade_total_frames = frames > SIZE_MAX ? SIZE_MAX : (size_t)frames;
    dsp->crossfade_pos_frames = 0;
    if (!dsp->crossfade_total_frames) {
        memset(dsp->preset_weights, 0, sizeof(dsp->preset_weights));
        dsp->preset_weights[p] = 1.f;
        memcpy(dsp->preset_start_weights, dsp->preset_weights, sizeof(dsp->preset_weights));
        dsp->blended_params = presets[p];
        dsp->current_preset = p;
    }
    return DIV_OK;
}
void div_eax_dsp_set_listener(div_eax_dsp_t *dsp, const div_audio_listener_t *listener)
{
    if (dsp && listener) dsp->listener = *listener;
}
div_status_t div_eax_dsp_play_voice(div_eax_dsp_t *dsp, const div_audio_voice_desc_t *desc, uint32_t *out_id)
{
    if (!dsp || !desc || !desc->pcm || !desc->frame_count || desc->sample_rate < 8000u ||
        desc->sample_rate > 192000u || !out_id) return DIV_ERR_INVALID;
    size_t slot = DIV_AUDIO_MAX_VOICES;
    for (size_t i = 0; i < DIV_AUDIO_MAX_VOICES; ++i) {
        if (!dsp->voices[i].active) { slot = i; break; }
        if (slot == DIV_AUDIO_MAX_VOICES || dsp->voices[i].desc.priority < dsp->voices[slot].desc.priority ||
            (dsp->voices[i].desc.priority == dsp->voices[slot].desc.priority &&
             fabsf(clampf_safe(dsp->voices[i].desc.gain, 0.f, 16.f) * compute_voice_attenuation(&dsp->listener, &dsp->voices[i].desc, NULL, NULL, NULL, NULL) * dsp->voices[i].occlusion_gain) <
             fabsf(clampf_safe(dsp->voices[slot].desc.gain, 0.f, 16.f) * compute_voice_attenuation(&dsp->listener, &dsp->voices[slot].desc, NULL, NULL, NULL, NULL) * dsp->voices[slot].occlusion_gain))) slot = i;
    }
    if (dsp->voices[slot].active && desc->priority < dsp->voices[slot].desc.priority) return DIV_ERR_BOUNDS;
    div_audio_voice_desc_t copy = *desc;
    uint32_t id;
    bool collision;
    do {
        id = dsp->next_voice_id++;
        if (!dsp->next_voice_id) dsp->next_voice_id = 1;
        collision = id == 0;
        for (size_t i = 0; i < DIV_AUDIO_MAX_VOICES; ++i)
            if (dsp->voices[i].active && dsp->voices[i].id == id) collision = true;
    } while (collision);
    div_audio_voice_t *v = &dsp->voices[slot];
    memset(v, 0, sizeof(*v));
    v->desc = copy; v->active = true; v->id = id;
    v->doppler = div_audio_doppler_factor(&dsp->listener, copy.pos, copy.vel);
    v->attenuation = compute_voice_attenuation(&dsp->listener, &copy, NULL, NULL, NULL, NULL);
    v->occlusion_gain = v->occlusion_gain_target = 1.f;
    v->occlusion_lpf_hz = v->occlusion_lpf_hz_target = 20000.f;
    v->occlusion_wet_send = v->occlusion_wet_send_target = .15f;
    *out_id = id;
    return DIV_OK;
}
static div_audio_voice_t *find_voice(div_eax_dsp_t *dsp, uint32_t id)
{
    for (size_t i = 0; i < DIV_AUDIO_MAX_VOICES; ++i)
        if (dsp->voices[i].active && dsp->voices[i].id == id) return &dsp->voices[i];
    return NULL;
}
div_status_t div_eax_dsp_stop_voice(div_eax_dsp_t *dsp, uint32_t id)
{
    if (!dsp) return DIV_ERR_INVALID;
    div_audio_voice_t *v = find_voice(dsp, id);
    if (!v) return DIV_ERR_BOUNDS;
    memset(v, 0, sizeof(*v));
    return DIV_OK;
}
div_status_t div_eax_dsp_set_voice_occlusion(div_eax_dsp_t *dsp, uint32_t id, const div_occlusion_result_t *r)
{
    if (!dsp || !r) return DIV_ERR_INVALID;
    div_audio_voice_t *v = find_voice(dsp, id);
    if (!v) return DIV_ERR_BOUNDS;
    v->occlusion_gain_target = clampf_safe(r->gain, 0.f, 1.f);
    v->occlusion_lpf_hz_target = clampf_safe(r->lpf_hz, 20.f, 20000.f);
    v->occlusion_wet_send_target = clampf_safe(r->wet_send, 0.f, 1.f);
    return DIV_OK;
}
float div_audio_soft_limit(float x)
{
    if (isnan(x)) return 0.f;
    float a = fabsf(x);
    if (a <= .85f) return x;
    return copysignf(fminf(.99f, .85f + .14f * tanhf((a - .85f) / .14f)), x);
}
float div_audio_doppler_factor(const div_audio_listener_t *l, const float pos[3], const float vel[3])
{
    if (!l || !pos || !vel) return 1.f;
    double d[3];
    for (size_t i = 0; i < 3; ++i) {
        d[i] = (double)pos[i] - (double)l->pos[i];
        if (!isfinite(d[i])) return 1.f;
    }
    double len = hypot(hypot(d[0], d[1]), d[2]);
    if (!isfinite(len) || len < 1e-6) return 1.f;
    double lv = 0.0, sv = 0.0;
    for (size_t i = 0; i < 3; ++i) {
        if (!isfinite(l->vel[i]) || !isfinite(vel[i])) return 1.f;
        lv += (d[i] / len) * (double)l->vel[i];
        sv += (d[i] / len) * (double)vel[i];
    }
    lv = fmax(-100.0, fmin(100.0, lv));
    sv = fmax(-100.0, fmin(100.0, sv));
    return clampf_safe((float)((343.0 + lv) / (343.0 + sv)), .85f, 1.18f);
}
static void advance_preset(div_eax_dsp_t *dsp)
{
    if (dsp->crossfade_pos_frames >= dsp->crossfade_total_frames) return;
    float t = (float)((double)++dsp->crossfade_pos_frames / (double)dsp->crossfade_total_frames);
    for (size_t i = 0; i < DIV_EAX_PRESET_COUNT; ++i) {
        float target_w = (i == (size_t)dsp->target_preset) ? 1.f : 0.f;
        dsp->preset_weights[i] = dsp->preset_start_weights[i] + (target_w - dsp->preset_start_weights[i]) * t;
    }
    const div_eax_params_t *a = &dsp->crossfade_start_params, *b = &presets[dsp->target_preset];
    div_eax_params_t *p = &dsp->blended_params;
#define BLEND(field) p->field = a->field + (b->field - a->field) * t
    BLEND(decay_sec); BLEND(early_reflection); BLEND(hf_damping); BLEND(wet_send);
    BLEND(room_gain); BLEND(pre_delay_ms); BLEND(diffusion);
#undef BLEND
    if (dsp->crossfade_pos_frames == dsp->crossfade_total_frames) {
        memset(dsp->preset_weights, 0, sizeof(dsp->preset_weights));
        dsp->preset_weights[dsp->target_preset] = 1.f;
        memcpy(dsp->preset_start_weights, dsp->preset_weights, sizeof(dsp->preset_weights));
        *p = *b; dsp->current_preset = dsp->target_preset;
    }
}
void div_eax_dsp_mix_stereo(div_eax_dsp_t *dsp, float *out, size_t frames)
{
    static const double bw12_k[6] = { 1.9828897227476207, 1.8477590650225735, 1.5867066805824704, 1.2175228580174413, 0.7653668647301796, 0.2610523844401032 };
    if (!dsp || !out || dsp->sample_rate < 8000 || dsp->sample_rate > 192000) return;
    static const unsigned int delays[4] = {1423, 1601, 1867, 1999};
    static const unsigned int taps[4] = {149, 263, 397, 557};
    float rate = (float)dsp->sample_rate;
    float dc_r = clampf_safe(expf(-6.28318530718f * 15.f / rate), 0.9f, 0.9999f);
    float smooth = 1.f - expf(-1.f / (.02f * rate));
    double r0 = (double)dsp->listener.forward[1] * (double)dsp->listener.up[2] - (double)dsp->listener.forward[2] * (double)dsp->listener.up[1];
    double r1 = (double)dsp->listener.forward[2] * (double)dsp->listener.up[0] - (double)dsp->listener.forward[0] * (double)dsp->listener.up[2];
    double r2 = (double)dsp->listener.forward[0] * (double)dsp->listener.up[1] - (double)dsp->listener.forward[1] * (double)dsp->listener.up[0];
    double rl = hypot(hypot(r0, r1), r2);
    if (!isfinite(rl) || rl < 1e-6) { r0 = 1.0; r1 = r2 = 0.0; rl = 1.0; }
    double rn[3] = { r0 / rl, r1 / rl, r2 / rl };
    for (size_t f = 0; f < frames; ++f) {
        advance_preset(dsp);
        const div_eax_params_t *p = &dsp->blended_params;
        float dry_l = 0.f, dry_r = 0.f, send = 0.f;
        for (size_t i = 0; i < DIV_AUDIO_MAX_VOICES; ++i) {
            div_audio_voice_t *v = &dsp->voices[i];
            if (!v->active) continue;
            size_t count = v->desc.frame_count;
            if (!v->desc.pcm || count == 0 ||
                !isfinite(v->playback_pos) || v->playback_pos < 0.0 ||
                (v->desc.looping && v->playback_pos >= (double)count) ||
                (!v->desc.looping && v->playback_pos >= (double)count + 1.0)) {
                voice_deactivate(v);
                continue;
            }
            double dx, dy, dz, dist;
            v->attenuation = compute_voice_attenuation(&dsp->listener, &v->desc, &dx, &dy, &dz, &dist);
            float target_doppler = div_audio_doppler_factor(&dsp->listener, v->desc.pos, v->desc.vel);
            v->doppler = clampf_safe(finite_or(v->doppler, target_doppler), .85f, 1.18f);
            v->doppler += (target_doppler - v->doppler) * smooth;
            v->occlusion_gain += (v->occlusion_gain_target - v->occlusion_gain) * smooth;
            v->occlusion_lpf_hz += (v->occlusion_lpf_hz_target - v->occlusion_lpf_hz) * smooth;
            v->occlusion_wet_send += (v->occlusion_wet_send_target - v->occlusion_wet_send) * smooth;
            float mult = clampf_safe(clampf_safe(v->desc.pitch, 0.f, 64.f) * v->doppler, .25f, 4.f);
            double step = ((double)v->desc.sample_rate / rate) * (double)mult;
            if (v->playback_pos == 0.0 && !v->aa_primed)
                v->aa_blend = step > 1.0 ? 1.0 : 0.0;
            if (step > 1.0) v->aa_blend = fmin(1.0, v->aa_blend + 1.0 / 64.0);
            else v->aa_blend = fmax(0.0, v->aa_blend - 1.0 / 64.0);
            bool draining_pcm_done = (!v->desc.looping && v->playback_pos >= (double)count);
            float sample = 0.f;
            size_t index = 0u;
            double frac = 0.0;
            double a1[6] = {0}, a2[6] = {0}, a3[6] = {0};
            if (draining_pcm_done && !v->aa_tail_active) {
                if (!isfinite(v->lpf_state) || fabsf(v->lpf_state) < 1e-5f) {
                    voice_deactivate(v);
                    continue;
                }
            } else {
                index = (size_t)v->playback_pos;
                size_t next = v->desc.looping ? (index + 1u < count ? index + 1u : 0u) : (index + 1u);
                frac = v->playback_pos - (double)index;
                double s0 = voice_pcm_at(v, index);
                double s1 = voice_pcm_at(v, next);
                double raw_sample = s0 * (1.0 - frac) + s1 * frac;
                sample = (float)raw_sample;
                if (step <= 1.0 && v->aa_blend == 0.0 && !v->aa_tail_active) {
                    v->aa_primed = false;
                } else {
                    double step_eff = step > 1.0 ? step : 1.0;
                    double t_ramp = fmin((step_eff - 1.0) / 0.12, 1.0);
                    double fc = (0.45 - 0.11 * t_ramp) / step_eff;
                    double g = tan(3.14159265358979323846 * fc);
                    for (size_t m = 0; m < 6u; ++m) {
                        a1[m] = 1.0 / (1.0 + g * (g + bw12_k[m]));
                        a2[m] = g * a1[m];
                        a3[m] = g * a2[m];
                    }
                    if (!v->aa_primed || (!draining_pcm_done && v->aa_index != next)) {
                        for (size_t m = 0; m < 6u; ++m) {
                            v->aa_ic1[m] = 0.0;
                            v->aa_ic2[m] = 0.0;
                        }
                        if (index > 0u) {
                            size_t pre = index < 32u ? index : 32u;
                            for (size_t pre_i = 0u; pre_i < pre; ++pre_i) {
                                (void)svf_decimate_step(v, voice_pcm_at(v, index - pre + pre_i), a1, a2, a3);
                            }
                        }
                        v->aa_prev_sample = svf_decimate_step(v, s0, a1, a2, a3);
                        v->aa_curr_sample = svf_decimate_step(v, s1, a1, a2, a3);
                        v->aa_index = next;
                        v->aa_primed = true;
                    }
                    double filtered = v->aa_prev_sample * (1.0 - frac) + v->aa_curr_sample * frac;
                    sample = finite_or((float)(raw_sample * (1.0 - v->aa_blend) + filtered * v->aa_blend), 0.f);
                }
            }
            float alpha = 1.f - expf(-6.28318530718f * clampf_safe(v->occlusion_lpf_hz, 20.f, rate * .49f) / rate);
            v->lpf_state = finite_or(v->lpf_state, 0.f);
            v->lpf_state += alpha * (sample - v->lpf_state);
            sample = finite_or(v->lpf_state * clampf_safe(v->desc.gain, 0.f, 16.f) * v->attenuation * v->occlusion_gain, 0.f);
            float pan = dist > 1e-6 ? clampf_safe((float)((dx / dist) * rn[0] + (dy / dist) * rn[1] + (dz / dist) * rn[2]), -1.f, 1.f) : 0.f;
            dry_l += sample * sqrtf(.5f * (1.f - pan));
            dry_r += sample * sqrtf(.5f * (1.f + pan));
            send += sample * clampf_safe(p->wet_send + v->occlusion_wet_send, 0.f, 2.f);
            if (draining_pcm_done && !v->aa_tail_active) {
                if (!isfinite(v->lpf_state) || fabsf(v->lpf_state) < 1e-5f) {
                    voice_deactivate(v);
                }
            } else {
                double next_pos = v->playback_pos + step;
                bool advance_svf = (step > 1.0 || v->aa_blend > 0.0 || v->aa_tail_active);
                bool end_svf_tail = false;
                if (!v->desc.looping) {
                    if (!v->aa_tail_active && next_pos >= (double)count) {
                        if (v->aa_primed && (step > 1.0 || v->aa_blend > 0.0)) {
                            v->aa_tail_active = true;
                            v->aa_tail_frames = 0u;
                        }
                        else {
                            advance_svf = false;
                            end_svf_tail = true;
                        }
                    }
                }
                if (end_svf_tail) {
                    v->playback_pos = (double)count;
                    if (!isfinite(v->lpf_state) || fabsf(v->lpf_state) < 1e-5f) {
                        voice_deactivate(v);
                    }
                } else {
                    if (advance_svf) {
                        size_t advance = draining_pcm_done ? (size_t)floor(frac + step) : ((size_t)floor(next_pos) - index);
                        for (size_t step_i = 0; step_i < advance; ++step_i) {
                            if (v->desc.looping) {
                                v->aa_index = (v->aa_index + 1u < count) ? (v->aa_index + 1u) : 0u;
                            } else if (v->aa_index < count) {
                                ++v->aa_index;
                            }
                            double x_in = voice_pcm_at(v, v->aa_index);
                            double y_out = svf_decimate_step(v, x_in, a1, a2, a3);
                            v->aa_prev_sample = v->aa_curr_sample;
                            v->aa_curr_sample = y_out;
                        }
                    }
                    if (!v->desc.looping && v->aa_tail_active) {
                        double base = draining_pcm_done ? (frac + step) : next_pos;
                        double next_frac = base - floor(base);
                        if (!(next_frac >= 0.0 && next_frac < 1.0)) next_frac = 0.0;
                        double tail_pos = (double)count + next_frac;
                        v->playback_pos = (tail_pos < (double)count + 1.0) ? tail_pos : (double)count;
                        if (draining_pcm_done && v->aa_tail_frames < 16384u) ++v->aa_tail_frames;
                        if (draining_pcm_done && (svf_is_quiet(v) || v->aa_tail_frames >= 16384u)) {
                            v->aa_tail_active = false;
                            v->aa_tail_frames = 0u;
                            v->aa_primed = false;
                            v->aa_blend = 0.0;
                            v->playback_pos = (double)count;
                            if (!isfinite(v->lpf_state) || fabsf(v->lpf_state) < 1e-5f) {
                                voice_deactivate(v);
                            }
                        }
                    } else {
                        v->playback_pos = (v->desc.looping && next_pos >= (double)count) ? fmod(next_pos, (double)count) : next_pos;
                    }
                }
            }
        }
        size_t ew = dsp->early_write_index % DIV_EAX_EARLY_BUF_SAMPLES;
        dsp->early_buffer[ew] = finite_or(send, 0.f);
        float early = 0.f, fdn_send = 0.f, weight_sum = 0.f;
        for (size_t pr = 0; pr < DIV_EAX_PRESET_COUNT; ++pr) {
            float weight = dsp->preset_weights[pr];
            if (weight > 0.f) {
                size_t n = (size_t)clampf_safe((clampf_safe(presets[pr].pre_delay_ms, 0.f, 100.f) / 1000.f) * rate, 0.f, (float)(DIV_EAX_EARLY_BUF_SAMPLES - 1));
                fdn_send += weight * dsp->early_buffer[(ew + DIV_EAX_EARLY_BUF_SAMPLES - n) % DIV_EAX_EARLY_BUF_SAMPLES];
                weight_sum += weight;
            }
        }
        if (weight_sum == 0.f) {
            size_t n = (size_t)clampf_safe((clampf_safe(p->pre_delay_ms, 0.f, 100.f) / 1000.f) * rate, 0.f, (float)(DIV_EAX_EARLY_BUF_SAMPLES - 1));
            fdn_send = dsp->early_buffer[(ew + DIV_EAX_EARLY_BUF_SAMPLES - n) % DIV_EAX_EARLY_BUF_SAMPLES];
        }
        for (size_t i = 0; i < 4; ++i) {
            float total = 0.f, weight_sum = 0.f;
            for (size_t pr = 0; pr < DIV_EAX_PRESET_COUNT; ++pr) {
                float weight = dsp->preset_weights[pr];
                if (weight > 0.f) {
                    float delay = ((float)taps[i] / 48000.f + clampf_safe(presets[pr].pre_delay_ms, 0.f, 100.f) / 1000.f) * rate;
                    size_t n = (size_t)clampf_safe(delay, 1.f, (float)(DIV_EAX_EARLY_BUF_SAMPLES - 1));
                    total += weight * dsp->early_buffer[(ew + DIV_EAX_EARLY_BUF_SAMPLES - n) % DIV_EAX_EARLY_BUF_SAMPLES];
                    weight_sum += weight;
                }
            }
            if (weight_sum == 0.f) {
                float delay = ((float)taps[i] / 48000.f + clampf_safe(p->pre_delay_ms, 0.f, 100.f) / 1000.f) * rate;
                size_t n = (size_t)clampf_safe(delay, 1.f, (float)(DIV_EAX_EARLY_BUF_SAMPLES - 1));
                total = dsp->early_buffer[(ew + DIV_EAX_EARLY_BUF_SAMPLES - n) % DIV_EAX_EARLY_BUF_SAMPLES];
            }
            early += total * .25f;
        }
        dsp->early_write_index = (ew + 1) % DIV_EAX_EARLY_BUF_SAMPLES;
        float line[4], mixed[4]; size_t lengths[4], indices[4];
        for (size_t i = 0; i < 4; ++i) {
            lengths[i] = (size_t)clampf_safe((float)delays[i] * rate / 48000.f, 64.f, (float)(DIV_EAX_MAX_DELAY_SAMPLES - 1));
            indices[i] = dsp->fdn_write_indices[i] % lengths[i];
            float x = finite_or(dsp->fdn_delay[i][indices[i]], 0.f);
            float damping = clampf_safe(p->hf_damping, 0.f, .99f);
            dsp->damping_state[i] = finite_or(dsp->damping_state[i], 0.f);
            dsp->dc_input_state[i] = finite_or(dsp->dc_input_state[i], 0.f);
            dsp->dc_output_state[i] = finite_or(dsp->dc_output_state[i], 0.f);
            dsp->damping_state[i] = finite_or((1.f - damping) * x + damping * dsp->damping_state[i], 0.f);
            float y = dsp->damping_state[i] - dsp->dc_input_state[i] + dc_r * dsp->dc_output_state[i];
            dsp->dc_input_state[i] = dsp->damping_state[i];
            dsp->dc_output_state[i] = finite_or(y, 0.f);
            line[i] = dsp->dc_output_state[i];
        }
        mixed[0] = .5f * (line[0] + line[1] + line[2] + line[3]);
        mixed[1] = .5f * (line[0] - line[1] + line[2] - line[3]);
        mixed[2] = .5f * (line[0] + line[1] - line[2] - line[3]);
        mixed[3] = .5f * (line[0] - line[1] - line[2] + line[3]);
        for (size_t i = 0; i < 4; ++i) {
            float gain = powf(10.f, -3.f * (float)lengths[i] / (rate * clampf_safe(p->decay_sec, .05f, 100.f)));
            gain = clampf_safe(gain, 0.f, .939f);
            float diffuse = clampf_safe(p->diffusion, 0.f, 1.f);
            dsp->fdn_delay[i][indices[i]] = finite_or(fdn_send * .25f + gain * (diffuse * mixed[i] + (1.f - diffuse) * line[i]), 0.f);
            dsp->fdn_write_indices[i] = (indices[i] + 1) % lengths[i];
        }
        float early_gain = p->early_reflection * early;
        float wet = p->room_gain;
        float raw[2] = {dry_l + wet * (early_gain + .5f * (line[0] + line[2])),
                        dry_r + wet * (early_gain + .5f * (line[1] + line[3]))};
        for (size_t c = 0; c < 2; ++c) {
            if (fabsf(raw[c]) > .99f && dsp->clip_count != UINT64_MAX) ++dsp->clip_count;
            float output = div_audio_soft_limit(raw[c]);
            out[2 * f + c] = output;
            if (fabsf(output) > dsp->peak_out) dsp->peak_out = fabsf(output);
        }
    }
}
