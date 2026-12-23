#include "server.h"
#include <memory>
#include <sstream>
extern "C" {
#include "crypto.h"
}
#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif
enum { T_HELLO = 1, T_ACK = 2, T_PING = 3, T_INPUT = 4, T_KEYFRAME = 5, T_BYE = 6, T_VIDEO = 16, T_AUDIO = 17, T_STATUS = 18, T_PONG = 19, T_TROPHIES = 20 };
enum { HEADER = 16, SALT = 16, TAG = 16, FRAGMENT = 1150 };
static const uint64_t TIMEOUT = 3000000;

static void put(uint8_t *p, uint64_t v, int n) { for (int i = 0; i < n; i++) p[i] = (uint8_t)(v >> (8 * (n - 1 - i))); }
static uint64_t get(const uint8_t *p, int n) { uint64_t v = 0; for (int i = 0; i < n; i++) v = v << 8 | p[i]; return v; }
static void header(uint8_t *p, uint8_t type, uint32_t session, uint64_t seq) { p[0] = 'D'; p[1] = 'G'; p[2] = 1; p[3] = type; put(p + 4, session, 4); put(p + 8, seq, 8); }
static void nonce_of(const uint8_t *head, uint8_t n[12]) { memset(n, 0, 4); memcpy(n + 4, head + 8, 8); }

std::string Server::start(const uint8_t key[32], const std::string &bind_to, uint16_t port, const std::string &first) {
    stop();
    memcpy(psk, key, 32);
    sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock == INVALID_SOCKET) return "Windows non ha aperto la rete.";
    int size = 2 << 20; setsockopt(sock, SOL_SOCKET, SO_SNDBUF, (char *)&size, 4); setsockopt(sock, SOL_SOCKET, SO_RCVBUF, (char *)&size, 4);
    BOOL yes = TRUE; setsockopt(sock, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (char *)&yes, sizeof yes);
    /* Without this, one "port unreachable" from a Vita that went away makes the next recvfrom fail. */
    BOOL no = FALSE; DWORD got; WSAIoctl(sock, SIO_UDP_CONNRESET, &no, sizeof no, NULL, 0, &got, NULL, NULL);
    sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_port = htons(port);
    if (inet_pton(AF_INET, bind_to.c_str(), &a.sin_addr) != 1) { stop(); return "Indirizzo non valido in config.ini."; }
    if (::bind(sock, (sockaddr *)&a, sizeof a)) {
        int e = WSAGetLastError(); stop(); logf("bind error %d", e);
        return e == WSAEADDRINUSE || e == WSAEACCES ? "La porta è già occupata: forse DGR Stream è già aperto. Chiudilo e premi Riprova." : "Windows non ha aperto la porta di rete.";
    }
    std::istringstream in(first.empty() ? dgr_default_routers : first); routers.clear(); for (std::string r; in >> r;) routers.push_back(r);
    public_routers = first.empty(); announced = warned = false; knocked.clear(); resolver = std::make_shared<Resolver>(); resolved_at = 0;
    active = false; pending.clear(); status = 0;
    uint8_t seed[20]; random_bytes(seed, 20);
    dgr_find_callbacks cb = {this,
        [](void *u, dgr_addr to, const uint8_t *d, size_t n) { sockaddr_in s = {}; s.sin_family = AF_INET; s.sin_port = htons(to.port); s.sin_addr.s_addr = to.ip; ((Server *)u)->send_to(d, n, s); },
        [](void *u, dgr_addr p) { ((Server *)u)->knock(p); }};
    dgr_finder_init(&finder, psk, DGR_ROLE_HOST, seed, public_routers ? 0 : 1, cb);
    running = true; thread = std::thread(&Server::run, this);
    return "";
}
void Server::stop() {
    running = false;
    if (thread.joinable()) thread.join();
    std::lock_guard<std::recursive_mutex> g(lock);
    if (sock != INVALID_SOCKET) closesocket(sock);
    sock = INVALID_SOCKET; active = false; pending.clear();
}
bool Server::connected() { std::lock_guard<std::recursive_mutex> g(lock); return active; }
void Server::send_to(const void *d, size_t n, const sockaddr_in &to) { sendto(sock, (const char *)d, (int)n, 0, (const sockaddr *)&to, sizeof to); }

void Server::run() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    uint8_t buf[2048]; uint64_t tick = 0;
    while (running) {
        fd_set r; FD_ZERO(&r); FD_SET(sock, &r); timeval wait = {0, 50000};
        if (select(0, &r, NULL, NULL, &wait) > 0) {
            sockaddr_in a; int len = sizeof a; int n = recvfrom(sock, (char *)buf, sizeof buf, 0, (sockaddr *)&a, &len);
            if (n > 0) packet(buf, (size_t)n, a);
        }
        uint64_t now = now_us();
        if (now - tick < 250000) continue;
        tick = now; bool lost = false;
        { std::lock_guard<std::recursive_mutex> g(lock); find_tick(now); if (active && now - session.last > TIMEOUT) { active = false; lost = true; } }
        if (lost && on_disconnect) on_disconnect(false);
    }
}

