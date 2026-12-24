#include "client.h"
#include "crypto.h"
#include "finder.h"
#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

enum { T_HELLO = 1, T_ACK = 2, T_PING = 3, T_INPUT = 4, T_KEYFRAME = 5, T_BYE = 6, T_VIDEO = 16, T_AUDIO = 17, T_STATUS = 18, T_PONG = 19, T_TROPHIES = 20 };
#define HDR 16
#define SALT 16
#define TAG 16
#define FRAG_HDR 20
#define MAX_PACKET 2048
#define MAX_FRAME (1 << 20)
#define SLOTS 6
#define PLACES 8
#define EXTRA 48

const char *dgr_find_routers; /* NULL: the public ones */
int dgr_find_test;

typedef struct { int used; uint32_t id; uint16_t count, missing; int key; uint64_t time; uint8_t *have; uint8_t *data; size_t len_last; } slot;

struct dgr_client {
    uint8_t psk[32], salt[SALT], c2s[32], s2c[32];
    int fd, keyed, running;
    uint32_t session;
    uint64_t seq, rx_high, rx_seen, last_rx, last_tx, last_kf;
    struct sockaddr_in host;
    dgr_callbacks cb;
    pthread_t thread;
    pthread_mutex_t lock;
    slot slots[SLOTS];
    int have_last, need_key;
    uint32_t last_id;
    dgr_stats stats;
    /* Without a known address: where the Mac may be. The one that answers with a valid key becomes `host`. */
    int find, place_count, votes[PLACES];
    struct sockaddr_in places[PLACES];
    int extra[EXTRA], extra_count; /* more sockets, for networks that change port with the destination: see finder.h */
    uint64_t last_extra;
    dgr_finder finder;
    uint64_t last_hello, last_resolve;
};

#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/rng.h>
#include <psp2/kernel/threadmgr.h>
uint64_t dgr_now_us(void) { return sceKernelGetProcessTimeWide(); }
#else
uint64_t dgr_now_us(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}
#endif
static void put32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void put64(uint8_t *p, uint64_t v) { put32(p, v >> 32); put32(p + 4, (uint32_t)v); }
static uint16_t get16(const uint8_t *p) { return p[0] << 8 | p[1]; }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint64_t get64(const uint8_t *p) { return (uint64_t)get32(p) << 32 | get32(p + 4); }

void dgr_random(uint8_t *p, size_t n) {
#ifdef __vita__
    sceKernelGetRandomNumber(p, n);
#else
    arc4random_buf(p, n);
#endif
}

static void header(uint8_t *p, int type, uint32_t session, uint64_t seq) {
    p[0] = 'D'; p[1] = 'G'; p[2] = 1; p[3] = type; put32(p + 4, session); put64(p + 8, seq);
}
static void nonce(uint8_t n[12], uint64_t seq) { memset(n, 0, 4); put64(n + 4, seq); }

static void send_raw(dgr_client *c, const uint8_t *p, size_t n) {
    sendto(c->fd, p, n, 0, (struct sockaddr *)&c->host, sizeof c->host);
    c->last_tx = dgr_now_us();
}
/* Caller holds the lock. */
static void transmit(dgr_client *c, int type, const uint8_t *payload, size_t n) {
    uint8_t p[MAX_PACKET], iv[12];
    if (!c->keyed || n > MAX_PACKET - HDR - TAG) return;
    c->seq++;
    header(p, type, c->session, c->seq); nonce(iv, c->seq);
    dgr_aead_seal(c->c2s, iv, p, HDR, payload, n, p + HDR, p + HDR + n);
    send_raw(c, p, HDR + n + TAG);
}
static void send_hello(dgr_client *c) {
    uint8_t p[HDR + SALT + 1 + TAG], key[32], iv[12], one = 1;
    header(p, T_HELLO, 0, 0); memcpy(p + HDR, c->salt, SALT); nonce(iv, 0);
    dgr_hkdf32(c->psk, c->salt, SALT, "dgr hello", key);
    dgr_aead_seal(key, iv, p, HDR + SALT, &one, 1, p + HDR + SALT, p + HDR + SALT + 1);
    uint64_t now = c->last_hello = dgr_now_us();
    if (c->find && c->extra_count && now - c->last_extra > 1000000) {
        c->last_extra = now;
        int best = 0;
        for (int i = 1; i < c->place_count; i++) if (c->votes[i] > c->votes[best]) best = i;
        for (int i = 0; i < c->place_count; i++) if (c->votes[i] * 3 >= c->votes[best])
            for (int k = 0; k < c->extra_count; k++) sendto(c->extra[k], p, sizeof p, 0, (struct sockaddr *)&c->places[i], sizeof c->places[i]);
    }
    if (!c->find) { send_raw(c, p, sizeof p); return; }
    if (!dgr_find_test) { /* same network: the Mac hears the broadcast */
        struct sockaddr_in all = c->host;
        all.sin_addr.s_addr = 0xffffffff;
        sendto(c->fd, p, sizeof p, 0, (struct sockaddr *)&all, sizeof all);
    }
    for (int i = 0; i < c->place_count; i++) sendto(c->fd, p, sizeof p, 0, (struct sockaddr *)&c->places[i], sizeof c->places[i]);
}

