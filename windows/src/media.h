#pragma once
#include "common.h"
#include <atomic>
#include <memory>
#include <thread>

/* 960x544 picture, 4:2:0, BT.709 video range. */
struct Picture { int w = 0, h = 0; Bytes y, u, v; void size(int W, int H) { w = W; h = H; y.resize(W * H); u.resize(W * H / 4); v.resize(W * H / 4); } };
/* Rows of B, G, R, x. */
void bgra_to_picture(const uint8_t *src, int stride, Picture &out);

struct x264_t;
/* H.264 with only the previous picture as reference, one slice, no delay: what the Vita's decoder likes best. */
class VideoEncoder {
public:
    VideoEncoder(int w, int h, int fps, int kbps);
    ~VideoEncoder();
    bool ok() const { return x != nullptr; }
    void request_key() { force = true; }
    /* Annex B, every unit with a four byte start code. */
    bool encode(const Picture &p, uint64_t captured, Bytes &out, bool &key);
private:
    x264_t *x = nullptr;
    std::atomic<bool> force{true};
    int64_t pts = 0;
};

struct OpusEncoder;
/* 48 kHz stereo float -> packets of 20 ms. */
class AudioEncoder {
public:
    AudioEncoder();
    ~AudioEncoder();
    std::function<void(const uint8_t *, size_t)> on_packet;
    void append(const float *interleaved, size_t frames);
private:
    OpusEncoder *e = nullptr;
    std::vector<float> store;
};

/* Pictures and sound of the game. Every callback runs on threads of the source. */
class Source {
public:
    std::function<void(const Picture &, uint64_t)> on_video;
    std::function<void(const float *, size_t)> on_audio;
    virtual ~Source() {}
    virtual bool start() = 0;
    virtual void stop() = 0;
};
std::unique_ptr<Source> synthetic_source(const Config &c);
std::unique_ptr<Source> window_source(HWND w, const Config &c);

/* Sound of one program only where Windows can (10 version 2004 or later), otherwise everything the PC plays. */
class SoundCapture {
public:
    std::function<void(const float *, size_t)> on_audio;
    void start(DWORD pid);
    void stop();
    ~SoundCapture() { stop(); }
private:
    std::thread thread;
    std::atomic<bool> running{false};
    void run(DWORD pid);
};

/* The part to send: the game draws 16:9 with black bands above and below on taller screens. */
RECT visible_part(int w, int h, int out_w, int out_h);
