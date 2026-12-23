/* Stands in for the game: a window with its title, moving colours, a tone, and a list of the keys received (in keys.txt). */
#include <winsock2.h>
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <mmsystem.h>
#include <vector>
static FILE *out; static int n;
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if ((m == WM_KEYDOWN && !(l & 1 << 30)) || m == WM_KEYUP) { fprintf(out, "%s %02X\n", m == WM_KEYDOWN ? "down" : "up", (unsigned)w); fflush(out); }
    if (m == WM_LBUTTONDOWN || m == WM_LBUTTONUP) { fprintf(out, "mouse %s\n", m == WM_LBUTTONDOWN ? "down" : "up"); fflush(out); }
    if (m == WM_TIMER) { n++; InvalidateRect(h, NULL, FALSE); return 0; }
    if (m == WM_PAINT) {
        PAINTSTRUCT p; HDC d = BeginPaint(h, &p); RECT r; GetClientRect(h, &r);
        for (int i = 0; i < 8; i++) { static const COLORREF c[8] = {RGB(255, 255, 255), RGB(255, 255, 0), RGB(0, 255, 255), RGB(0, 255, 0), RGB(255, 0, 255), RGB(255, 0, 0), RGB(0, 0, 255), RGB(30, 30, 30)};
            RECT b = {r.right * i / 8, 0, r.right * (i + 1) / 8, r.bottom}; HBRUSH k = CreateSolidBrush(c[(i + n / 30) % 8]); FillRect(d, &b, k); DeleteObject(k); }
        EndPaint(h, &p); return 0; }
    if (m == WM_CLOSE) { fprintf(out, "asked to close\n"); fflush(out); }
    if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcW(h, m, w, l);
}
int WINAPI wWinMain(HINSTANCE me, HINSTANCE, PWSTR file, int) {
    out = _wfopen(*file ? file : L"keys.txt", L"w"); if (!out) return 1;
    WNDCLASSW k = {}; k.lpfnWndProc = proc; k.hInstance = me; k.lpszClassName = L"UnrealWindow"; k.hCursor = LoadCursor(NULL, IDC_ARROW); RegisterClassW(&k);
    HWND h = CreateWindowW(k.lpszClassName, L"Drunken Goddess Reflux  ", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 60, 60, 980, 700, NULL, NULL, me, NULL); SetTimer(h, 1, 15, NULL);
    std::vector<short> s(48000 * 2); for (int i = 0; i < 48000; i++) s[2 * i] = s[2 * i + 1] = (short)(1500 * std::sin(i * 2 * 3.14159265 * 440 / 48000));
    WAVEFORMATEX f = {WAVE_FORMAT_PCM, 2, 48000, 192000, 4, 16, 0}; HWAVEOUT o = NULL; WAVEHDR b = {}; b.lpData = (char *)s.data(); b.dwBufferLength = 192000; b.dwFlags = WHDR_BEGINLOOP | WHDR_ENDLOOP; b.dwLoops = 100;
    if (!waveOutOpen(&o, WAVE_MAPPER, &f, 0, 0, 0)) { waveOutPrepareHeader(o, &b, sizeof b); waveOutWrite(o, &b, sizeof b); }
    MSG m; while (GetMessageW(&m, NULL, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    return 0;
}
