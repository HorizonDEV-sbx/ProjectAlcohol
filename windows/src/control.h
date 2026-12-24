#pragma once
#include "common.h"
#include "media.h"
#include "server.h"
#include "steam.h"
#include <condition_variable>
#include <set>

/* Pad snapshots -> key transitions. Same rules as InputMapper on the Mac. */
class Mapper {
public:
    explicit Mapper(const Config &c) : c(c) {}
    std::vector<std::pair<std::string, bool>> update(const Pad &p);
    void mouse(const Pad &p, double seconds, double &dx, double &dy) const;
private:
    Config c; std::set<std::string> held, stick;
};

HWND find_game(const std::wstring &title);
bool start_game(const std::wstring &title);

/* Connection -> find or launch the game -> stream -> close. Everything happens on its own thread. */
class Controller {
public:
    std::function<void(bool connected, int status, const std::string &text)> on_change;
    Controller(const Config &c, Server &s, bool synthetic) : c(c), server(s), synthetic(synthetic), mapper(c) {}
    void start();          /* before Server::start */
    void stop();           /* after Server::stop. The game stays open. */
private:
    struct Event { enum Kind { CONNECT, LOST, BYE, INPUT } kind; Pad pad; };
    enum Phase { IDLE, LOCKED, WAITING, PLAYING, ENDED };
    void run(); void post(Event e); void event(const Event &e); void begin(); void look(); void play(HWND w); void finish(bool close_game);
    void input(const Pad &p); void send(const std::string &key, bool down); void report(int s, const std::string &t); void release();
    void picture(const Picture &p, uint64_t t, bool again);
    Config c; Server &server; bool synthetic; Mapper mapper;
    std::thread thread, trophies; std::atomic<bool> running{false};
    std::mutex lock; std::deque<Event> events;
    Phase phase = IDLE; bool connected = false, launched = false;
    HWND game = NULL; Pad pad; uint64_t deadline = 0, grace = 0, last_front = 0, next_look = 0, last_mouse = 0; double mx = 0, my = 0;
    std::unique_ptr<Source> source; std::unique_ptr<AudioEncoder> audio;
    std::mutex coding; std::unique_ptr<VideoEncoder> video; Picture last; uint64_t last_picture = 0; Bytes packet;
    uint64_t count = 0, busy = 0, count_since = 0;
};

/* Asks the home router (UPnP) for one UDP port, for one hour, renewed while the program runs. */
class RouterPort {
public:
    void start(uint16_t port, std::function<void(uint16_t)> on_open);
    void stop();
    ~RouterPort() { stop(); }
private:
    std::thread thread; std::mutex lock; std::condition_variable wake; bool quit = true;
};
