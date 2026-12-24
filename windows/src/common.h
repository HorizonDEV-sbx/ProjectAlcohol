#pragma once
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

extern "C" {
#include "text.h"
}

typedef std::vector<uint8_t> Bytes;

/* The texts, shared with the Vita and the Mac. English unless another language is chosen. */
extern std::atomic<int> text_language;
inline const char *tr(dgr_text_id id) { return dgr_text(text_language, id); }
/* A text for the Vita, as a number that it shows in its own language. */
inline std::string tag(dgr_text_id id) { return "#" + std::to_string((int)id); }

void log_open(const std::wstring &file);
void logf(const char *format, ...) __attribute__((format(__MINGW_PRINTF_FORMAT, 1, 2)));
uint64_t now_us();
void random_bytes(void *out, size_t n);
std::wstring wide(const std::string &s);
std::string utf8(const std::wstring &s);
bool read_file(const std::wstring &path, Bytes &out);
bool write_file(const std::wstring &path, const void *data, size_t n);

/* Same numbers as HostStatus on the Mac. NONE: nothing going on. */
enum Status { ST_NONE = 0, ST_LAUNCHING = 1, ST_WAITING = 2, ST_STREAMING = 3, ST_LAUNCH_OFF = 4, ST_FAILED = 6 };

struct Pad { uint32_t buttons = 0; int8_t lx = 0, ly = 0, rx = 0, ry = 0; };

struct Config {
    std::string bind = "0.0.0.0";
    uint16_t port = 47620;
    int width = 960, height = 544, fps = 60, bitrate_kbps = 5000;
    std::wstring title = L"Drunken Goddess Reflux", steam_stats;
    bool launch = true, keep_awake = false, router_port = false, paired = false, quick_icon = true;
    int language = 0;
    int launch_timeout_s = 180, grace_s = 300, mouse_speed = 900;
    std::map<std::string, std::string> buttons; /* Vita button -> key name, or mouse1 */
};

/* Folder with config.ini, pairing.key and pairing.code. */
struct Settings {
    std::wstring path;
    std::wstring file(const wchar_t *name) const { return path + L"\\" + name; }
    bool prepare();
    Config config() const;
    bool set(const wchar_t *name, bool value) const;
    bool set(const wchar_t *name, const std::string &value) const;
    bool key(uint8_t out[32]) const;
    std::string code() const;                 /* empty if the key was made without a code */
    bool use_code(const std::string &code) const;
    bool new_code() const;
};
std::string pretty_code(const std::string &code);
