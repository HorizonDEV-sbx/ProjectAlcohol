#include "audio.h"
#include "core/client.h"
#include "core/pair.h"
#include "menu.h"
#include "quick.h"
#include "trophies.h"
#include "video.h"
#include <psp2/ctrl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/power.h>
#include <psp2/sysmodule.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vita2d.h>

#define DATA "ux0:data/DGRS00001/"
#define QUEUE 12       /* encoded frames: 200 ms, for the bursts of a real Wi-Fi */
#define TEXTURES 4    /* one on screen, one being decoded, two ready */
#define READY 2
#define MAX_AU (1 << 20)

typedef struct { uint8_t *data; size_t len; } access_unit;
static access_unit queue[QUEUE], work; /* work: the one being decoded, swapped with a place of the queue */
static int q_head, q_count, q_overflow, status_code = DGR_STATUS_CONNECTING;
static char status_text[256]; /* what the computer added to the status */
static dgr_settings set;
#define T(id) dgr_text(set.language, DGR_T_##id)
static uint64_t last_picture_us, status_since;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t arrived = PTHREAD_COND_INITIALIZER;
static dgr_client *client;

static vita2d_texture *tex[TEXTURES];
static int front = -1, ready[READY], ready_count, decoding, busy, want_key;
static uint32_t decoded, decode_errors, unseen, last_decode;
static uint64_t longest_decode, longest_gap, last_arrival;

static void on_frame(void *u, const uint8_t *d, size_t n, int key, uint64_t t) {
    (void)u; (void)t;
    if (n > MAX_AU) return;
    uint64_t now = dgr_now_us();
    pthread_mutex_lock(&lock);
    if (last_arrival && now - last_arrival > longest_gap) longest_gap = now - last_arrival;
    last_arrival = now;
    if (q_count == QUEUE || q_overflow) {
        /* The decoder fell behind. Throw everything away and continue from the next keyframe. */
        if (!key) { q_overflow = 1; pthread_mutex_unlock(&lock); return; }
        q_count = 0; q_overflow = 0;
    }
    access_unit *a = &queue[(q_head + q_count) % QUEUE];
    memcpy(a->data, d, n); a->len = n; q_count++;
    pthread_cond_signal(&arrived);
    pthread_mutex_unlock(&lock);
}

/* Decodes apart from drawing, so neither waits for the other. */
static void *decode_loop(void *arg) {
    (void)arg;
    sceKernelChangeThreadPriority(SCE_KERNEL_THREAD_ID_SELF, 80);
    sceKernelChangeThreadCpuAffinityMask(SCE_KERNEL_THREAD_ID_SELF, SCE_KERNEL_CPU_MASK_USER_ALL);
    pthread_mutex_lock(&lock);
    for (;;) {
        while (decoding && !q_count) pthread_cond_wait(&arrived, &lock);
        if (!decoding) break;
        access_unit a = queue[q_head]; queue[q_head] = work; work = a;
        q_head = (q_head + 1) % QUEUE; q_count--;
        int t = 0;
        while (t == front || (ready_count > 0 && t == ready[0]) || (ready_count > 1 && t == ready[1])) t++;
        busy = 1;
        pthread_mutex_unlock(&lock);
        uint64_t start = dgr_now_us();
        int r = video_decode(work.data, work.len, tex[t]);
        uint64_t took = dgr_now_us() - start;
        pthread_mutex_lock(&lock);
        busy = 0; last_decode = (uint32_t)r;
        /* The first answers one by one, then the first errors: enough to understand a refused stream. */
        static int told, told_errors;
        if (told < 20 || (r < 0 && told_errors < 20)) {
            told++; told_errors += r < 0;
            dgr_log("picture: %u bytes, type %d, answer 0x%08x, %u us", (unsigned)work.len, work.len > 4 ? work.data[4] & 31 : 0, (unsigned)r, (unsigned)took);
        }
        if (took > longest_decode) longest_decode = took;
        if (r < 0) { decode_errors++; want_key = 1; }
        if (r > 0) {
            decoded++;
            if (ready_count == READY) { ready[0] = ready[1]; ready_count--; unseen++; }
            ready[ready_count++] = t;
        }
    }
    pthread_mutex_unlock(&lock);
    return NULL;
}
static void on_audio(void *u, const uint8_t *d, size_t n) { (void)u; audio_push_opus(d, n); }
static void on_trophies(void *u, uint64_t mask) { (void)u; trophies_unlocked(mask); }
static void on_status(void *u, int code, const char *text) {
    (void)u;
    pthread_mutex_lock(&lock);
    status_code = code;
    snprintf(status_text, sizeof status_text, "%s", text);
    status_since = dgr_now_us();
    pthread_mutex_unlock(&lock);
}

