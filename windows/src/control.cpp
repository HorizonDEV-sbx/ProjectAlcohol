#include "control.h"
#include <algorithm>
#include <cmath>
#include <mmsystem.h>

static const char *const names[] = {"up", "down", "left", "right", "cross", "circle", "square", "triangle", "l", "r", "start", "select"};
std::vector<std::pair<std::string, bool>> Mapper::update(const Pad &p) {
    /* Pressed beyond 64, released below 40. */
    auto axis = [&](int v, const char *neg, const char *pos) { const std::pair<const char *, int> both[] = {{neg, -v}, {pos, v}}; for (auto &a : both) { if (a.second > 64) stick.insert(a.first); else if (a.second < 40) stick.erase(a.first); } };
    axis(p.lx, "left", "right"); axis(p.ly, "up", "down");
    std::set<std::string> want;
    auto add = [&](const std::string &n) { auto i = c.buttons.find(n); if (i != c.buttons.end() && !i->second.empty()) want.insert(i->second); };
    for (auto &s : stick) add(s);
    for (int i = 0; i < 12; i++) if (p.buttons >> i & 1) add(names[i]);
    std::vector<std::pair<std::string, bool>> out;
    for (auto &k : held) if (!want.count(k)) out.push_back({k, false});
    for (auto &k : want) if (!held.count(k)) out.push_back({k, true});
    held = want; return out;
}
void Mapper::mouse(const Pad &p, double s, double &dx, double &dy) const {
    auto v = [](int a) { double x = a / 127.0; return std::fabs(x) < 0.18 ? 0 : x * std::fabs(x); };
    dx = v(p.rx) * c.mouse_speed * s; dy = v(p.ry) * c.mouse_speed * s;
}

/* Positions on the keyboard (scan codes), which games read; 0xE000: extended. */
static WORD scan_of(const std::string &k) {
    static const std::map<std::string, WORD> t = {{"a", 0x1e}, {"b", 0x30}, {"c", 0x2e}, {"d", 0x20}, {"e", 0x12}, {"f", 0x21}, {"g", 0x22}, {"h", 0x23}, {"i", 0x17}, {"j", 0x24}, {"k", 0x25}, {"l", 0x26}, {"m", 0x32},
        {"n", 0x31}, {"o", 0x18}, {"p", 0x19}, {"q", 0x10}, {"r", 0x13}, {"s", 0x1f}, {"t", 0x14}, {"u", 0x16}, {"v", 0x2f}, {"w", 0x11}, {"x", 0x2d}, {"y", 0x15}, {"z", 0x2c}, {"1", 2}, {"2", 3}, {"3", 4}, {"4", 5},
        {"return", 0x1c}, {"tab", 0x0f}, {"space", 0x39}, {"escape", 1}, {"backspace", 0x0e}, {"shift", 0x2a}, {"control", 0x1d}, {"up", 0xe048}, {"down", 0xe050}, {"left", 0xe04b}, {"right", 0xe04d}};
    auto i = t.find(k); return i == t.end() ? 0 : i->second;
}
static void send_mouse(DWORD flags, LONG x = 0, LONG y = 0) { INPUT i = {}; i.type = INPUT_MOUSE; i.mi.dwFlags = flags; i.mi.dx = x; i.mi.dy = y; SendInput(1, &i, sizeof i); }

static std::wstring program_of(HWND w) {
    DWORD pid = 0, n = MAX_PATH; wchar_t b[MAX_PATH] = L""; GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId()) return L"";
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid); if (!h) return L"?";
    if (!QueryFullProcessImageNameW(h, 0, b, &n)) wcscpy(b, L"?");
    CloseHandle(h); const wchar_t *s = wcsrchr(b, L'\\'); return s ? s + 1 : b;
}
HWND find_game(const std::wstring &title) {
    struct Find { std::wstring title; HWND best = NULL; long area = 0; } f; f.title = title;
    EnumWindows([](HWND w, LPARAM p) -> BOOL {
        Find &f = *(Find *)p; wchar_t t[300], k[100] = L""; RECT r;
        if (!IsWindowVisible(w) || !GetWindowTextW(w, t, 300)) return TRUE;
        std::wstring s = t; while (!s.empty() && iswspace(s.back())) s.pop_back(); size_t a = 0; while (a < s.size() && iswspace(s[a])) a++; s.erase(0, a);
        GetClassNameW(w, k, 100);
        /* A browser on the game's page has the name in its title too: only the exact name, or a window of the game's engine. */
        bool exact = !_wcsicmp(s.c_str(), f.title.c_str()), engine = !wcscmp(k, L"UnrealWindow") && s.size() >= f.title.size() && !_wcsnicmp(s.c_str(), f.title.c_str(), f.title.size());
        if (!exact && !engine) return TRUE;
        if (!IsIconic(w)) { if (!GetWindowRect(w, &r) || r.right - r.left < 300 || r.bottom - r.top < 200) return TRUE; } else r = RECT{0, 0, 1, 1};
        std::wstring program = program_of(w); if (program.empty() || !_wcsicmp(program.c_str(), L"Vita3K.exe") || !_wcsicmp(program.c_str(), L"explorer.exe")) return TRUE;
        long size = (r.right - r.left) * (r.bottom - r.top); if (size > f.area) { f.area = size; f.best = w; }
        return TRUE;
    }, (LPARAM)&f);
    return f.best;
}
static void bring_to_front(HWND w) {
    if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
    if (GetForegroundWindow() == w) return;
    /* Windows lets only the program that got the last input change the window in front: an empty mouse movement is enough. */
    send_mouse(MOUSEEVENTF_MOVE); SetForegroundWindow(w);
    if (GetForegroundWindow() != w) { DWORD t = GetWindowThreadProcessId(GetForegroundWindow(), NULL), me = GetCurrentThreadId(); AttachThreadInput(me, t, TRUE); BringWindowToTop(w); SetForegroundWindow(w); AttachThreadInput(me, t, FALSE); }
}
/* The icon near the clock: the game comes to the front, or Steam starts it. */
bool start_game(const std::wstring &title) {
    if (HWND w = find_game(title)) { bring_to_front(w); return true; }
    logf("starting the game from the icon"); return steam_launch();
}
/* With the PC locked there is neither a picture nor a way to press keys. */
static bool locked() { HDESK d = OpenInputDesktop(0, FALSE, DESKTOP_SWITCHDESKTOP); if (d) CloseDesktop(d); return !d && GetLastError() == ERROR_ACCESS_DENIED; }

