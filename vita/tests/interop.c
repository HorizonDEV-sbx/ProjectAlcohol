/* Runs the Vita network core on the Mac against the real dgr-host. Usage: interop <pairing.key> <port> <seconds> [vanish] */
#include "../src/core/client.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int frames, keys, bad, audio, streaming;
static uint64_t max_gap, last;
static FILE *dump; /* DGR_DUMP: file for the received H.264 */
static void on_frame(void *u, const uint8_t *d, size_t n, int key, uint64_t t) {
    (void)u; (void)t;
    if (dump) fwrite(d, 1, n, dump);
    if (n < 5 || memcmp(d, "\0\0\0\1", 4)) bad++;
    if (key) { int sps = 0; for (size_t i = 0; i + 4 < n; i++) if (!memcmp(d + i, "\0\0\0\1", 4) && (d[i + 4] & 31) == 7) sps = 1; keys++; if (!sps) bad++; }
    uint64_t now = dgr_now_us(); if (last && now - last > max_gap) max_gap = now - last; last = now;
    frames++;
}
static void on_audio(void *u, const uint8_t *d, size_t n) { (void)u; (void)d; if (n) audio++; }
static void on_status(void *u, int code, const char *t) { (void)u; printf("status %d %s\n", code, t); if (code == 3) streaming = 1; fflush(stdout); }

int main(int argc, char **argv) {
    if (argc < 4) return 2;
    /* DGR_ROUTERS: find the host through these nodes instead of connecting to 127.0.0.1 */
    const char *routers = getenv("DGR_ROUTERS");
    if (routers) { dgr_find_routers = routers; dgr_find_test = 1; }
    if (getenv("DGR_DUMP")) dump = fopen(getenv("DGR_DUMP"), "wb");
    uint8_t psk[32]; FILE *f = fopen(argv[1], "rb");
    if (!f || fread(psk, 1, 32, f) != 32) { puts("cannot read key"); return 2; }
    fclose(f);
    dgr_callbacks cb = {NULL, on_frame, on_audio, on_status, NULL};
    dgr_client *c = dgr_client_start(psk, routers ? NULL : "127.0.0.1", (uint16_t)atoi(argv[2]), cb);
    if (!c) { puts("start failed"); return 2; }
    int secs = atoi(argv[3]);
    for (int i = 0; i < secs * 20; i++) {
        dgr_pad p = {0};
        if (i == 40) p.buttons = DGR_CROSS;
        if (i == 50) p.lx = 120;
        dgr_client_send_pad(c, &p);
        usleep(50000);
    }
    dgr_client_stop(c, argc < 5);
    printf("frames %d (%.1f fps) keyframes %d malformed %d audio packets %d max gap %.1f ms streaming %d\n",
           frames, frames / (double)secs, keys, bad, audio, max_gap / 1000.0, streaming);
    return !(frames > secs * 50 && bad == 0 && audio > 0 && streaming);
}