/* Lines are kept in memory and saved by a slow thread: writing to the card would stop the picture. */
static char log_text[48 << 10];
static size_t log_len, log_saved;
static volatile int log_running;
static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;
void dgr_log(const char *format, ...) {
    char line[320];
    va_list args; va_start(args, format); vsnprintf(line, sizeof line, format, args); va_end(args);
    puts(line);
    size_t n = strlen(line);
    pthread_mutex_lock(&log_lock);
    if (log_len + n + 1 <= sizeof log_text) { memcpy(log_text + log_len, line, n); log_text[log_len + n] = '\n'; log_len += n + 1; }
    pthread_mutex_unlock(&log_lock);
}
static void log_save(void) {
    pthread_mutex_lock(&log_lock); size_t to = log_len; pthread_mutex_unlock(&log_lock);
    if (to == log_saved) return;
    FILE *f = fopen(DATA "log.txt", log_saved ? "ab" : "wb");
    if (!f) return;
    fwrite(log_text + log_saved, 1, to - log_saved, f); fclose(f);
    log_saved = to;
}
static void *log_loop(void *arg) {
    (void)arg;
    sceKernelChangeThreadPriority(SCE_KERNEL_THREAD_ID_SELF, 190);
    for (int i = 1; log_running; i++) { sceKernelDelayThread(100000); if (i % 50 == 0) log_save(); }
    return NULL;
}

static int read_file(const char *path, void *buf, size_t max) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    int n = (int)fread(buf, 1, max, f);
    fclose(f);
    return n;
}

static void message_loop(vita2d_pgf *font, const char *text) {
    SceCtrlData pad;
    for (;;) {
        pad_read(&pad);
        if (pad.buttons & SCE_CTRL_START) break;
        vita2d_start_drawing(); vita2d_clear_screen();
        vita2d_pgf_draw_text(font, 40, 80, RGBA8(255, 255, 255, 255), 1.0f, text);
        vita2d_pgf_draw_text(font, 40, 500, RGBA8(160, 160, 160, 255), 0.8f, T(PRESS_START_QUIT));
        vita2d_end_drawing(); vita2d_swap_buffers();
    }
}