void Controller::start() {
    running = true;
    server.on_connect = [this] { post({Event::CONNECT, {}}); };
    server.on_disconnect = [this](bool bye) { post({bye ? Event::BYE : Event::LOST, {}}); };
    server.on_input = [this](const Pad &p) { post({Event::INPUT, p}); };
    server.on_keyframe = [this] { std::lock_guard<std::mutex> g(coding); if (video) video->request_key(); };
    thread = std::thread(&Controller::run, this);
    trophies = std::thread([this] {
        std::wstring folder = c.steam_stats; if (folder.empty()) { folder = steam_folder(); if (!folder.empty()) folder += L"\\appcache\\stats"; }
        Achievements a(folder); uint64_t next = 0, m, told = ~0ull;
        /* The whole list every two seconds: a Vita that connects gets the ones already unlocked, then each new one. */
        while (running) { Sleep(50); if (folder.empty() || now_us() < next) continue; next = now_us() + 2000000; if (server.connected() && a.unlocked(m)) { if (m != told) { told = m; logf("achievements: %016llx", (unsigned long long)m); } server.send_trophies(m); } }
    });
}
void Controller::stop() { running = false; if (thread.joinable()) thread.join(); if (trophies.joinable()) trophies.join(); }
void Controller::post(Event e) { std::lock_guard<std::mutex> g(lock); if (events.size() < 1000) events.push_back(e); }
void Controller::report(int s, const std::string &t) { server.send_status(s, t); if (on_change) on_change(connected, s, t); }