bool Server::open(const uint8_t *d, size_t n, size_t clear, const uint8_t key[32], Bytes &out) {
    if (n < clear + TAG) return false;
    uint8_t nonce[12]; nonce_of(d, nonce); size_t len = n - clear - TAG; out.resize(len + 1);
    if (dgr_aead_open(key, nonce, d, clear, d + clear, len, d + n - TAG, out.data())) return false;
    out.resize(len); return true;
}
bool Server::fresh(Session &s, uint64_t q) {
    if (q > s.highest) { uint64_t k = q - s.highest; s.seen = k >= 64 ? 1 : s.seen << k | 1; s.highest = q; return true; }
    uint64_t age = s.highest - q; if (age >= 64 || s.seen >> age & 1) return false;
    s.seen |= 1ull << age; return true;
}
void Server::packet(const uint8_t *d, size_t n, const sockaddr_in &from) {
    std::unique_lock<std::recursive_mutex> g(lock);
    if (dgr_finder_packet(&finder, dgr_addr{from.sin_addr.s_addr, ntohs(from.sin_port)}, d, n, now_us()) == 1) return;
    if (n < HEADER || d[0] != 'D' || d[1] != 'G' || d[2] != 1) return;
    uint8_t type = d[3]; uint32_t id = (uint32_t)get(d + 4, 4); uint64_t seq = get(d + 8, 8); Bytes body;
    if (type == T_HELLO) return hello(d, n, from);
    if (active && session.id == id && open(d, n, HEADER, session.c2s, body)) {
        if (!fresh(session, seq)) return;
        session.peer = from; session.last = now_us(); g.unlock();
        return dispatch(type, seq, body);
    }
    /* A session starts only when the Vita proves it has the key, so a repeated hello does nothing. */
    for (size_t i = 0; i < pending.size(); i++) if (pending[i].id == id && open(d, n, HEADER, pending[i].c2s, body)) {
        bool replacing = active;
        session = pending[i]; fresh(session, seq); session.peer = from; session.last = now_us(); last_input = 0;
        pending.clear(); active = true; g.unlock();
        if (replacing && on_input) on_input(Pad());
        if (on_connect) on_connect();
        { std::lock_guard<std::recursive_mutex> h(lock); if (status) transmit_status(); }
        return dispatch(type, seq, body);
    }
}
void Server::hello(const uint8_t *d, size_t n, const sockaddr_in &from) {
    uint8_t key[32]; Bytes body;
    if (n < HEADER + SALT + TAG) return;
    dgr_hkdf32(psk, d + HEADER, SALT, "dgr hello", key);
    if (!open(d, n, HEADER + SALT, key, body)) return;
    if (active && !memcmp(session.salt, d + HEADER, SALT)) return;
    for (auto &p : pending) if (!memcmp(p.salt, d + HEADER, SALT)) return send_to(p.ack.data(), p.ack.size(), from);
    Session s; memcpy(s.salt, d + HEADER, SALT); s.peer = from;
    do random_bytes(&s.id, 4); while (!s.id);
    uint8_t salts[32]; memcpy(salts, s.salt, SALT); random_bytes(salts + SALT, SALT);
    dgr_hkdf32(psk, salts, 32, "dgr c2s", s.c2s); dgr_hkdf32(psk, salts, 32, "dgr s2c", s.s2c); dgr_hkdf32(psk, salts, 32, "dgr ack", key);
    s.ack.resize(HEADER + SALT + 1 + TAG); uint8_t *a = s.ack.data(), nonce[12], version = 1;
    header(a, T_ACK, s.id, 0); memcpy(a + HEADER, salts + SALT, SALT); nonce_of(a, nonce);
    dgr_aead_seal(key, nonce, a, HEADER + SALT, &version, 1, a + HEADER + SALT, a + HEADER + SALT + 1);
    if (pending.size() >= 8) pending.pop_front();
    pending.push_back(s); send_to(a, s.ack.size(), from);
}
void Server::dispatch(uint8_t type, uint64_t seq, const Bytes &b) {
    switch (type) {
    case T_PING: transmit(T_PONG, b.data(), b.size()); break;
    case T_INPUT: {
        /* Snapshots can arrive out of order: only the newest one counts. */
        if (b.size() != 8 || seq < last_input) break;
        last_input = seq; Pad p; p.buttons = (uint32_t)get(b.data(), 4); p.lx = (int8_t)b[4]; p.ly = (int8_t)b[5]; p.rx = (int8_t)b[6]; p.ry = (int8_t)b[7];
        if (on_input) on_input(p);
        break; }
    case T_KEYFRAME: if (on_keyframe) on_keyframe(); break;
    case T_BYE: { std::lock_guard<std::recursive_mutex> g(lock); active = false; } if (on_disconnect) on_disconnect(true); break;
    }
}
void Server::transmit(uint8_t type, const uint8_t *body, size_t n) {
    std::lock_guard<std::recursive_mutex> g(lock);
    uint8_t p[HEADER + 1400 + TAG], nonce[12];
    if (!active || n > 1400) return;
    header(p, type, session.id, ++session.seq); nonce_of(p, nonce);
    dgr_aead_seal(session.s2c, nonce, p, HEADER, body, n, p + HEADER, p + HEADER + n);
    send_to(p, HEADER + n + TAG, session.peer);
}
void Server::send_video(const uint8_t *d, size_t n, bool key, uint64_t captured) {
    std::lock_guard<std::recursive_mutex> g(lock);
    if (!active || !n) return;
    size_t count = (n + FRAGMENT - 1) / FRAGMENT; if (count > 2048) return;
    frame++;
    for (size_t i = 0; i < count; i++) {
        uint8_t f[20 + FRAGMENT] = {}; size_t part = std::min((size_t)FRAGMENT, n - i * FRAGMENT);
        put(f, frame, 4); put(f + 4, i, 2); put(f + 6, count, 2); f[8] = key; put(f + 12, captured, 8);
        memcpy(f + 20, d + i * FRAGMENT, part); transmit(T_VIDEO, f, 20 + part);
    }
}
void Server::send_audio(const uint8_t *d, size_t n) { transmit(T_AUDIO, d, n); }
void Server::send_trophies(uint64_t m) { uint8_t b[8]; put(b, m, 8); transmit(T_TROPHIES, b, 8); }
void Server::send_status(int c, const std::string &t) { std::lock_guard<std::recursive_mutex> g(lock); status = c; status_text = t.substr(0, 512); transmit_status(); }
void Server::transmit_status() { Bytes b(1, (uint8_t)status); b.insert(b.end(), status_text.begin(), status_text.end()); transmit(T_STATUS, b.data(), b.size()); }
void Server::set_router_port(uint16_t p) { std::lock_guard<std::recursive_mutex> g(lock); if (running) dgr_finder_set_port(&finder, p); }