/* The code shown by the Mac, typed with the directional buttons. Returns 1 and the key, or 0 to leave. */
static int code_screen(vita2d_pgf *font, uint8_t key[32]) {
    const unsigned white = RGBA8(255, 255, 255, 255), grey = RGBA8(160, 160, 160, 255), pink = RGBA8(255, 92, 147, 255);
    char typed[DGR_CODE_LEN + 1] = {0}, code[DGR_CODE_LEN + 1];
    int at = 0, n = 0, wrong = 0;
    SceCtrlData pad; unsigned before = ~0u;
    for (;;) {
        pad_read(&pad);
        unsigned hit = pad.buttons & ~before; before = pad.buttons;
        if (hit & SCE_CTRL_LEFT) at = (at & ~7) | ((at + 7) & 7);
        if (hit & SCE_CTRL_RIGHT) at = (at & ~7) | ((at + 1) & 7);
        if (hit & SCE_CTRL_UP) at = (at + 24) & 31;
        if (hit & SCE_CTRL_DOWN) at = (at + 8) & 31;
        if (hit & SCE_CTRL_CROSS && n < DGR_CODE_LEN) { typed[n++] = dgr_code_alphabet[at]; typed[n] = 0; wrong = 0; }
        if (hit & SCE_CTRL_CIRCLE && n) { typed[--n] = 0; wrong = 0; }
        if (hit & SCE_CTRL_SELECT) return 0;
        int ready = n == DGR_CODE_LEN && hit & SCE_CTRL_START;
        if (ready && dgr_code_parse(typed, code)) { wrong = 1; ready = 0; }

        vita2d_start_drawing(); vita2d_clear_screen();
        vita2d_pgf_draw_text(font, 60, 60, white, 1.2f, T(ENTER_CODE));
        for (int i = 0; i < DGR_CODE_LEN; i++) {
            char c[2] = {i < n ? typed[i] : '_', 0};
            vita2d_pgf_draw_text(font, 60 + i * 48 + i / 4 * 24, 135, i == n ? pink : white, 1.6f, c);
        }
        for (int i = 0; i < 32; i++) {
            int x = 200 + i % 8 * 70, y = 180 + i / 8 * 62; char c[2] = {dgr_code_alphabet[i], 0};
            vita2d_draw_rectangle(x, y, 60, 52, i == at ? pink : RGBA8(45, 30, 60, 255));
            vita2d_pgf_draw_text(font, x + 20, y + 36, white, 1.3f, c);
        }
        vita2d_pgf_draw_text(font, 60, 470, wrong ? pink : grey, 0.9f, ready ? T(PAIRING_NOW) : wrong ? T(WRONG_CODE) :
                             n == DGR_CODE_LEN ? T(PRESS_START) : T(ONLY_ONCE));
        vita2d_pgf_draw_text(font, 60, 515, grey, 0.8f, T(CODE_KEYS));
        vita2d_end_drawing(); vita2d_swap_buffers();
        if (!ready) continue;
        dgr_code_key(code, key);
        sceIoMkdir("ux0:data", 0777); sceIoMkdir("ux0:data/DGRS00001", 0777);
        FILE *f = fopen(DATA "pairing.key", "wb");
        int saved = f && fwrite(key, 1, 32, f) == 32;
        if (f && fclose(f)) saved = 0;
        if (!saved) message_loop(font, T(NOT_SAVED));
        return saved;
    }
}

static int8_t axis(unsigned char v) { int x = (int)v - 128; return (int8_t)(x < -127 ? -127 : x > 127 ? 127 : x); }

/* After the stream: nothing of it may appear when another one begins. */
static void forget_pictures(void) {
    vita2d_wait_rendering_done();
    pthread_mutex_lock(&lock);
    q_count = 0;
    while (busy) { pthread_mutex_unlock(&lock); sceKernelDelayThread(2000); pthread_mutex_lock(&lock); }
    ready_count = want_key = q_overflow = 0; front = -1;
    last_arrival = longest_gap = longest_decode = last_picture_us = 0;
    status_code = DGR_STATUS_CONNECTING; status_text[0] = 0;
    pthread_mutex_unlock(&lock);
    audio_reset();
}

/* What is going on, in the player's language. Call with `lock` held. */
static void describe(char *out, size_t size, const dgr_stats *found, uint64_t now) {
    static const dgr_text_id names[] = {DGR_T_NONE, DGR_T_GAME_STARTING, DGR_T_GAME_WAITING, DGR_T_NONE, DGR_T_LAUNCH_OFF, DGR_T_NO_PERMISSION, DGR_T_COMPUTER_ERROR};
    const char *first = T(CONNECTING), *more = dgr_text_received(set.language, status_text);
    int looking = status_code == DGR_STATUS_SEARCHING || status_code == DGR_STATUS_RECONNECTING;
    if (status_code >= 0 && status_code <= 6) first = dgr_text(set.language, names[status_code]);
    else if (status_code == DGR_STATUS_SEARCHING) first = T(SEARCHING);
    else if (status_code == DGR_STATUS_CONNECTED) first = T(CONNECTED);
    else if (status_code == DGR_STATUS_RECONNECTING) first = T(RECONNECTING);
    if (looking && now > status_since + 15000000) more = found->symmetric ? T(SEARCH_HARD) : !found->nodes ? T(NO_NETWORK) : now > status_since + 25000000 ? T(SEARCH_LONG) : "";
    snprintf(out, size, "%s%s%s", first, *first && *more ? "\n" : "", more);
}
static unsigned stat_empty(void) { unsigned e, k; audio_stats(&e, &k); return e; }