/* ---------- finding the Mac ---------- */
static void find_send(void *user, dgr_addr to, const uint8_t *data, size_t len) {
    dgr_client *c = user;
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET; a.sin_addr.s_addr = to.ip; a.sin_port = htons(to.port);
    sendto(c->fd, data, len, 0, (struct sockaddr *)&a, sizeof a);
}
static void find_found(void *user, dgr_addr peer) {
    dgr_client *c = user;
    for (int i = 0; i < c->place_count; i++)
        if (c->places[i].sin_addr.s_addr == peer.ip && c->places[i].sin_port == htons(peer.port)) { c->votes[i]++; return; }
    if (peer.port < 1024) return;
    int i = 0;
    if (c->place_count < PLACES) i = c->place_count++;
    else for (int k = 1; k < PLACES; k++) if (c->votes[k] < c->votes[i]) i = k; /* the one that fewest nodes know */
    c->votes[i] = 1;
    memset(&c->places[i], 0, sizeof c->places[i]);
    c->places[i].sin_family = AF_INET; c->places[i].sin_addr.s_addr = peer.ip; c->places[i].sin_port = htons(peer.port);
}
/* Asks the DNS for the public routers of the DHT. Slow: call it without the lock. */
static int resolve_routers(dgr_addr out[4]) {
    int n = 0;
    for (const char *p = dgr_find_routers ? dgr_find_routers : dgr_default_routers; *p && n < 4;) {
        char name[64]; size_t k = 0;
        while (*p && *p != ' ' && k < sizeof name - 1) name[k++] = *p++;
        while (*p == ' ') p++;
        name[k] = 0;
        char *colon = strchr(name, ':');
        if (!colon) continue;
        *colon = 0;
        struct hostent *h = gethostbyname(name);
        char *first = NULL;
        if (h && h->h_addrtype == AF_INET) memcpy(&first, (const char *)h->h_addr_list, sizeof first); /* macOS may not align this list */
        if (first) { memcpy(&out[n].ip, first, 4); out[n++].port = (uint16_t)atoi(colon + 1); }
    }
    return n;
}
static void set_up(int fd) {
    struct timeval tv = {0, 50000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    /* The console refuses sizes it finds too large: take the largest accepted. */
    for (int size = 1 << 20; size >= 1 << 16 && setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &size, sizeof size); size /= 2) {}
}
static void reset_session(dgr_client *c) {
    c->keyed = 0; c->seq = 0; c->rx_high = 0; c->rx_seen = 0; c->have_last = 0; c->need_key = 1;
    for (int i = 0; i < SLOTS; i++) c->slots[i].used = 0;
    dgr_random(c->salt, SALT);
}
static int replay_ok(dgr_client *c, uint64_t s) {
    if (s > c->rx_high) { uint64_t d = s - c->rx_high; c->rx_seen = d >= 64 ? 1 : (c->rx_seen << d) | 1; c->rx_high = s; return 1; }
    uint64_t age = c->rx_high - s;
    if (age >= 64 || (c->rx_seen >> age) & 1) return 0;
    c->rx_seen |= 1ULL << age; return 1;
}

