/* The finder and the pairing code, in a simulated internet: a DHT of 80 nodes, 40 ms of delay, lost packets, and a
   router in front of each side that only lets in packets from addresses it has already sent to in the last 30 seconds. Some nodes
   are fake, as in the real one: they copy the identifier they are asked for, forget the announcements and invent addresses. */
#include "../src/core/finder.h"
#include "../src/core/pair.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NODES 80
#define FAKES 24 /* the last ones, all in the same place */
#define SENT 8192
#define QUEUE 4096
static int failed;
static void check(int ok, const char *what) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); failed += !ok; }

typedef struct { dgr_addr to, from; uint8_t d[1200]; size_t n; uint64_t at; int used; } packet;
typedef struct { uint8_t id[20]; dgr_addr addr; struct { uint8_t topic[20]; dgr_addr a; } peers[64]; int count; } node;
typedef struct { uint32_t ip; int symmetric; uint16_t forwarded; struct { dgr_addr to; int socket; uint16_t port; uint64_t at; } sent[SENT]; int count, side; } router;
static packet queue_[QUEUE]; static node nodes[NODES]; static router routers[2]; static dgr_finder finders[2];
static uint64_t now; static int fakes, loss, hellos_in, dht_packets, knocks; static dgr_addr places[16]; static int place_count;

static int eq(dgr_addr a, dgr_addr b) { return a.ip == b.ip && a.port == b.port; }
static void post(dgr_addr from, dgr_addr to, const uint8_t *d, size_t n) {
    if (rand() % 100 < loss) return;
    for (int i = 0; i < QUEUE; i++) if (!queue_[i].used) {
        queue_[i] = (packet){.to = to, .from = from, .n = n, .at = now + 40000, .used = 1}; memcpy(queue_[i].d, d, n); return;
    }
    check(0, "simulation queue full");
}
static void leave_from(router *r, int socket, dgr_addr to, const uint8_t *d, size_t n) {
    int i = 0;
    while (i < r->count && !(eq(r->sent[i].to, to) && r->sent[i].socket == socket)) i++;
    if (i == r->count) {
        if (r->count == SENT) { check(0, "router full"); return; }
        r->count++; r->sent[i].to = to; r->sent[i].socket = socket;
        r->sent[i].port = (uint16_t)(r->symmetric ? 1024 + rand() % 64512 : 40000 + socket);
    }
    r->sent[i].at = now;
    post((dgr_addr){r->ip, r->sent[i].port}, to, d, n);
}
static void leave(router *r, dgr_addr to, const uint8_t *d, size_t n) { leave_from(r, 0, to, d, n); }
static int enters(router *r, dgr_addr from, uint16_t port) {
    if (r->forwarded && port == r->forwarded) return 1;
    for (int i = 0; i < r->count; i++) if (eq(r->sent[i].to, from) && port == r->sent[i].port && now - r->sent[i].at < 30000000) return 1;
    return 0;
}
static void on_send(void *u, dgr_addr to, const uint8_t *d, size_t n) { dht_packets++; leave(u, to, d, n); }
static void on_found(void *u, dgr_addr p) {
    router *r = u;
    if (!r->side) { knocks++; leave(r, p, (const uint8_t *)"DG\1\0", 4); return; }
    for (int i = 0; i < place_count; i++) if (eq(places[i], p)) return;
    if (place_count < 16) places[place_count++] = p;
}

