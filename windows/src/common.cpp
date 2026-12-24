#include "common.h"
#include <bcrypt.h>
#include <cstdarg>
#include <cstdio>
extern "C" {
#include "pair.h"
}

static std::mutex log_lock;
static FILE *log_file;
void log_open(const std::wstring &file) { std::lock_guard<std::mutex> g(log_lock); if (log_file) fclose(log_file); log_file = _wfopen(file.c_str(), L"wb"); }
void logf(const char *format, ...) {
    char line[600]; va_list a; va_start(a, format); __mingw_vsnprintf(line, sizeof line, format, a); va_end(a);
    SYSTEMTIME t; GetLocalTime(&t);
    std::lock_guard<std::mutex> g(log_lock);
    if (!log_file || ftell(log_file) > 4 << 20) return;
    fprintf(log_file, "%02d:%02d:%02d.%03d %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, line); fflush(log_file);
}
uint64_t now_us() {
    static LARGE_INTEGER f; if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c; QueryPerformanceCounter(&c);
    return (uint64_t)(c.QuadPart / f.QuadPart) * 1000000 + (uint64_t)(c.QuadPart % f.QuadPart) * 1000000 / f.QuadPart;
}
void random_bytes(void *out, size_t n) {
    /* Keys depend on this: better to stop than to go on with predictable numbers. */
    if (BCryptGenRandom(NULL, (PUCHAR)out, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) { logf("no random numbers"); ExitProcess(3); }
}
std::wstring wide(const std::string &s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), NULL, 0); std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n); return w;
}
std::string utf8(const std::wstring &s) {
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), NULL, 0, NULL, NULL); std::string o(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), &o[0], n, NULL, NULL); return o;
}
bool read_file(const std::wstring &path, Bytes &out) {
    /* Shared for writing too: Steam may have its files open. */
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER n; DWORD got = 0; bool ok = GetFileSizeEx(h, &n) && n.QuadPart < 16 << 20;
    if (ok) { out.resize((size_t)n.QuadPart); ok = out.empty() || (ReadFile(h, out.data(), (DWORD)out.size(), &got, NULL) && got == out.size()); }
    CloseHandle(h); return ok;
}
bool write_file(const std::wstring &path, const void *data, size_t n) {
    std::wstring t = path + L".tmp";
    HANDLE h = CreateFileW(t.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD done = 0; bool ok = WriteFile(h, data, (DWORD)n, &done, NULL) && done == n;
    CloseHandle(h);
    return ok && MoveFileExW(t.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}

/* From the game's own list, as on the Mac: W, S, A, D work everywhere, Escape opens the settings, Tab goes back. */
static const char *const defaults[][2] = {{"up", "w"}, {"down", "s"}, {"left", "a"}, {"right", "d"}, {"cross", "return"}, {"circle", "tab"},
    {"square", "space"}, {"triangle", "mouse1"}, {"l", "q"}, {"r", "e"}, {"start", "escape"}, {"select", "tab"}};

std::atomic<int> text_language{0};

bool Settings::prepare() {
    CreateDirectoryW(path.c_str(), NULL);
    uint8_t k[32]; if (!key(k) && !new_code()) return false;
    if (GetFileAttributesW(file(L"config.ini").c_str()) == INVALID_FILE_ATTRIBUTES) {
        std::string t = "; Shot Client. Changes count from the next start of the program.\r\n[stream]\r\nlaunch=1\r\nkeep_awake=0\r\nrouter_port=0\r\nquick_icon=1\r\nlanguage=en\r\n[buttons]\r\n";
        for (auto &d : defaults) t += std::string(d[0]) + "=" + d[1] + "\r\n";
        return write_file(file(L"config.ini"), t.data(), t.size());
    }
    return true;
}
Config Settings::config() const {
    Config c; const std::wstring f = file(L"config.ini");
    auto num = [&](const wchar_t *k, int d, int lo, int hi) { int v = (int)GetPrivateProfileIntW(L"stream", k, d, f.c_str()); return v < lo || v > hi ? d : v; };
    auto text = [&](const wchar_t *s, const wchar_t *k, const std::wstring &d) { wchar_t b[600]; GetPrivateProfileStringW(s, k, d.c_str(), b, 600, f.c_str()); return std::wstring(b); };
    c.bind = utf8(text(L"stream", L"bind", L"0.0.0.0")); c.port = (uint16_t)num(L"port", c.port, 1, 65535);
    c.fps = num(L"fps", c.fps, 15, 60); c.bitrate_kbps = num(L"bitrate_kbps", c.bitrate_kbps, 500, 20000);
    c.title = text(L"stream", L"title", c.title); c.steam_stats = text(L"stream", L"steam_stats", L"");
    c.launch = num(L"launch", 1, 0, 1); c.keep_awake = num(L"keep_awake", 0, 0, 1); c.router_port = num(L"router_port", 0, 0, 1); c.paired = num(L"paired", 0, 0, 1);
    c.quick_icon = num(L"quick_icon", 1, 0, 1); c.language = dgr_language(utf8(text(L"stream", L"language", L"en")).c_str());
    c.launch_timeout_s = num(L"launch_timeout", c.launch_timeout_s, 10, 3600); c.grace_s = num(L"grace", c.grace_s, 0, 86400); c.mouse_speed = num(L"mouse_speed", c.mouse_speed, 50, 10000);
    for (auto &d : defaults) c.buttons[d[0]] = utf8(text(L"buttons", wide(d[0]).c_str(), wide(d[1])));
    return c;
}
bool Settings::set(const wchar_t *name, bool v) const { return WritePrivateProfileStringW(L"stream", name, v ? L"1" : L"0", file(L"config.ini").c_str()); }
bool Settings::set(const wchar_t *name, const std::string &v) const { return WritePrivateProfileStringW(L"stream", name, wide(v).c_str(), file(L"config.ini").c_str()); }
bool Settings::key(uint8_t out[32]) const { Bytes b; if (!read_file(file(L"pairing.key"), b) || b.size() != 32) return false; memcpy(out, b.data(), 32); return true; }
std::string Settings::code() const {
    Bytes b; char c[DGR_CODE_LEN + 1]; uint8_t want[32], have[32];
    if (!read_file(file(L"pairing.code"), b)) return "";
    if (dgr_code_parse(std::string(b.begin(), b.end()).c_str(), c)) return "";
    dgr_code_key(c, want);
    return key(have) && !memcmp(want, have, 32) ? c : "";
}
bool Settings::use_code(const std::string &text) const {
    char c[DGR_CODE_LEN + 1]; uint8_t k[32];
    if (dgr_code_parse(text.c_str(), c)) return false;
    dgr_code_key(c, k);
    return write_file(file(L"pairing.code"), c, DGR_CODE_LEN) && write_file(file(L"pairing.key"), k, 32);
}
bool Settings::new_code() const { uint8_t r[15]; char c[DGR_CODE_LEN + 1]; random_bytes(r, 15); dgr_code_make(r, c); return use_code(c); }
std::string pretty_code(const std::string &c) { std::string o; for (size_t i = 0; i < c.size(); i++) { if (i && i % 4 == 0) o += '-'; o += c[i]; } return o; }
