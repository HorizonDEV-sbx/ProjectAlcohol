#include "finder.h"
#include "crypto.h"
#include <stdio.h>
#include <string.h>

const char *const dgr_default_routers = "dht.transmissionbt.com:6881 router.bittorrent.com:6881 dht.libtorrent.org:25401 router.utorrent.com:6881";

enum { NEW, ASKED, ALIVE };
#define PARALLEL 8
/* The network has some ten million nodes: a real one shares about 25 bits with the identifier. Fake nodes copy it to stand in the
   way, forget what they are told and answer with invented addresses. */
#define TOO_CLOSE 40
#define REPLY_US 1500000
#define ANNOUNCE_US 600000000ULL /* nodes forget after about 30 minutes */
#define RETRY_US 5000000ULL
#define LOOK_US 5000000ULL

/* ---------- bencode, only what is needed ---------- */
/* Returns the end of the value at p, or NULL if it is malformed. */
static const uint8_t *skip(const uint8_t *p, const uint8_t *end, int depth) {
    if (p >= end || depth > 8) return NULL;
    if (*p == 'i') { while (p < end && *p != 'e') p++; return p < end ? p + 1 : NULL; }
    if (*p == 'l' || *p == 'd') {
        for (p++; p < end && *p != 'e';) if (!(p = skip(p, end, depth + 1))) return NULL;
        return p < end ? p + 1 : NULL;
    }
    size_t n = 0; int digits = 0;
    while (p < end && *p >= '0' && *p <= '9' && digits < 5) { n = n * 10 + (*p++ - '0'); digits++; }
    if (!digits || p >= end || *p != ':') return NULL;
    p++;
    return n <= (size_t)(end - p) ? p + n : NULL;
}
/* The bytes of the string at p. */
static const uint8_t *string(const uint8_t *p, const uint8_t *end, size_t *len) {
    const uint8_t *stop = p && p < end && *p >= '0' && *p <= '9' ? skip(p, end, 0) : NULL;
    if (!stop) return NULL;
    while (*p != ':') p++;
    p++; *len = (size_t)(stop - p);
    return p;
}
/* The value of a key in the dictionary at p. */
static const uint8_t *get(const uint8_t *p, const uint8_t *end, const char *key) {
    if (!p || p >= end || *p != 'd') return NULL;
    for (p++; p < end && *p != 'e';) {
        size_t n; const uint8_t *k = string(p, end, &n), *value;
        if (!k) return NULL;
        value = k + n;
        if (n == strlen(key) && !memcmp(k, key, n)) return value < end ? value : NULL;
        if (!(p = skip(value, end, 0))) return NULL;
    }
    return NULL;
}

/* ---------- nodes ---------- */
static int same(dgr_addr a, dgr_addr b) { return a.ip == b.ip && a.port == b.port; }
static dgr_addr read_addr(const uint8_t *p) { dgr_addr a; memcpy(&a.ip, p, 4); a.port = (uint16_t)(p[4] << 8 | p[5]); return a; }
static int usable(const dgr_finder *f, dgr_addr a) {
    uint8_t b[4]; memcpy(b, &a.ip, 4);
    if (!a.port || !b[0] || b[0] >= 224) return 0;
    if (f->allow_local) return 1;
    return !(b[0] == 127 || b[0] == 10 || (b[0] == 192 && b[1] == 168) || (b[0] == 172 && (b[1] & 0xf0) == 16)
             || (b[0] == 169 && b[1] == 254) || (b[0] == 100 && (b[1] & 0xc0) == 64));
}
static int closer(const uint8_t *topic, const uint8_t *a, const uint8_t *b) {
    for (int i = 0; i < 20; i++) { int x = a[i] ^ topic[i], y = b[i] ^ topic[i]; if (x != y) return x < y; }
    return 0;
}
static int fake(const dgr_search *s, const uint8_t *id) {
    int bits = 0;
    while (bits < 160 && !((id[bits / 8] ^ s->topic[bits / 8]) >> (7 - bits % 8) & 1)) bits++;
    return bits >= TOO_CLOSE;
}
/* One node for each network of 256 addresses: whoever makes fake nodes has many in the same place. */
static int neighbours(const dgr_finder *f, dgr_addr a, dgr_addr b) { return f->allow_local ? same(a, b) : !memcmp(&a.ip, &b.ip, 3); }
static void sort(dgr_search *s) {
    for (int i = 1; i < s->count; i++)
        for (int j = i; j > 0 && closer(s->topic, s->nodes[j].id, s->nodes[j - 1].id); j--) {
            dgr_find_node t = s->nodes[j]; s->nodes[j] = s->nodes[j - 1]; s->nodes[j - 1] = t;
        }
}
static void drop(dgr_search *s, int i) { memmove(&s->nodes[i], &s->nodes[i + 1], (size_t)(--s->count - i) * sizeof s->nodes[0]); }
static void add(const dgr_finder *f, dgr_search *s, const uint8_t *id, dgr_addr a) {
    if (!usable(f, a) || !memcmp(id, f->id, 20) || fake(s, id)) return;
    for (int i = 0; i < s->count; i++) if (neighbours(f, s->nodes[i].addr, a) || !memcmp(s->nodes[i].id, id, 20)) return;
    if (s->count == DGR_FIND_NODES) {
        if (!closer(s->topic, id, s->nodes[s->count - 1].id)) return;
        s->count--;
    }
    dgr_find_node *n = &s->nodes[s->count++];
    memset(n, 0, sizeof *n); memcpy(n->id, id, 20); n->addr = a;
    sort(s);
}