void Controller::run() {
    timeBeginPeriod(1); SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    while (running) {
        std::deque<Event> now; { std::lock_guard<std::mutex> g(lock); now.swap(events); }
        for (auto &e : now) event(e);
        uint64_t t = now_us();
        SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | (connected || c.keep_awake ? ES_DISPLAY_REQUIRED : 0));
        if (grace && t > grace) { grace = 0; logf("no reconnection"); finish(true); }
        if ((phase == LOCKED || phase == WAITING) && t > next_look) { next_look = t + 500000; look(); }
        if (phase == PLAYING) {
            double dx, dy; mapper.mouse(pad, std::min((t - last_mouse) / 1e6, 0.05), dx, dy); mx += dx; my += dy; last_mouse = t;
            if (game && ((long)mx || (long)my) && GetForegroundWindow() == game) send_mouse(MOUSEEVENTF_MOVE, (LONG)mx, (LONG)my);
            mx -= (long)mx; my -= (long)my;
            if (game && !IsWindow(game)) { logf("the game was closed"); release(); launched = false; report(ST_FAILED, tag(DGR_T_CLOSED)); finish(false); phase = ENDED; }
            else {
                /* A still screen gives no new pictures, but a Vita that has just connected needs one. */
                std::lock_guard<std::mutex> g(coding); if (last_picture && t > last_picture + 100000) picture(last, t, true);
            }
        }
        Sleep(connected ? 4 : 50);
    }
    release(); finish(false); SetThreadExecutionState(ES_CONTINUOUS); timeEndPeriod(1);
}
void Controller::event(const Event &e) {
    switch (e.kind) {
    case Event::CONNECT:
        logf("Vita connected"); connected = true; grace = 0; if (on_change) on_change(true, phase == PLAYING ? ST_STREAMING : ST_NONE, "");
        if (phase == PLAYING) { std::lock_guard<std::mutex> g(coding); if (video) video->request_key(); } else if (phase == IDLE || phase == ENDED) begin();
        break;
    case Event::LOST: case Event::BYE:
        logf(e.kind == Event::BYE ? "the Vita closed the game" : "Vita lost"); connected = false; release(); if (on_change) on_change(false, ST_NONE, "");
        if (e.kind == Event::BYE) { grace = 0; finish(true); } else grace = now_us() + (uint64_t)c.grace_s * 1000000 + 1;
        break;
    case Event::INPUT: if (connected) input(e.pad); break;
    }
}
void Controller::begin() {
    if (synthetic) return play(NULL);
    phase = LOCKED; deadline = 0; next_look = 0;
    if (locked()) { logf("the PC is locked"); report(ST_WAITING, tag(DGR_T_LOCKED)); }
}
void Controller::look() {
    if (!connected && !launched) { phase = IDLE; return; }
    if (phase == LOCKED) {
        if (locked()) return;
        phase = WAITING;
        if (!find_game(c.title)) {
            if (c.launch && !steam_folder().empty()) {
                report(ST_LAUNCHING, ""); logf("starting the game through Steam");
                if (steam_launch()) { launched = true; deadline = now_us() + (uint64_t)c.launch_timeout_s * 1000000; report(ST_WAITING, ""); }
                else { logf("Steam did not start"); report(ST_LAUNCH_OFF, tag(DGR_T_OPEN_IT)); }
            } else { logf("game window not found, %s", c.launch ? "Steam not found" : "launch is off"); report(ST_LAUNCH_OFF, tag(DGR_T_OPEN_IT)); }
        }
    }
    if (HWND w = find_game(c.title)) return play(w);
    if (deadline && now_us() > deadline) { deadline = 0; launched = false; phase = ENDED; logf("the game did not open"); report(ST_FAILED, tag(DGR_T_TIMEOUT)); }
}
void Controller::play(HWND w) {
    std::unique_ptr<VideoEncoder> v(new VideoEncoder(c.width, c.height, c.fps, c.bitrate_kbps));
    if (!v->ok()) { phase = ENDED; return report(ST_FAILED, tag(DGR_T_NO_ENCODER)); }
    { std::lock_guard<std::mutex> g(coding); video = std::move(v); last_picture = 0; count = busy = 0; count_since = now_us(); }
    audio.reset(new AudioEncoder); audio->on_packet = [this](const uint8_t *d, size_t n) { server.send_audio(d, n); };
    game = w; if (w) bring_to_front(w);
    source = w ? window_source(w, c) : synthetic_source(c);
    source->on_video = [this](const Picture &p, uint64_t t) { std::lock_guard<std::mutex> g(coding); picture(p, t, false); };
    source->on_audio = [this](const float *d, size_t n) { audio->append(d, n); };
    source->start(); phase = PLAYING; last_mouse = now_us(); report(ST_STREAMING, ""); logf("streaming");
}
/* Call with `coding` locked. */
void Controller::picture(const Picture &p, uint64_t t, bool again) {
    if (!video) return;
    uint64_t start = now_us(); bool key = false;
    if (!again) last = p;
    last_picture = t; if (video->encode(p, t, packet, key)) server.send_video(packet.data(), packet.size(), key, t);
    count++; busy += now_us() - start;
    if (start - count_since > 10000000) { logf("pictures %.1f a second, %.1f ms each", count * 1e6 / (start - count_since), busy / 1000.0 / count); count = busy = 0; count_since = start; }
}
void Controller::finish(bool close_game) {
    if (source) source->stop();
    source.reset(); audio.reset(); { std::lock_guard<std::mutex> g(coding); video.reset(); last_picture = 0; }
    /* Only a game started from here is closed, and politely: it keeps the chance to save. */
    if (close_game && launched) { HWND w = game ? game : find_game(c.title); if (w) { logf("asking the game to close"); PostMessageW(w, WM_CLOSE, 0, 0); } }
    if (close_game) launched = false;
    game = NULL; deadline = 0; phase = IDLE;
}
void Controller::input(const Pad &p) {
    /* Something else came to the front (a notice, another program): the player far away has no other way to get the game back. */
    if (game && (p.buttons & ~pad.buttons) && now_us() - last_front > 2000000 && GetForegroundWindow() != game) { last_front = now_us(); logf("bringing the game to the front"); bring_to_front(game); }
    pad = p; for (auto &k : mapper.update(p)) send(k.first, k.second);
}
void Controller::release() { for (auto &k : mapper.update(Pad())) send(k.first, k.second); pad = Pad(); }
void Controller::send(const std::string &k, bool down) {
    if (synthetic) return logf("input %s %s", k.c_str(), down ? "down" : "up");
    /* Never typed into another program. Releases always go through, or a key could stay stuck. */
    if (down && (!game || GetForegroundWindow() != game)) return;
    if (k == "mouse1") return send_mouse(down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP);
    WORD s = scan_of(k); if (!s) return;
    INPUT i = {}; i.type = INPUT_KEYBOARD; i.ki.wScan = s & 0xff; i.ki.dwFlags = KEYEVENTF_SCANCODE | (s > 0xff ? KEYEVENTF_EXTENDEDKEY : 0) | (down ? 0 : KEYEVENTF_KEYUP);
    SendInput(1, &i, sizeof i);
}