static void video(dgr_client *c, const uint8_t *d, size_t n) {
    if (n < FRAG_HDR) return;
    uint32_t id = get32(d); uint16_t index = get16(d + 4), count = get16(d + 6);
    int key = d[8] & 1; uint64_t t = get64(d + 12);
    size_t len = n - FRAG_HDR;
    if (!count || index >= count || (size_t)count * 1150 > MAX_FRAME || len > 1150) return;
    if (c->have_last && (int32_t)(id - c->last_id) <= 0) return;
    slot *s = NULL, *victim = &c->slots[0];
    for (int i = 0; i < SLOTS; i++) {
        if (c->slots[i].used && c->slots[i].id == id) s = &c->slots[i];
        if (!c->slots[i].used) victim = &c->slots[i];
        else if (victim->used && (int32_t)(c->slots[i].id - victim->id) < 0) victim = &c->slots[i];
    }
    if (!s) {
        s = victim;
        if (!s->data) { s->data = malloc(MAX_FRAME); s->have = malloc(MAX_FRAME / 1150 + 1); if (!s->data || !s->have) return; }
        s->used = 1; s->id = id; s->count = count; s->missing = count; s->key = key; s->time = t; s->len_last = 0;
        memset(s->have, 0, count);
    }
    if (s->count != count || s->have[index]) return;
    if (index + 1 < count && len != 1150) return;
    memcpy(s->data + (size_t)index * 1150, d + FRAG_HDR, len);
    s->have[index] = 1; s->missing--;
    if (index + 1 == count) s->len_last = len;
    if (s->missing) return;
    int contiguous = c->have_last && id == c->last_id + 1;
    if (c->have_last) c->stats.lost += id - c->last_id - 1;
    c->have_last = 1; c->last_id = id; s->used = 0;
    for (int i = 0; i < SLOTS; i++) if (c->slots[i].used && (int32_t)(c->slots[i].id - id) <= 0) c->slots[i].used = 0;
    if (s->key) c->need_key = 0; else if (!contiguous) c->need_key = 1;
    c->stats.frames++;
    if (!c->need_key && c->cb.on_frame) c->cb.on_frame(c->cb.user, s->data, (size_t)(count - 1) * 1150 + s->len_last, s->key, s->time);
}

static void handle(dgr_client *c, uint8_t *p, size_t n, const struct sockaddr_in *from) {
    if (c->find) {
        dgr_addr a = {from->sin_addr.s_addr, ntohs(from->sin_port)};
        if (dgr_finder_packet(&c->finder, a, p, n, dgr_now_us())) return;
        if (n == HDR && p[0] == 'D' && p[1] == 'G' && !p[3]) return; /* the Mac opening the way through the routers */
    }
    c->stats.packets++;
    if (n < HDR + TAG || p[0] != 'D' || p[1] != 'G' || p[2] != 1) { c->stats.rejected++; return; }
    int type = p[3]; uint32_t session = get32(p + 4); uint64_t seq = get64(p + 8);
    uint8_t iv[12], body[MAX_PACKET]; nonce(iv, seq);
    if (type == T_ACK) {
        if (c->keyed || n < HDR + SALT + TAG) return;
        uint8_t salts[2 * SALT], key[32];
        memcpy(salts, c->salt, SALT); memcpy(salts + SALT, p + HDR, SALT);
        dgr_hkdf32(c->psk, salts, sizeof salts, "dgr ack", key);
        if (dgr_aead_open(key, iv, p, HDR + SALT, p + HDR + SALT, n - HDR - SALT - TAG, p + n - TAG, body)) return;
        dgr_hkdf32(c->psk, salts, sizeof salts, "dgr c2s", c->c2s);
        dgr_hkdf32(c->psk, salts, sizeof salts, "dgr s2c", c->s2c);
        if (c->find) c->host = *from; /* it proved that it has the key */
        c->session = session; c->keyed = 1; c->last_rx = dgr_now_us();
        transmit(c, T_PING, NULL, 0); /* proves we hold the keys: activates the session */
        return;
    }
    if (!c->keyed || session != c->session) { c->stats.rejected++; return; }
    size_t len = n - HDR - TAG;
    if (dgr_aead_open(c->s2c, iv, p, HDR, p + HDR, len, p + n - TAG, body) || !replay_ok(c, seq)) { c->stats.rejected++; return; }
    c->last_rx = dgr_now_us();
    if (type == T_VIDEO) {
        video(c, body, len);
        if (c->need_key && c->last_rx - c->last_kf > 100000) { c->last_kf = c->last_rx; transmit(c, T_KEYFRAME, NULL, 0); }
    } else if (type == T_AUDIO) { if (c->cb.on_audio) c->cb.on_audio(c->cb.user, body, len); }
    else if (type == T_TROPHIES && len >= 8) { if (c->cb.on_trophies) c->cb.on_trophies(c->cb.user, get64(body)); }
    else if (type == T_STATUS && len >= 1) {
        char text[520]; size_t t = len - 1 < sizeof text - 1 ? len - 1 : sizeof text - 1;
        memcpy(text, body + 1, t); text[t] = 0;
        if (c->cb.on_status) c->cb.on_status(c->cb.user, body[0], text);
    }
}