/* ---------- messages ---------- */
static size_t put(uint8_t *p, size_t at, const void *d, size_t n) { memcpy(p + at, d, n); return at + n; }
static size_t text(uint8_t *p, size_t at, const char *s) { return put(p, at, s, strlen(s)); }

static void ask(dgr_finder *f, dgr_search *s, dgr_find_node *n, uint64_t now) {
    uint8_t p[160]; size_t k = 0;
    uint8_t tx[4] = {'d', s == &f->mine, (uint8_t)(++f->tx >> 8), (uint8_t)f->tx};
    k = text(p, k, "d1:ad2:id20:"); k = put(p, k, f->id, 20);
    k = text(p, k, "9:info_hash20:"); k = put(p, k, s->topic, 20);
    k = text(p, k, "e1:q9:get_peers2:roi1e1:t4:"); k = put(p, k, tx, 4); k = text(p, k, "1:y1:qe");
    n->state = ASKED; n->tries++; n->tx = f->tx; n->asked = now;
    f->cb.send(f->cb.user, n->addr, p, k);
}
static void announce(dgr_finder *f, const dgr_find_node *n) {
    uint8_t p[300]; size_t k = 0; char b[64];
    uint8_t tx[4] = {'a', 0, (uint8_t)(++f->tx >> 8), (uint8_t)f->tx};
    k = text(p, k, "d1:ad2:id20:"); k = put(p, k, f->id, 20);
    snprintf(b, sizeof b, "12:implied_porti%de9:info_hash20:", !f->mapped_port); k = text(p, k, b);
    k = put(p, k, f->mine.topic, 20);
    snprintf(b, sizeof b, "4:porti%de5:token%d:", f->mapped_port ? f->mapped_port : 1, n->token_len); k = text(p, k, b);
    k = put(p, k, n->token, n->token_len);
    k = text(p, k, "e1:q13:announce_peer2:roi1e1:t4:"); k = put(p, k, tx, 4); k = text(p, k, "1:y1:qe");
    f->cb.send(f->cb.user, n->addr, p, k);
}

