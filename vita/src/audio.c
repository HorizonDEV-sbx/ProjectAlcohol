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
static OpusDecoder *song_decoder;
static const uint8_t *song;
static size_t song_len, song_at;
static float song_gain, song_wanted;
static int restart;

/* 20 ms of the song into o, moving towards the wanted volume. Returns 0 when it is silent. */
static int play_song(int16_t *o) {
    pthread_mutex_lock(&lock); float want = song ? song_wanted : 0; pthread_mutex_unlock(&lock);
    if (want == 0 && song_gain == 0) return 0;
    if (song_at + 2 > song_len) song_at = 0;
    int len = song[song_at] << 8 | song[song_at + 1];
    int n = len && song_at + 2 + (size_t)len <= song_len ? opus_decode(song_decoder, song + song_at + 2, len, o, FRAMES, 0) : -1;
    song_at += 2 + (size_t)len;
    if (n != FRAMES) memset(o, 0, FRAMES * 4);
    float step = 1.0f / (48000 * 0.6f); /* the whole range in 0.6 seconds */
    for (int i = 0; i < FRAMES; i++) {
        if (song_gain < want) song_gain = song_gain + step > want ? want : song_gain + step;
        else if (song_gain > want) song_gain = song_gain - step < want ? want : song_gain - step;
        o[i * 2] = (int16_t)(o[i * 2] * song_gain); o[i * 2 + 1] = (int16_t)(o[i * 2 + 1] * song_gain);
    }
    if (song_gain == 0) { song_at = 0; opus_decoder_ctl(song_decoder, OPUS_RESET_STATE); }
    return 1;
}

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
        int16_t *o = out[turn]; turn = (turn + 1) % 3;
        if (play_song(o)) { sceAudioOutOutput(port, o); continue; }
        pthread_mutex_lock(&lock);
        if (restart) { restart = 0; playing = guessed = 0; opus_decoder_ctl(decoder, OPUS_RESET_STATE); }
        if (!playing && count >= START) playing = 1;
        if (playing && count) {
            len = ring[head].len; memcpy(packet, ring[head].data, (size_t)len);
            head = (head + 1) % SLOTS; count--;
        } else if (playing && !guessed) empty++;
        pthread_mutex_unlock(&lock);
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
    song_decoder = opus_decoder_create(48000, 2, &err);
    if (!song_decoder || err != OPUS_OK) return -1;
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

void audio_song(const uint8_t *packets, size_t len) {
    pthread_mutex_lock(&lock); song = len > 2 ? packets : NULL; song_len = len; pthread_mutex_unlock(&lock);
}
void audio_song_play(int on, int volume) {
    pthread_mutex_lock(&lock); song_wanted = on ? volume * volume / 100.0f : 0; pthread_mutex_unlock(&lock);
}
void audio_reset(void) {
    pthread_mutex_lock(&lock); head = count = 0; restart = 1; pthread_mutex_unlock(&lock);
}

void audio_stats(unsigned *times_empty, unsigned *packets_skipped) {
    pthread_mutex_lock(&lock); *times_empty = empty; *packets_skipped = skipped; pthread_mutex_unlock(&lock);
}

void audio_fini(void) {
    if (running) { running = 0; pthread_join(thread, NULL); }
    if (port >= 0) sceAudioOutReleasePort(port);
    if (decoder) opus_decoder_destroy(decoder);
    if (song_decoder) opus_decoder_destroy(song_decoder);
    decoder = song_decoder = NULL; port = -1;
}