static int open_socket(void);
static void close_extra(dgr_client *c) { while (c->extra_count) close(c->extra[--c->extra_count]); }
/* The extra sockets matter only until one of them reaches the computer: that one becomes the socket of the stream. */
static void tend_extra(dgr_client *c) {
    if (c->keyed) { close_extra(c); return; }
    if (!c->extra_count && c->place_count && dgr_finder_symmetric(&c->finder))
        while (c->extra_count < EXTRA) {
            int fd = socket(AF_INET, SOCK_DGRAM, 0), size = 1 << 15;
            if (fd < 0) break;
            setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &size, sizeof size);
            c->extra[c->extra_count++] = fd;
        }
    for (int i = 0; i < c->extra_count && !c->keyed; i++) {
        uint8_t p[MAX_PACKET]; struct sockaddr_in from = {0}; socklen_t len = sizeof from;
        ssize_t n = recvfrom(c->extra[i], p, sizeof p, MSG_DONTWAIT, (struct sockaddr *)&from, &len);
        if (n <= 0) continue;
        int main_one = c->fd; c->fd = c->extra[i];
        handle(c, p, (size_t)n, &from);
        if (c->keyed) { c->extra[i] = main_one; set_up(c->fd); } else c->fd = main_one;
    }
}

static void *loop(void *arg) {
    dgr_client *c = arg;
    uint8_t buf[MAX_PACKET];
    int was_keyed = 0;
#ifdef __vita__
    /* Packets wait in a small buffer: empty it before anything else. */
    sceKernelChangeThreadPriority(SCE_KERNEL_THREAD_ID_SELF, 70);
    sceKernelChangeThreadCpuAffinityMask(SCE_KERNEL_THREAD_ID_SELF, SCE_KERNEL_CPU_MASK_USER_ALL);
#endif
    while (1) {
        struct sockaddr_in from = {0}; socklen_t from_len = sizeof from;
        ssize_t n = recvfrom(c->fd, buf, sizeof buf, 0, (struct sockaddr *)&from, &from_len); /* 50 ms timeout */
        int error = errno;
        if (c->find && !c->keyed && dgr_finder_needs_bootstrap(&c->finder) && (!c->last_resolve || dgr_now_us() - c->last_resolve > 5000000)) {
            dgr_addr routers[4]; int found = resolve_routers(routers);
            c->last_resolve = dgr_now_us();
            for (int i = 0; i < found; i++) dgr_finder_bootstrap(&c->finder, routers[i]);
        }
        pthread_mutex_lock(&c->lock);
        if (!c->running) { pthread_mutex_unlock(&c->lock); break; }
        if (n > 0) handle(c, buf, (size_t)n, &from);
        else if (n < 0 && error != EAGAIN && error != EWOULDBLOCK && error != EINTR) {
            c->stats.recv_errors++; c->stats.last_errno = error;
            /* The socket can die while the console sleeps: start over with a new one. */
            int fd = open_socket();
            if (fd >= 0) { close(c->fd); c->fd = fd; reset_session(c); }
        }
        uint64_t now = dgr_now_us();
        if (c->keyed && !was_keyed && c->cb.on_status) c->cb.on_status(c->cb.user, DGR_STATUS_CONNECTED, "");
        if (c->keyed && now - c->last_rx > 2500000) {
            c->stats.resets++;
            reset_session(c);
            if (c->cb.on_status) c->cb.on_status(c->cb.user, DGR_STATUS_RECONNECTING, "");
        }
        was_keyed = c->keyed;
        if (c->find) tend_extra(c);
        if (c->find && !c->keyed) dgr_finder_tick(&c->finder, now, 1);
        if (!c->keyed && now - c->last_hello > 250000) send_hello(c);
        else if (c->keyed && now - c->last_tx > 200000) transmit(c, T_PING, NULL, 0);
        pthread_mutex_unlock(&c->lock);
    }
    return NULL;
}