static void step(dgr_finder *f, dgr_search *s, uint64_t now) {
    if (s->done) {
        if (now < s->next) return;
        s->done = 0; /* ask the closest ones again: newcomers appear in their answers */
        for (int i = 0; i < s->count && i < DGR_FIND_CLOSE; i++) { s->nodes[i].state = NEW; s->nodes[i].tries = 0; }
    }
    int flying = 0, good = 0;
    for (int i = 0; i < s->count; i++) {
        dgr_find_node *n = &s->nodes[i];
        if (n->state != ASKED) continue;
        if (now - n->asked < REPLY_US) flying++;
        else if (n->tries < 2) n->state = NEW;
        else drop(s, i--);
    }
    for (int i = 0; i < s->count && good < DGR_FIND_CLOSE; i++) {
        dgr_find_node *n = &s->nodes[i];
        if (n->state == ALIVE) good++;
        else if (n->state == NEW && flying < PARALLEL) { ask(f, s, n, now); flying++; }
        else if (n->state == NEW) return;
    }
    if (flying || !s->count) return;
    s->done = 1;
    s->next = now + LOOK_US;
    if (s != &f->mine) return;
    int sent = 0;
    for (int i = 0; i < s->count && i < DGR_FIND_CLOSE; i++) if (s->nodes[i].token_len) { announce(f, &s->nodes[i]); sent++; }
    /* The next round also tells whether the announcement can be read back. */
    s->next = now + (sent >= 3 && f->confirmed >= 3 ? ANNOUNCE_US : RETRY_US);
}

/* ---------- a Vita whose port changes with the destination ---------- */
#define GUESS_US 45000000ULL
#define GUESS_RATE 120 /* small packets a second */
static void seen_far(dgr_finder *f, dgr_addr a, uint64_t now) {
    int i = 0;
    while (i < DGR_FIND_SEEN && f->distant[i].ip != a.ip) i++;
    if (i == DGR_FIND_SEEN) { i = f->far_next++ % DGR_FIND_SEEN; memset(&f->distant[i], 0, sizeof f->distant[i]); f->distant[i].ip = a.ip; }
    for (int k = 0; k < f->distant[i].count; k++) if (f->distant[i].ports[k] == a.port) return;
    if (f->distant[i].count < 3) f->distant[i].ports[f->distant[i].count++] = a.port;
    if (f->distant[i].count < 3 || (f->guess_start && now - f->guess_start < GUESS_US)) return;
    f->guess_ip = a.ip; f->guess_near = a.port; f->guess_sent = 0; f->guess_start = now;
    f->distant[i].count = 0;
}
static void guess(dgr_finder *f, uint64_t now) {
    if (!f->guess_start || now - f->guess_start >= GUESS_US) return;
    static const uint8_t knock[16] = {'D', 'G', 1, 0};
    uint32_t due = (uint32_t)((now - f->guess_start) * GUESS_RATE / 1000000);
    for (int burst = 60; f->guess_sent < due && burst--; f->guess_sent++) {
        /* Half around the port just seen, because many networks give each customer a block of ports, half anywhere. */
        int step = (int)(f->guess_sent / 4 + 1), port = f->guess_near + (f->guess_sent & 2 ? -step : step);
        f->random = f->random * 1664525u + 1013904223u;
        if (f->guess_sent & 1 || port < 1024 || port > 65535) port = 1024 + (int)((f->random >> 8) % 64512);
        dgr_addr to = {f->guess_ip, (uint16_t)port};
        f->cb.send(f->cb.user, to, knock, sizeof knock);
    }
}

/* ---------- interface ---------- */
void dgr_finder_init(dgr_finder *f, const uint8_t key[32], int role, const uint8_t seed[20], int allow_local, dgr_find_callbacks cb) {
    uint8_t h[32], v[32], none[1] = {0};
    memset(f, 0, sizeof *f);
    f->cb = cb; f->allow_local = allow_local; f->role = role; memcpy(&f->random, seed + 4, 4); memcpy(f->id, seed, 20); f->tx = (uint16_t)(seed[0] << 8 | seed[1]);
    dgr_hkdf32(key, none, 1, "dgr find host", h); dgr_hkdf32(key, none, 1, "dgr find vita", v);
    memcpy(f->mine.topic, role == DGR_ROLE_HOST ? h : v, 20);
    memcpy(f->theirs.topic, role == DGR_ROLE_HOST ? v : h, 20);
}
void dgr_finder_bootstrap(dgr_finder *f, dgr_addr a) {
    dgr_search *both[2] = {&f->mine, &f->theirs};
    for (int k = 0; k < 2; k++) { /* its identifier is unknown: a far one, different for each, until it answers */
        uint8_t id[20];
        for (int i = 0; i < 20; i++) id[i] = (uint8_t)~both[k]->topic[i];
        memcpy(id + 14, &a.ip, 4); memcpy(id + 18, &a.port, 2);
        add(f, both[k], id, a);
    }
}
int dgr_finder_needs_bootstrap(const dgr_finder *f) { return !f->mine.count || !f->theirs.count; }
void dgr_finder_tick(dgr_finder *f, uint64_t now, int look) {
    step(f, &f->mine, now);
    if (look) { step(f, &f->theirs, now); guess(f, now); }
}
uint16_t dgr_finder_external_port(const dgr_finder *f) { return f->external.port; }
void dgr_finder_set_port(dgr_finder *f, uint16_t port) { if (f->mapped_port != port) { f->mapped_port = port; f->mine.next = 0; f->confirmed = 0; } }