/* The game on the screen, until the player leaves. */
static void stream(vita2d_pgf *font, uint8_t psk[32], const char *ip, int port, int sound) {
    dgr_callbacks cb = {NULL, on_frame, sound ? on_audio : NULL, on_status, on_trophies};
    client = dgr_client_start(psk, ip, (uint16_t)port, cb);
    if (!client) { message_loop(font, T(BAD_ADDRESS)); return; }

    uint32_t shown = 0; uint64_t last_log = 0, last_key_request = 0, last_loop = 0, longest_loop = 0;
    uint64_t quit_since = 0, pair_since = 0;
    dgr_stats found = {0};
    SceCtrlData pad;
    unsigned old = ~0u; /* buttons still pressed since the menu: not for the game */
    for (;;) {
        femme_note(&set, 0);
        pad_read(&pad);
        old &= pad.buttons; pad.buttons &= ~old;
        dgr_pad p = {0, axis(pad.lx), axis(pad.ly), axis(pad.rx), axis(pad.ry)};
        static const struct { unsigned vita; uint32_t ours; } map[] = {
            {SCE_CTRL_UP, DGR_UP}, {SCE_CTRL_DOWN, DGR_DOWN}, {SCE_CTRL_LEFT, DGR_LEFT}, {SCE_CTRL_RIGHT, DGR_RIGHT},
            {SCE_CTRL_CROSS, DGR_CROSS}, {SCE_CTRL_CIRCLE, DGR_CIRCLE}, {SCE_CTRL_SQUARE, DGR_SQUARE}, {SCE_CTRL_TRIANGLE, DGR_TRIANGLE},
            {SCE_CTRL_LTRIGGER, DGR_L}, {SCE_CTRL_RTRIGGER, DGR_R}, {SCE_CTRL_START, DGR_START}, {SCE_CTRL_SELECT, DGR_SELECT}};
        for (unsigned i = 0; i < sizeof map / sizeof map[0]; i++) if (pad.buttons & map[i].vita) p.buttons |= map[i].ours;

        /* START + SELECT held for one second: leave and close the game on the Mac. */
        int combo = (pad.buttons & (SCE_CTRL_START | SCE_CTRL_SELECT)) == (SCE_CTRL_START | SCE_CTRL_SELECT);
        uint64_t now = dgr_now_us();
        if (combo) { if (!quit_since) quit_since = now; else if (now - quit_since > 1000000) break; p.buttons &= ~(DGR_START | DGR_SELECT); }
        else quit_since = 0;
        /* TRIANGLE held before any picture: type another code. */
        if (front < 0 && pad.buttons & SCE_CTRL_TRIANGLE) {
            if (!pair_since) pair_since = now;
            else if (now - pair_since > 1000000) {
                pair_since = 0;
                if (code_screen(font, psk)) {
                    dgr_client_stop(client, 0);
                    client = dgr_client_start(psk, ip, (uint16_t)port, cb);
                    if (!client) return;
                }
                continue;
            }
        } else pair_since = 0;
        dgr_client_send_pad(client, &p);

        /* One new picture for each refresh of the screen: two in store smooth out the irregular arrivals. */
        vita2d_wait_rendering_done(); /* the texture we are about to give back is no longer being read */
        pthread_mutex_lock(&lock);
        if (ready_count) { if (front < 0) audio_song_play(0, 1); front = ready[0]; ready[0] = ready[1]; ready_count--; shown++; last_picture_us = dgr_now_us(); }
        int ask = want_key || q_overflow;
        pthread_mutex_unlock(&lock);
        /* After falling behind nothing can be shown until a keyframe: ask for it, or the picture stays still for seconds. */
        if (ask && now - last_key_request > 200000) {
            pthread_mutex_lock(&lock); want_key = 0; pthread_mutex_unlock(&lock);
            last_key_request = now; dgr_client_request_keyframe(client);
        }

        if (last_loop && now - last_loop > longest_loop) longest_loop = now - last_loop;
        last_loop = now;
        if (now - last_log > 2000000) {
            dgr_stats st; dgr_client_stats(client, &st); last_log = now; found = st;
            if (!st.frames) dgr_log("search: status %d, nodes %d, announced %d, confirmed %d, places %d, port %d, changing ports %d, extra sockets %d", status_code,
                                    st.nodes, st.announced, st.confirmed, st.places, st.port, st.symmetric, st.extra);
            unsigned empty, skipped; audio_stats(&empty, &skipped);
            pthread_mutex_lock(&lock);
            uint32_t d = decoded, e = decode_errors, x = unseen, l = last_decode;
            unsigned gap = longest_gap / 1000, dec = longest_decode / 1000, loop = longest_loop / 1000;
            longest_gap = longest_decode = longest_loop = 0;
            pthread_mutex_unlock(&lock);
            dgr_log("dgr: packets %u rejected %u frames %u lost %u decoded %u shown %u unseen %u decode_errors %u last 0x%08x | ms: gap %u decode %u loop %u | "
                    "audio empty %u skipped %u | recv_errors %u errno %d resets %u", (unsigned)st.packets, (unsigned)st.rejected, (unsigned)st.frames,
                    (unsigned)st.lost, (unsigned)d, (unsigned)shown, (unsigned)x, (unsigned)e, (unsigned)l, gap, dec, loop, empty, skipped,
                    (unsigned)st.recv_errors, st.last_errno, (unsigned)st.resets);
        }
        char text[512]; int code;
        pthread_mutex_lock(&lock); code = status_code; describe(text, sizeof text, &found, now); pthread_mutex_unlock(&lock);
        vita2d_start_drawing(); vita2d_clear_screen();
        if (front >= 0) vita2d_draw_texture(tex[front], 0, 0);
        int stalled = front >= 0 && dgr_now_us() - last_picture_us > 1500000; /* not `now`: the picture may be newer */
        if (front < 0 || code != DGR_STATUS_STREAMING || stalled) {
            vita2d_draw_rectangle(0, 430, DGR_W, 114, RGBA8(0, 0, 0, 200));
            char *second = strchr(text, '\n'); if (second) *second++ = 0; /* drawn apart: the font's own lines are too close */
            vita2d_pgf_draw_text(font, 30, 460, RGBA8(255, 255, 255, 255), 1.0f, stalled && code == DGR_STATUS_STREAMING ? T(WEAK) : text);
            if (second) vita2d_pgf_draw_text(font, 30, 491, RGBA8(210, 210, 210, 255), 0.85f, second);
            vita2d_pgf_draw_text(font, 30, 526, RGBA8(170, 170, 170, 255), 0.75f, front < 0 ?
                                 T(HOLD_CODE) : T(HOLD_BACK));
        }
        if (set.stats && front >= 0) {
            static uint64_t since; static uint32_t shown_then, lost_then; static char line[96];
            if (now - since > 1000000) {
                dgr_stats st; dgr_client_stats(client, &st);
                if (now - since < 3000000) snprintf(line, sizeof line, T(STATS_LINE), (shown - shown_then) * 1e6 / (double)(now - since),
                                                    (unsigned)(st.lost - lost_then), stat_empty());
                since = now; shown_then = shown; lost_then = st.lost;
            }
            vita2d_draw_rectangle(0, 0, 330, 30, RGBA8(0, 0, 0, 150));
            vita2d_pgf_draw_text(font, 10, 21, RGBA8(255, 255, 255, 255), 0.8f, line);
        }
        if (quit_since) vita2d_pgf_draw_text(font, 30, 64, RGBA8(255, 220, 120, 255), 1.0f, T(LEAVING));
        vita2d_end_drawing(); vita2d_swap_buffers();
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
    }
}