void dgr_client_stats(dgr_client *c, dgr_stats *out) {
    pthread_mutex_lock(&c->lock);
    *out = c->stats;
    if (c->find) {
        for (int i = 0; i < c->finder.theirs.count; i++) out->nodes += c->finder.theirs.nodes[i].token_len > 0;
        out->announced = (int)c->finder.announced; out->confirmed = (int)c->finder.confirmed; out->places = c->place_count;
        out->port = dgr_finder_external_port(&c->finder); out->symmetric = dgr_finder_symmetric(&c->finder); out->extra = c->extra_count;
    }
    pthread_mutex_unlock(&c->lock);
}

static int open_socket(void) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    set_up(fd);
    int yes = 1; setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &yes, sizeof yes);
    return fd;
}

dgr_client *dgr_client_start(const uint8_t psk[32], const char *host, uint16_t port, dgr_callbacks cb) {
    dgr_client *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    memcpy(c->psk, psk, 32); c->cb = cb; c->running = 1;
    c->host.sin_family = AF_INET; c->host.sin_port = htons(port);
    c->find = !host;
    if (host && inet_pton(AF_INET, host, &c->host.sin_addr) != 1) { free(c); return NULL; }
    if (c->find) {
        uint8_t seed[20]; dgr_random(seed, sizeof seed);
        dgr_find_callbacks f = {c, find_send, find_found};
        dgr_finder_init(&c->finder, psk, DGR_ROLE_VITA, seed, dgr_find_test, f);
    }
    c->fd = open_socket();
    if (c->fd < 0) { free(c); return NULL; }
    pthread_mutex_init(&c->lock, NULL);
    reset_session(c);
    if (c->cb.on_status) c->cb.on_status(c->cb.user, c->find ? DGR_STATUS_SEARCHING : DGR_STATUS_CONNECTING, "");
    send_hello(c);
    if (pthread_create(&c->thread, NULL, loop, c)) { close(c->fd); free(c); return NULL; }
    return c;
}
void dgr_client_send_pad(dgr_client *c, const dgr_pad *pad) {
    uint8_t p[8]; put32(p, pad->buttons); p[4] = pad->lx; p[5] = pad->ly; p[6] = pad->rx; p[7] = pad->ry;
    pthread_mutex_lock(&c->lock); transmit(c, T_INPUT, p, 8); pthread_mutex_unlock(&c->lock);
}
void dgr_client_request_keyframe(dgr_client *c) {
    pthread_mutex_lock(&c->lock); c->need_key = 1; transmit(c, T_KEYFRAME, NULL, 0); pthread_mutex_unlock(&c->lock);
}
void dgr_client_stop(dgr_client *c, int goodbye) {
    pthread_mutex_lock(&c->lock);
    if (goodbye) for (int i = 0; i < 3; i++) transmit(c, T_BYE, NULL, 0); /* three copies in case one is lost */
    c->running = 0;
    pthread_mutex_unlock(&c->lock);
    pthread_join(c->thread, NULL);
    close_extra(c); close(c->fd);
    for (int i = 0; i < SLOTS; i++) { free(c->slots[i].data); free(c->slots[i].have); }
    pthread_mutex_destroy(&c->lock);
    free(c);
}