static const uint8_t *after(const packet *p, const char *key) {
    size_t k = strlen(key);
    for (size_t i = 0; i + k <= p->n; i++) if (!memcmp(p->d + i, key, k)) return p->d + i + k;
    return NULL;
}
static const uint8_t *sort_topic;
static int by_distance(const void *a, const void *b) {
    for (int i = 0; i < 20; i++) { int x = nodes[*(const int *)a].id[i] ^ sort_topic[i], y = nodes[*(const int *)b].id[i] ^ sort_topic[i]; if (x != y) return x - y; }
    return 0;
}
static void node_answers(node *me, const packet *p) {
    uint8_t out[1200]; size_t k = 0; const uint8_t *topic = after(p, "9:info_hash20:"), *tx = after(p, "1:t4:");
#define T(s) (memcpy(out + k, s, strlen(s)), k += strlen(s))
#define B(s, n) (memcpy(out + k, s, n), k += (n))
    uint8_t from[6]; memcpy(from, &p->from.ip, 4); from[4] = p->from.port >> 8; from[5] = (uint8_t)p->from.port;
    if (!topic || !tx) { check(0, "malformed question"); return; }
    T("d2:ip6:"); B(from, 6); T("1:rd2:id20:"); B(me->id, 20);
    if (me - nodes >= NODES - fakes) {
        k = 0; T("d2:ip6:"); B(from, 6); T("1:rd2:id20:"); B(topic, 19); out[k++] = (uint8_t)(me - nodes);
        if (!after(p, "announce_peer")) {
            T("5:nodes208:");
            for (int i = 0; i < 8; i++) { node *o = &nodes[NODES - 1 - rand() % fakes]; uint8_t c[6]; memcpy(c, &o->addr.ip, 4); c[4] = o->addr.port >> 8; c[5] = (uint8_t)o->addr.port; B(topic, 19); out[k++] = (uint8_t)(o - nodes); B(c, 6); }
            T("5:token4:"); B(from, 4); T("6:valuesl6:\x09\x09\x09\x09\x1a\xe1""e");
        }
        T("e1:t4:"); B(tx, 4); T("1:y1:re"); post(me->addr, p->from, out, k); return;
    }
    if (after(p, "announce_peer")) {
        const uint8_t *port = after(p, "4:porti"), *implied = after(p, "implied_porti"), *token = after(p, "5:token4:");
        dgr_addr a = {p->from.ip, implied && *implied == '1' ? p->from.port : (uint16_t)atoi((const char *)port)};
        if (!token || memcmp(token, from, 4)) return;
        int i = 0;
        while (i < me->count && !(eq(me->peers[i].a, a) && !memcmp(me->peers[i].topic, topic, 20))) i++;
        if (i == me->count && i < 64) { me->count++; me->peers[i].a = a; memcpy(me->peers[i].topic, topic, 20); }
        T("e1:t4:"); B(tx, 4); T("1:y1:re"); post(me->addr, p->from, out, k); return;
    }
    /* Every real node also hands out a fake one. */
    int order[NODES]; for (int i = 0; i < NODES; i++) order[i] = i;
    sort_topic = topic; qsort(order, (size_t)(NODES - fakes), sizeof order[0], by_distance);
    /* Far nodes only know a part of the others, so that several steps are needed. */
    int pool = 8 + 4 * (int)(me - nodes) % 40; T("5:nodes208:");
    for (int i = 0; i < 8; i++) { node *o = &nodes[i == 7 && fakes ? NODES - 1 - rand() % fakes : order[pool - 8 + i]]; uint8_t c[6]; memcpy(c, &o->addr.ip, 4); c[4] = o->addr.port >> 8; c[5] = (uint8_t)o->addr.port; B(o->id, 20); B(c, 6); }
    T("5:token4:"); B(from, 4); T("6:valuesl");
    for (int i = 0; i < me->count; i++) if (!memcmp(me->peers[i].topic, topic, 20)) {
        uint8_t c[6]; memcpy(c, &me->peers[i].a.ip, 4); c[4] = me->peers[i].a.port >> 8; c[5] = (uint8_t)me->peers[i].a.port; T("6:"); B(c, 6);
    }
    T("ee1:t4:"); B(tx, 4); T("1:y1:re"); post(me->addr, p->from, out, k);
}

