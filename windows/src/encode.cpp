#include "media.h"
#include <algorithm>
extern "C" {
#include <opus/opus.h>
#include <x264.h>
}

void bgra_to_picture(const uint8_t *src, int stride, Picture &p) {
    for (int r = 0; r < p.h; r += 2) {
        const uint8_t *a = src + r * stride, *b = a + stride; uint8_t *y0 = &p.y[r * p.w], *y1 = y0 + p.w, *u = &p.u[r / 2 * (p.w / 2)], *v = &p.v[r / 2 * (p.w / 2)];
        /* BT.709, 16-235, 16 bit fixed point. */
        for (int x = 0; x < p.w; x++) y0[x] = (uint8_t)((11966 * a[4 * x + 2] + 40254 * a[4 * x + 1] + 4064 * a[4 * x] + (16 << 16) + 32768) >> 16);
        for (int x = 0; x < p.w; x++) y1[x] = (uint8_t)((11966 * b[4 * x + 2] + 40254 * b[4 * x + 1] + 4064 * b[4 * x] + (16 << 16) + 32768) >> 16);
        for (int x = 0; x < p.w / 2; x++) {
            int B = a[8 * x] + a[8 * x + 4] + b[8 * x] + b[8 * x + 4], G = a[8 * x + 1] + a[8 * x + 5] + b[8 * x + 1] + b[8 * x + 5], R = a[8 * x + 2] + a[8 * x + 6] + b[8 * x + 2] + b[8 * x + 6];
            u[x] = (uint8_t)((-6596 * R - 22189 * G + 28784 * B + (128 << 18) + 131072) >> 18);
            v[x] = (uint8_t)((28784 * R - 26145 * G - 2639 * B + (128 << 18) + 131072) >> 18);
        }
    }
}

VideoEncoder::VideoEncoder(int w, int h, int fps, int kbps) {
    x264_param_t p;
    x264_param_default_preset(&p, "superfast", "zerolatency");
    p.i_width = w; p.i_height = h; p.i_csp = X264_CSP_I420; p.i_fps_num = fps; p.i_fps_den = 1; p.b_vfr_input = 0;
    p.i_threads = 1; p.b_sliced_threads = 0; p.i_frame_reference = 1; p.i_dpb_size = 1; p.i_bframe = 0;
    p.i_keyint_max = fps * 10; p.i_scenecut_threshold = 0; p.b_repeat_headers = 1; p.b_annexb = 1;
    /* The buffer holds six pictures: a keyframe stays small enough not to arrive late. */
    p.rc.i_rc_method = X264_RC_ABR; p.rc.i_bitrate = kbps; p.rc.i_vbv_max_bitrate = kbps; p.rc.i_vbv_buffer_size = std::max(kbps * 6 / fps, 100);
    p.vui.i_colorprim = p.vui.i_transfer = p.vui.i_colmatrix = 1; p.vui.b_fullrange = 0;
    p.i_log_level = X264_LOG_NONE;
    x264_param_apply_profile(&p, "main");
    x = x264_encoder_open(&p);
    if (!x) logf("video encoder not available");
}
VideoEncoder::~VideoEncoder() { if (x) x264_encoder_close(x); }
bool VideoEncoder::encode(const Picture &s, uint64_t, Bytes &out, bool &key) {
    if (!x) return false;
    x264_picture_t in, got; x264_picture_init(&in);
    in.i_type = force.exchange(false) ? X264_TYPE_IDR : X264_TYPE_AUTO; in.i_pts = pts++;
    in.img.i_csp = X264_CSP_I420; in.img.i_plane = 3;
    in.img.plane[0] = (uint8_t *)s.y.data(); in.img.plane[1] = (uint8_t *)s.u.data(); in.img.plane[2] = (uint8_t *)s.v.data();
    in.img.i_stride[0] = s.w; in.img.i_stride[1] = in.img.i_stride[2] = s.w / 2;
    x264_nal_t *n; int count;
    if (x264_encoder_encode(x, &n, &count, &in, &got) <= 0) return false;
    out.clear(); key = got.b_keyframe;
    for (int i = 0; i < count; i++) {
        if (n[i].i_type == NAL_SEI) continue; /* only the encoder's name and settings */
        const uint8_t *d = n[i].p_payload; int skip = d[2] == 1 ? 3 : 4; static const uint8_t code[4] = {0, 0, 0, 1};
        out.insert(out.end(), code, code + 4); out.insert(out.end(), d + skip, d + n[i].i_payload);
    }
    return true;
}

AudioEncoder::AudioEncoder() {
    int err; e = opus_encoder_create(48000, 2, OPUS_APPLICATION_AUDIO, &err);
    if (err != OPUS_OK) { e = nullptr; logf("audio encoder error %d", err); return; }
    opus_encoder_ctl(e, OPUS_SET_BITRATE(96000));
}
AudioEncoder::~AudioEncoder() { if (e) opus_encoder_destroy(e); }
void AudioEncoder::append(const float *d, size_t frames) {
    if (!e) return;
    store.insert(store.end(), d, d + 2 * frames); size_t at = 0; uint8_t out[1300];
    for (; store.size() - at >= 1920; at += 1920) { int n = opus_encode_float(e, &store[at], 960, out, sizeof out); if (n > 0 && on_packet) on_packet(out, (size_t)n); }
    store.erase(store.begin(), store.begin() + at);
}
