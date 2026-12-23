#pragma once
#include "common.h"
#include <atomic>
#include <deque>
#include <memory>
#include <thread>
extern "C" {
#include "finder.h"
}
enum Reach { REACH_SEARCHING, REACH_READY, REACH_NEEDS_PORT, REACH_OFFLINE };

/* One authenticated Vita at a time: the same behaviour as StreamServer on the Mac. The callbacks run on the network thread. */
class Server {
public:
    std::function<void()> on_connect, on_keyframe;
    std::function<void(bool goodbye)> on_disconnect;
    std::function<void(const Pad &)> on_input;
    std::function<void(Reach)> on_reach;

    /* Empty if everything is fine, otherwise the reason in Italian. */
    std::string start(const uint8_t psk[32], const std::string &bind, uint16_t port, const std::string &routers);
    void stop();
    bool connected();
    void send_video(const uint8_t *data, size_t n, bool key, uint64_t captured);
    void send_audio(const uint8_t *data, size_t n);
    void send_status(int code, const std::string &text);
    void send_trophies(uint64_t mask);
    void set_router_port(uint16_t port);
    ~Server() { stop(); }
private:
    struct Session { uint32_t id; uint8_t c2s[32], s2c[32], salt[16]; Bytes ack; sockaddr_in peer; uint64_t highest = 0, seen = 0, seq = 0, last = 0; };
    void run();
    void packet(const uint8_t *d, size_t n, const sockaddr_in &from);
    void hello(const uint8_t *d, size_t n, const sockaddr_in &from);
    void dispatch(uint8_t type, uint64_t seq, const Bytes &body);
    void transmit(uint8_t type, const uint8_t *body, size_t n);
    void send_to(const void *d, size_t n, const sockaddr_in &to);
    void transmit_status();
    void find_tick(uint64_t now);
    void knock(dgr_addr peer);
    static bool open(const uint8_t *d, size_t n, size_t clear, const uint8_t key[32], Bytes &out);
    static bool fresh(Session &s, uint64_t seq);

    SOCKET sock = INVALID_SOCKET;
    uint8_t psk[32];
    std::recursive_mutex lock;
    std::thread thread;
    std::atomic<bool> running{false};
    bool active = false;
    Session session;
    std::deque<Session> pending;
    uint32_t frame = 0;
    uint64_t last_input = 0;
    int status = 0;
    std::string status_text;
    dgr_finder finder;
    bool public_routers = true, announced = false, warned = false;
    std::vector<std::string> routers;
    std::map<uint64_t, uint64_t> knocked;
    struct Resolver { std::mutex lock; std::vector<dgr_addr> found; bool busy = false, done = false; };
    std::shared_ptr<Resolver> resolver;
    uint64_t resolved_at = 0;
};