/* Returns the seconds until the Vita's hello reaches the Mac, -1 if it never does in two minutes. */
static double run(int lost, int vita_symmetric, int host_symmetric, uint16_t forwarded, const uint8_t *vita_key, const uint8_t *host_key) {
    memset(queue_, 0, sizeof queue_); memset(nodes, 0, sizeof nodes); memset(routers, 0, sizeof routers);
    loss = lost; hellos_in = place_count = dht_packets = knocks = 0; now = 1000000;
    for (int i = 0; i < NODES; i++) { for (int j = 0; j < 20; j++) nodes[i].id[j] = (uint8_t)rand(); nodes[i].addr = (dgr_addr){0x05000008u + ((uint32_t)i << 8), 6881}; if (i >= NODES - fakes) nodes[i].addr = (dgr_addr){0x00090909u + ((uint32_t)i << 24), 6881}; }
    for (int s = 0; s < 2; s++) {
        uint8_t seed[20]; for (int j = 0; j < 20; j++) seed[j] = (uint8_t)rand();
        routers[s].ip = s ? 0x02020202 : 0x03030303; routers[s].side = s; routers[s].symmetric = s ? vita_symmetric : host_symmetric;
        dgr_find_callbacks cb = {&routers[s], on_send, on_found};
        dgr_finder_init(&finders[s], s ? vita_key : host_key, s, seed, 0, cb);
    }
    routers[0].forwarded = forwarded; dgr_finder_set_port(&finders[0], forwarded);
    uint64_t start = 0;
    for (int step = 0; step < 3600; step++, now += 50000) {
        for (int i = 0; i < QUEUE; i++) if (queue_[i].used && queue_[i].at <= now) {
            packet p = queue_[i]; queue_[i].used = 0;
            for (int n = 0; n < NODES; n++) if (eq(nodes[n].addr, p.to)) node_answers(&nodes[n], &p);
            for (int s = 0; s < 2; s++) if (p.to.ip == routers[s].ip && enters(&routers[s], p.from, p.to.port)) {
                if (dgr_finder_packet(&finders[s], p.from, p.d, p.n, now)) continue;
                if (!s && !memcmp(p.d, "HELLO", 5)) return (double)(now - start) / 1e6;
            }
        }
        for (int s = 0; s < 2; s++) {
            if (s && step < 1200) continue; /* the Vita is switched on a minute after the Mac */
            if (s && !start) start = now;
            if (dgr_finder_needs_bootstrap(&finders[s])) dgr_finder_bootstrap(&finders[s], nodes[s].addr);
            dgr_finder_tick(&finders[s], now, 1);
        }
        if (step % 5 == 0) for (int i = 0; i < place_count; i++) leave(&routers[1], places[i], (const uint8_t *)"HELLO", 5);
        /* What the client does with its extra sockets. */
        if (step % 20 == 0 && dgr_finder_symmetric(&finders[1])) for (int i = 0; i < place_count; i++) for (int k = 1; k <= 48; k++) leave_from(&routers[1], k, places[i], (const uint8_t *)"HELLO", 5);
    }
    return -1;
}