/* An empty packet towards the address where the Vita says it is, so that our router lets its packets in. */
void Server::knock(dgr_addr p) {
    uint64_t now = now_us(), name = (uint64_t)p.ip << 16 | p.port;
    for (auto i = knocked.begin(); i != knocked.end();) if (now - i->second > 60000000) i = knocked.erase(i); else ++i;
    /* Anybody can write addresses in the DHT: a few small packets at most, never a flood. */
    auto k = knocked.find(name); if (k != knocked.end() ? now - k->second < 3000000 : knocked.size() >= 16) return;
    knocked[name] = now; uint8_t e[16] = {'D', 'G', 1}; sockaddr_in s = {}; s.sin_family = AF_INET; s.sin_port = htons(p.port); s.sin_addr.s_addr = p.ip;
    send_to(e, 16, s);
}
void Server::find_tick(uint64_t now) {
    {
        std::lock_guard<std::mutex> r(resolver->lock);
        if (resolver->done) {
            resolver->done = resolver->busy = false;
            if (resolver->found.empty()) { logf("internet: no connection, trying again"); if (on_reach) on_reach(REACH_OFFLINE); }
            for (auto &a : resolver->found) dgr_finder_bootstrap(&finder, a);
            resolver->found.clear();
        }
        if (dgr_finder_needs_bootstrap(&finder) == 1 && !resolver->busy && (!resolved_at || now - resolved_at > 10000000)) {
            resolver->busy = true; resolved_at = now;
            /* Names can take seconds: never on this thread, and it may outlive the server. */
            std::thread([r = resolver, names = routers] {
                std::vector<dgr_addr> out;
                for (auto &n : names) {
                    size_t c = n.rfind(':'); if (c == std::string::npos) continue;
                    addrinfo want = {}, *a = NULL; want.ai_family = AF_INET; want.ai_socktype = SOCK_DGRAM;
                    if (getaddrinfo(n.substr(0, c).c_str(), NULL, &want, &a) || !a) continue;
                    out.push_back(dgr_addr{((sockaddr_in *)a->ai_addr)->sin_addr.s_addr, (uint16_t)atoi(n.c_str() + c + 1)}); freeaddrinfo(a);
                }
                std::lock_guard<std::mutex> g(r->lock); r->found = out; r->done = true;
            }).detach();
        }
    }
    dgr_finder_tick(&finder, now, !active);
    if (!announced && finder.announced >= 3) { announced = true; logf("internet: ready, the paired Vita can find this PC"); if (on_reach) on_reach(warned ? REACH_NEEDS_PORT : REACH_READY); }
    if (!warned && dgr_finder_symmetric(&finder) == 1) { warned = true; logf("internet: this router changes port for every destination"); if (on_reach) on_reach(REACH_NEEDS_PORT); }
}
