#include "steam.h"
#include <algorithm>
#include <memory>
#include <shellapi.h>
static const char *const APP = "4150720";

std::wstring steam_folder() {
    wchar_t b[MAX_PATH]; DWORD n = sizeof b;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, NULL, b, &n)) return L"";
    std::wstring s = b; std::replace(s.begin(), s.end(), L'/', L'\\');
    return GetFileAttributesW((s + L"\\steam.exe").c_str()) == INVALID_FILE_ATTRIBUTES ? L"" : s;
}
bool steam_launch() {
    std::wstring s = steam_folder(); if (s.empty()) return false;
    return (INT_PTR)ShellExecuteW(NULL, L"open", (s + L"\\steam.exe").c_str(), L"-applaunch 4150720", s.c_str(), SW_SHOWNORMAL) > 32;
}

/* Valve's binary KeyValues. */
struct Node { std::map<std::string, std::unique_ptr<Node>> kids; uint32_t number = 0; bool is_number = false;
    const Node *at(const std::string &k) const { auto i = kids.find(k); return i == kids.end() ? NULL : i->second.get(); } };
static bool text(const Bytes &d, size_t &i, std::string &o) { size_t e = i; while (e < d.size() && d[e]) e++; if (e >= d.size()) return false; o.assign((const char *)&d[i], e - i); i = e + 1; return true; }
static bool parse(const Bytes &d, size_t &i, Node &o, int depth) {
    while (i < d.size() && depth < 16) {
        uint8_t t = d[i++]; std::string k, s; if (t == 8) return true;
        if (!text(d, i, k)) return false;
        std::unique_ptr<Node> v(new Node);
        if (t == 0) { if (!parse(d, i, *v, depth + 1)) return false; }
        else if (t == 1) { if (!text(d, i, s)) return false; }
        else if (t == 2 || t == 3 || t == 4 || t == 6) { if (i + 4 > d.size()) return false; for (int j = 0; j < 4; j++) v->number |= (uint32_t)d[i + j] << (8 * j); v->is_number = true; i += 4; }
        else if (t == 7 || t == 10) { if (i + 8 > d.size()) return false; i += 8; }
        else return false;
        o.kids[k] = std::move(v);
    }
    return false;
}
void Achievements::read_order() {
    Bytes d; Node root; size_t i = 0;
    if (!read_file(folder + L"\\UserGameStatsSchema_" + wide(APP) + L".bin", d) || !parse(d, i, root, 0)) return;
    const Node *app = root.at(APP), *stats = app ? app->at("stats") : NULL; if (!stats) return;
    std::vector<std::pair<int, int>> all;
    for (auto &s : stats->kids) if (const Node *bits = s.second->at("bits")) for (auto &b : bits->kids) { int n = atoi(b.first.c_str()); if (n >= 0 && n < 32) all.push_back({atoi(s.first.c_str()), n}); }
    std::sort(all.begin(), all.end());
    for (auto &a : all) order.push_back({std::to_string(a.first), a.second});
}
bool Achievements::unlocked(uint64_t &mask) {
    if (order.empty()) read_order();
    if (order.empty()) return false;
    /* One file for each Steam account used on this PC: the last one written is the one playing. */
    std::wstring best; uint64_t when = 0; WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW((folder + L"\\UserGameStats_*_" + wide(APP) + L".bin").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return false;
    do { uint64_t t = (uint64_t)f.ftLastWriteTime.dwHighDateTime << 32 | f.ftLastWriteTime.dwLowDateTime; if (best.empty() || t > when) { best = f.cFileName; when = t; } } while (FindNextFileW(h, &f));
    FindClose(h);
    mask = last_mask;
    if (best == last_file && when == last_time) return known;
    /* A file caught while Steam writes it does not parse: keep the last answer and try again. */
    Bytes d; Node root; size_t i = 0;
    if (!read_file(folder + L"\\" + best, d) || !parse(d, i, root, 0)) return known;
    const Node *cache = root.at("cache"); if (!cache) return known;
    uint64_t m = 0;
    for (size_t n = 0; n < order.size() && n < 63; n++) {
        const Node *s = cache->at(order[n].first), *v = s ? s->at("data") : NULL;
        if (v && v->is_number && v->number >> order[n].second & 1) m |= 1ull << (n + 1);
    }
    last_file = best; last_time = when; mask = last_mask = m; known = true;
    return true;
}