int main(void) {
    uint8_t rnd[15], key[32], other[32]; char code[17], again[17], text[32];
    srand(7);
    for (int i = 0; i < 15; i++) rnd[i] = (uint8_t)(i * 37 + 5);
    dgr_code_make(rnd, code);
    snprintf(text, sizeof text, " %.4s-%.4s %.4s-%.4s\n", code, code + 4, code + 8, code + 12);
    for (char *p = text; *p; p++) if (*p >= 'A' && *p <= 'Z') *p += 32;
    check(!dgr_code_parse(text, again) && !strcmp(code, again), "code read back with dashes, spaces and lower case");
    int caught = 0, total = 0;
    for (int i = 0; i < 16; i++) for (int k = 1; k < 32; k++, total++) {
        char bad[17]; strcpy(bad, code); bad[i] = dgr_code_alphabet[(strchr(dgr_code_alphabet, bad[i]) - dgr_code_alphabet + k) & 31];
        caught += dgr_code_parse(bad, again) != 0;
    }
    printf("     wrong symbols caught: %d of %d\n", caught, total);
    check(caught > total * 9 / 10, "a mistyped symbol is noticed");
    check(dgr_code_parse("ABC", again) && dgr_code_parse("", again) && dgr_code_parse("!!!!!!!!!!!!!!!!", again), "incomplete or strange codes refused");
    dgr_code_key(code, key); rnd[3] ^= 1; dgr_code_make(rnd, again); dgr_code_key(again, other);
    check(memcmp(key, other, 32) != 0, "different codes give different keys");

    double worst = 0; int bad = 0;
    for (int i = 0; i < 40; i++) { double t = run(0, 0, 0, 0, key, key); if (t < 0) bad++; else if (t > worst) worst = t; }
    printf("     40 connections, slowest %.1f s\n", worst); check(!bad && worst < 15, "found through two ordinary routers");
    worst = 0; bad = 0;
    for (int i = 0; i < 40; i++) { double t = run(15, 0, 0, 0, key, key); if (t < 0) bad++; else if (t > worst) worst = t; }
    printf("     40 connections, slowest %.1f s\n", worst); check(!bad && worst < 40, "found with 15% of the packets lost");
    worst = 0; bad = 0; fakes = FAKES;
    for (int i = 0; i < 40; i++) { double t = run(5, 0, 0, 0, key, key); if (t < 0) bad++; else if (t > worst) worst = t; }
    printf("     40 connections, slowest %.1f s\n", worst); check(!bad && worst < 30 && finders[0].confirmed >= 2, "found with many fake nodes in the way"); fakes = 0;
    worst = 0; bad = 0;
    for (int i = 0; i < 20; i++) { double t = run(0, 1, 0, 0, key, key); if (t < 0) bad++; else if (t > worst) worst = t; }
    printf("     20 connections, %d failed, slowest %.1f s\n", bad, worst); check(bad <= 1, "mobile network with changing ports, router port closed: found by guessing");
    check(run(0, 1, 0, 47620, key, key) >= 0, "the same with the router port open: found");
    check(run(0, 0, 1, 0, key, key) < 0 && dgr_finder_symmetric(&finders[0]) && !dgr_finder_symmetric(&finders[1]), "a home router with changing ports is recognised");
    check(run(0, 0, 0, 0, key, other) < 0 && !place_count && !knocks, "another code finds nothing");
    run(0, 0, 0, 0, key, other); printf("     packets in three minutes, both sides: %d\n", dht_packets);

    /* Garbage must never be read outside the packet (address sanitizer) nor crash. */
    static const char *seeds[] = {"d1:rd2:id20:aaaaaaaaaaaaaaaaaaaa5:nodes26:bbbbbbbbbbbbbbbbbbbbccccdd5:token4:tttt6:valuesl6:aaaabbee1:t4:d\1xx1:y1:re",
                                  "d1:rd2:id99999:a", "dddddddddddddddddddd", "d1:t4:d\1", "d-1:x", "d1:yi5e1:t4:aaaae", "d", "d1:rle1:t4:d\1aa1:y1:re"};
    for (int i = 0; i < 200000; i++) {
        const char *s = seeds[i % 8]; size_t n = strlen(s); uint8_t *p = malloc(n);
        memcpy(p, s, n);
        for (int k = rand() % 4; k > 0; k--) p[rand() % (int)n] = (uint8_t)rand();
        if (n > 1) n -= (size_t)(rand() % 3 == 0 ? rand() % (int)n : 0);
        uint8_t *exact = malloc(n ? n : 1); memcpy(exact, p, n);
        if (finders[0].theirs.count) { dgr_find_node *t = &finders[0].theirs.nodes[0]; t->state = 1; t->tx = 0x7878; dgr_finder_packet(&finders[0], t->addr, exact, n, now); }
        free(p); free(exact);
    }
    check(1, "200000 damaged packets survived");
    puts(failed ? "FAILED" : "all finder tests passed");
    return failed != 0;
}