static void report(dgr_finder *f, dgr_addr a, uint64_t now) {
    memmove(&f->seen[1], &f->seen[0], sizeof f->seen - sizeof f->seen[0]);
    f->seen[0] = a;
    if (f->seen_count < DGR_FIND_SEEN) f->seen_count++;
    /* Believe a new address only when three nodes in a row agree. */
    if (f->seen_count < 3 || !same(a, f->seen[1]) || !same(a, f->seen[2]) || same(a, f->external)) return;
    if (f->external.port && f->mine.done) f->mine.next = now;
    f->external = a; f->confirmed = 0;
}
int dgr_finder_symmetric(const dgr_finder *f) {
    int different = 0;
    for (int i = 1; i < f->seen_count; i++) different += !same(f->seen[i], f->seen[i - 1]);
    return f->seen_count == DGR_FIND_SEEN && different >= DGR_FIND_SEEN - 2;
}

int dgr_finder_packet(dgr_finder *f, dgr_addr from, const uint8_t *d, size_t len, uint64_t now) {
    if (!len || d[0] != 'd') return 0;
    const uint8_t *end = d + len; size_t n;
    if (!skip(d, end, 0)) return 1;
    const uint8_t *t = string(get(d, end, "t"), end, &n);
    if (!t || n != 4) return 1;
    const uint8_t *y = string(get(d, end, "y"), end, &n);
    if (!y || n != 1 || *y != 'r') return 1; /* questions and errors: we are not a full node */
    if (t[0] == 'a') { f->announced++; return 1; }
    dgr_search *s = t[1] ? &f->mine : &f->theirs;
    dgr_find_node *node = NULL;
    for (int i = 0; i < s->count; i++)
        if (s->nodes[i].state == ASKED && same(s->nodes[i].addr, from) && s->nodes[i].tx == (uint16_t)(t[2] << 8 | t[3])) node = &s->nodes[i];
    if (t[0] != 'd' || !node) return 1;
    const uint8_t *r = get(d, end, "r"), *id = string(get(r, end, "id"), end, &n);
    if (!id || n != 20) return 1;
    if (fake(s, id)) { drop(s, (int)(node - s->nodes)); return 1; }
    memcpy(node->id, id, 20); node->state = ALIVE; node->tries = 0;
    const uint8_t *v = string(get(r, end, "token"), end, &n);
    node->token_len = v && n <= sizeof node->token ? (uint8_t)n : 0;
    if (node->token_len) memcpy(node->token, v, n);
    sort(s); /* node is not valid from here on */
    if ((v = string(get(d, end, "ip"), end, &n)) && n == 6) report(f, read_addr(v), now);
    if ((v = string(get(r, end, "nodes"), end, &n))) for (; n >= 26; v += 26, n -= 26) add(f, s, v, read_addr(v + 20));
    v = get(r, end, "values");
    if (v && *v == 'l') {
        int max = 16;
        for (v++; v < end && *v != 'e' && max--;) {
            const uint8_t *a = string(v, end, &n);
            if (!a) break;
            if (n == 6 && usable(f, read_addr(a))) {
                dgr_addr found = read_addr(a);
                if (s == &f->theirs) { if (f->role == DGR_ROLE_HOST) seen_far(f, found, now); f->cb.found(f->cb.user, found); }
                else if (found.ip == f->external.ip && found.port == (f->mapped_port ? f->mapped_port : f->external.port)) { f->confirmed++; break; }
            }
            v = a + n;
        }
    }
    return 1;
}