int main(void) {
    scePowerSetArmClockFrequency(444); scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222); scePowerSetGpuXbarClockFrequency(166);
    vita2d_init();
    vita2d_set_clear_color(RGBA8(0, 0, 0, 255));
    vita2d_set_vblank_wait(1); /* no tearing on the Vita screen */
    vita2d_pgf *font = vita2d_load_default_pgf();
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);

    uint8_t psk[32];
    char host_line[128] = {0}, ip[64] = {0};
    int port = 47620;
    int paired = read_file(DATA "pairing.key", psk, sizeof psk) == 32;
    /* Optional, for special networks: a fixed address. Normally the computer is found alone. */
    int fixed = read_file(DATA "host.txt", host_line, sizeof host_line - 1) > 0 && sscanf(host_line, "%63s %d", ip, &port) >= 1;

    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    static char net_memory[4 << 20];
    SceNetInitParam net = {net_memory, sizeof net_memory, 0};
    sceNetInit(&net); sceNetCtlInit();

    int textures = 0;
    for (int i = 0; i < TEXTURES; i++) textures += (tex[i] = video_create_texture()) != NULL;
    work.data = malloc(MAX_AU);
    int memory = work.data != NULL;
    for (int i = 0; i < QUEUE; i++) memory &= (queue[i].data = malloc(MAX_AU)) != NULL;
    int verr = video_init(), aerr = audio_init();
    dgr_log("textures %d, memory %d, audio 0x%08x", textures, memory, (unsigned)aerr);
    pthread_t decoder_thread, log_thread;
    if (verr >= 0 && textures == TEXTURES && memory) {
        decoding = 1;
        if (pthread_create(&decoder_thread, NULL, decode_loop, NULL)) decoding = 0;
    }
    if (!decoding) {
        log_save();
        char m[128]; settings_load(&set); snprintf(m, sizeof m, "%s (0x%08X)", T(NO_DECODER), (unsigned)verr);
        message_loop(font, m); goto done;
    }
    log_save(); /* before the system window of the trophies, which the player may close together with the game */
    log_running = 1;
    if (pthread_create(&log_thread, NULL, log_loop, NULL)) log_running = 0;

    menu_init();
    settings_load(&set);
    quick_init(set.quick);
    int quick = quick_pressed() && set.quick;
    for (int options = 0, trophies = 0;; quick = 0) {
        int choice = quick ? MENU_PLAY : menu_run(&set, fixed, options);
        options = choice == MENU_PAIR;
        if (choice == MENU_QUIT) break;
        /* The code: when asked, and the first time. */
        if (choice == MENU_PAIR || !paired) { int typed = code_screen(font, psk); paired |= typed; if (options || !typed) continue; }
        if (!trophies) { trophies_init(); trophies = 1; }
        stream(font, psk, fixed && !set.find ? ip : NULL, port, aerr >= 0);
        if (client) { dgr_client_stop(client, 1); client = NULL; }
        forget_pictures();
    }

done:
    if (decoding) {
        pthread_mutex_lock(&lock); decoding = 0; pthread_cond_signal(&arrived); pthread_mutex_unlock(&lock);
        pthread_join(decoder_thread, NULL);
    }
    trophies_fini();
    if (log_running) { log_running = 0; pthread_join(log_thread, NULL); }
    log_save();
    audio_fini(); menu_fini(); video_fini();
    vita2d_fini();
    sceKernelExitProcess(0);
    return 0;
}
