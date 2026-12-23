#include "audio.h"
#include <opus/opus.h>
#include <psp2/audioout.h>
#include <psp2/kernel/threadmgr.h>
#include <pthread.h>
#include <string.h>

#define FRAMES 960
#define SLOTS 16
#define MAX_PACKET 1500
#define START 3      /* 60 ms in store before playing: covers the irregular arrival of Wi-Fi packets */
#define TOO_MANY 8   /* beyond 160 ms the sound would trail the picture: skip */
#define GUESSED 3    /* packets the decoder may make up when the store is empty, before going silent */

static OpusDecoder *decoder;
static struct { uint8_t data[MAX_PACKET]; int len; } ring[SLOTS];
static int head, count, port = -1;
static volatile int running;
static unsigned empty, skipped;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t thread;

static void *play(void *arg) {
    (void)arg;
    sceKernelChangeThreadPriority(SCE_KERNEL_THREAD_ID_SELF, 64);
    sceKernelChangeThreadCpuAffinityMask(SCE_KERNEL_THREAD_ID_SELF, SCE_KERNEL_CPU_MASK_USER_ALL);
    /* The hardware is still reading a buffer after sceAudioOutOutput returns: never write that one. */
    static int16_t out[3][FRAMES * 2] __attribute__((aligned(64)));
    static uint8_t packet[MAX_PACKET];
    int turn = 0, playing = 0, guessed = 0;
    while (running) {
        int len = 0;
        pthread_mutex_lock(&lock);
        if (!playing && count >= START) playing = 1;
        if (playing && count) {
            len = ring[head].len; memcpy(packet, ring[head].data, (size_t)len);
            head = (head + 1) % SLOTS; count--;
        } else if (playing && !guessed) empty++;
        pthread_mutex_unlock(&lock);
        int16_t *o = out[turn]; turn = (turn + 1) % 3;
        int n = 0;
        if (len) { n = opus_decode(decoder, packet, len, o, FRAMES, 0); guessed = 0; }
        else if (playing) {
            n = opus_decode(decoder, NULL, 0, o, FRAMES, 0);
            if (++guessed >= GUESSED) { playing = 0; guessed = 0; }
        }
        if (n != FRAMES) memset(o, 0, sizeof out[0]);
        sceAudioOutOutput(port, o); /* blocks for about 20 ms */
    }
    return NULL;
}

int audio_init(void) {
    int err = 0;
    decoder = opus_decoder_create(48000, 2, &err);
    if (!decoder || err != OPUS_OK) return -1;
    port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN, FRAMES, 48000, SCE_AUDIO_OUT_MODE_STEREO);
    if (port < 0) return port;
    running = 1;
    if (pthread_create(&thread, NULL, play, NULL)) { running = 0; return -3; }
    return 0;
}

void audio_push_opus(const uint8_t *data, size_t len) {
    if (!running || !len || len > MAX_PACKET) return;
    pthread_mutex_lock(&lock);
    if (count >= TOO_MANY) { int drop = count - START; head = (head + drop) % SLOTS; count -= drop; skipped += (unsigned)drop; }
    int at = (head + count++) % SLOTS;
    memcpy(ring[at].data, data, len); ring[at].len = (int)len;
    pthread_mutex_unlock(&lock);
}

void audio_stats(unsigned *times_empty, unsigned *packets_skipped) {
    pthread_mutex_lock(&lock); *times_empty = empty; *packets_skipped = skipped; pthread_mutex_unlock(&lock);
}

void audio_fini(void) {
    if (running) { running = 0; pthread_join(thread, NULL); }
    if (port >= 0) sceAudioOutReleasePort(port);
    if (decoder) opus_decoder_destroy(decoder);
    decoder = NULL; port = -1;
}
