#include "control.h"
#include <algorithm>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>

/* One window, the same as the Mac app: state, code, settings. */
enum { ID_RETRY = 10, ID_SHOW, ID_NEW, ID_OTHER, ID_LAUNCH, ID_AWAKE, ID_ROUTER, ID_ICON, ID_LANGUAGE, ID_START, ID_OPEN, ID_QUIT, WM_CHANGED = WM_APP + 1, WM_REACH, WM_ROUTER, WM_TRAY, WM_LANGUAGE };
static std::wstring T(dgr_text_id id) { return wide(tr(id)); }
struct Change { bool connected; int status; std::string text; };

static struct App {
    HWND window = NULL; Settings folder; Config config; bool synthetic = false, connected = false, show = false;
    int status = 0, reach = REACH_SEARCHING, router_state = -1, run = 0; std::wstring error; std::string text; std::string code, routers;
    std::unique_ptr<Server> server; std::unique_ptr<Controller> controller; std::unique_ptr<RouterPort> router;
    HFONT normal = NULL, bold = NULL, title = NULL, mono = NULL; int dpi = 96, height = 0; bool tray = false; UINT taskbar = 0;
    HWND head = NULL, detail = NULL, code_text = NULL, show_button = NULL, retry = NULL, router_text = NULL, keep = NULL; COLORREF colour = 0;
} app;

static void close_all() {
    app.run++;
    if (app.server) app.server->stop();
    if (app.controller) app.controller->stop();
    app.controller.reset(); app.server.reset(); app.router.reset(); app.connected = false; app.status = 0; app.router_state = -1;
}
static void open_all() {
    close_all(); app.error.clear(); app.reach = REACH_SEARCHING;
    if (!app.folder.prepare()) { app.error = T(DGR_T_E_FOLDER); return; }
    app.config = app.folder.config(); text_language = app.config.language; app.code = app.folder.code();
    uint8_t key[32]; if (!app.folder.key(key)) { app.error = T(DGR_T_E_KEY); return; }
    app.server.reset(new Server); app.controller.reset(new Controller(app.config, *app.server, app.synthetic));
    HWND w = app.window; int run = app.run; /* a late message of an older server must not count */
    app.controller->on_change = [w, run](bool c, int s, const std::string &t) { PostMessageW(w, WM_CHANGED, run, (LPARAM) new Change{c, s, t}); };
    app.server->on_reach = [w, run](Reach r) { PostMessageW(w, WM_REACH, run, r); };
    app.controller->start();
    std::string e = app.server->start(key, app.config.bind, app.config.port, app.routers);
    if (!e.empty()) { app.controller->stop(); app.controller.reset(); app.server.reset(); app.error = wide(e); logf("not started: %s", e.c_str()); return; }
    logf("listening on %d, launch %s", app.config.port, app.config.launch ? "on" : "off");
    if (app.config.router_port) {
        Server *s = app.server.get(); app.router.reset(new RouterPort);
        app.router->start(app.config.port, [w, run, s](uint16_t p) { s->set_router_port(p); PostMessageW(w, WM_ROUTER, run, p != 0); });
    }
}

static void look(COLORREF &c, std::wstring &t, std::wstring &d) {
    const COLORREF green = RGB(28, 150, 80), orange = RGB(214, 120, 0), pink = RGB(214, 51, 108);
    if (!app.error.empty()) { c = orange; t = T(DGR_T_S_STOPPED); d = app.error; return; }
    if (!app.connected) {
        c = orange; t = T(DGR_T_S_HOME); bool ready = app.reach == REACH_READY || (app.reach == REACH_NEEDS_PORT && app.router_state == 1);
        if (ready) { c = green; t = T(DGR_T_S_READY); d = T(DGR_T_S_READY_MORE); }
        else if (app.reach == REACH_SEARCHING) { c = pink; d = T(DGR_T_S_HOME_WAIT); }
        else d = T(app.reach == REACH_NEEDS_PORT ? DGR_T_S_PORT : DGR_T_S_OFFLINE);
        return;
    }
    c = green; t = T(DGR_T_S_CONNECTED); const std::wstring more = wide(dgr_text_received(text_language, app.text.c_str()));
    switch (app.status) {
    case ST_STREAMING: d = T(app.synthetic ? DGR_T_S_TEST : DGR_T_S_STREAMING); break;
    case ST_LAUNCHING: case ST_WAITING: c = pink; t = T(DGR_T_S_STARTING); d = more.empty() ? T(DGR_T_S_STEAM) : more; break;
    case ST_LAUNCH_OFF: c = orange; d = T(DGR_T_S_BY_HAND); break;
    case ST_FAILED: c = orange; d = more; break;
    default: d = T(DGR_T_S_LOOKING);
    }
}
static int S(int v) { return MulDiv(v, app.dpi, 96); }
/* The icon near the clock. */
static void tray(bool on) {
    NOTIFYICONDATAW n = {}; n.cbSize = sizeof n; n.hWnd = app.window; n.uID = 1;
    if (on) {
        n.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP; n.uCallbackMessage = WM_TRAY; wcscpy(n.szTip, L"Shot Client");
        n.hIcon = (HICON)LoadImageW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED);
        if (!app.tray) app.tray = Shell_NotifyIconW(NIM_ADD, &n);
    } else if (app.tray) { Shell_NotifyIconW(NIM_DELETE, &n); app.tray = false; }
}
static void tray_menu() {
    HMENU m = CreatePopupMenu(); POINT p; GetCursorPos(&p);
    AppendMenuW(m, MF_STRING, ID_START, T(DGR_T_START_GAME).c_str());
    if (app.connected) AppendMenuW(m, MF_STRING | MF_GRAYED, 0, T(DGR_T_S_CONNECTED).c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, NULL); AppendMenuW(m, MF_STRING, ID_OPEN, T(DGR_T_OPEN_APP).c_str()); AppendMenuW(m, MF_STRING, ID_QUIT, T(DGR_T_QUIT_APP).c_str());
    SetMenuDefaultItem(m, ID_START, FALSE);
    SetForegroundWindow(app.window); /* or the menu would stay open when clicking elsewhere */
    int id = TrackPopupMenu(m, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, p.x, p.y, 0, app.window, NULL); DestroyMenu(m);
    if (id) PostMessageW(app.window, WM_COMMAND, id, 0);
}
static void refresh() {
    std::wstring t, d; look(app.colour, t, d);
    SetWindowTextW(app.head, t.c_str()); SetWindowTextW(app.detail, d.c_str());
    ShowWindow(app.retry, app.error.empty() ? SW_HIDE : SW_SHOW);
    bool visible = app.show || !app.config.paired;
    SetWindowTextW(app.code_text, app.code.empty() ? L"----" : visible ? wide(pretty_code(app.code)).c_str() : L"••••-••••-••••-••••");
    ShowWindow(app.show_button, app.config.paired && !app.code.empty() ? SW_SHOW : SW_HIDE); SetWindowTextW(app.show_button, T(app.show ? DGR_T_HIDE : DGR_T_SHOW).c_str());
    SetWindowTextW(app.router_text, T(!app.config.router_port ? DGR_T_ROUTER_HELP : app.router_state < 0 ? DGR_T_ROUTER_ASK : app.router_state ? DGR_T_ROUTER_OPEN : DGR_T_ROUTER_NO).c_str());
    SetWindowTextW(app.keep, T(app.config.quick_icon ? DGR_T_KEEP_ON : DGR_T_KEEP_WINDOW).c_str()); CheckDlgButton(app.window, ID_ICON, app.config.quick_icon);
    for (int id : {ID_LAUNCH, ID_AWAKE, ID_ROUTER}) EnableWindow(GetDlgItem(app.window, id), !app.connected);
    CheckDlgButton(app.window, ID_LAUNCH, app.config.launch); CheckDlgButton(app.window, ID_AWAKE, app.config.keep_awake); CheckDlgButton(app.window, ID_ROUTER, app.config.router_port);
    InvalidateRect(app.window, NULL, TRUE);
}

static HWND add(const wchar_t *kind, const std::wstring &text, DWORD style, int x, int y, int w, int h, int id, HFONT f) {
    HWND c = CreateWindowExW(0, kind, text.c_str(), WS_CHILD | WS_VISIBLE | style, S(x), S(y), S(w), S(h), app.window, (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)f, TRUE); return c;
}
static void build() {
    for (HWND c; (c = GetWindow(app.window, GW_CHILD));) DestroyWindow(c);
    for (HFONT f : {app.normal, app.bold, app.title, app.mono}) if (f) DeleteObject(f);
    auto font = [](int px, int weight, const wchar_t *name) { return CreateFontW(-S(px), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, name); };
    app.normal = font(14, FW_NORMAL, L"Segoe UI"); app.bold = font(14, FW_SEMIBOLD, L"Segoe UI"); app.title = font(24, FW_SEMIBOLD, L"Segoe UI"); app.mono = font(25, FW_BOLD, L"Consolas");
    const int L = 24, W = 432; int y = 20;
    /* Languages need different room: every text gets the height it takes, and those that change get the height of the longest. */
    auto tall = [](const std::vector<std::wstring> &all, int w, HFONT f) {
        HDC d = GetDC(app.window); HGDIOBJ o = SelectObject(d, f); int most = 0;
        for (auto &t : all) { RECT r = {0, 0, S(w), 0}; DrawTextW(d, t.c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX); most = std::max(most, (int)r.bottom); }
        SelectObject(d, o); ReleaseDC(app.window, d); return MulDiv(most, 96, app.dpi) + 3;
    };
    auto note = [&](const std::vector<std::wstring> &all, int x, int w) { int h = tall(all, w, app.normal); HWND c = add(L"STATIC", all[0], SS_NOPREFIX, x, y, w, h, 1, app.normal); y += h; return c; };
    auto check = [&](dgr_text_id id, int control) { int h = std::max(24, tall({T(id)}, W - 24, app.normal) + 2); add(L"BUTTON", T(id), BS_AUTOCHECKBOX | BS_MULTILINE | WS_TABSTOP, L, y, W, h, control, app.normal); y += h; };
    app.head = add(L"STATIC", L"", SS_NOPREFIX, L + 28, y, W - 28, 34, 0, app.title); y += 36;
    app.detail = note({T(DGR_T_S_HOME_WAIT), T(DGR_T_S_READY_MORE), T(DGR_T_S_PORT), T(DGR_T_S_OFFLINE), T(DGR_T_S_BY_HAND), T(DGR_T_E_BUSY), app.error}, L + 28, W - 28); y += 4;
    app.retry = add(L"BUTTON", T(DGR_T_RETRY), WS_TABSTOP, L + 28, y, 150, 30, ID_RETRY, app.normal); y += app.error.empty() ? 10 : 44;
    add(L"STATIC", T(DGR_T_CODE_TITLE), SS_NOPREFIX, L, y, W, 22, 0, app.bold); y += 26;
    app.code_text = add(L"STATIC", L"", SS_NOPREFIX, L, y, 300, 34, 0, app.mono);
    app.show_button = add(L"BUTTON", T(DGR_T_SHOW), WS_TABSTOP, L + W - 110, y, 110, 30, ID_SHOW, app.normal); y += 40;
    note({T(DGR_T_CODE_HELP)}, L, W); y += 6;
    add(L"BUTTON", T(DGR_T_CODE_NEW), WS_TABSTOP, L, y, 200, 30, ID_NEW, app.normal); add(L"BUTTON", T(DGR_T_CODE_OTHER), WS_TABSTOP, L + 210, y, 222, 30, ID_OTHER, app.normal); y += 44;
    check(DGR_T_AUTO, ID_LAUNCH); note({T(steam_folder().empty() ? DGR_T_AUTO_WIN_NO : DGR_T_AUTO_WIN)}, L + 20, W - 20); y += 8;
    check(DGR_T_AWAKE, ID_AWAKE); note({T(DGR_T_AWAKE_HELP)}, L + 20, W - 20); y += 8;
    check(DGR_T_ROUTER, ID_ROUTER); app.router_text = note({T(DGR_T_ROUTER_HELP), T(DGR_T_ROUTER_ASK), T(DGR_T_ROUTER_OPEN), T(DGR_T_ROUTER_NO)}, L + 20, W - 20); y += 8;
    check(DGR_T_ICON_WIN, ID_ICON); note({T(DGR_T_ICON_HELP)}, L + 20, W - 20); y += 10;
    add(L"STATIC", T(DGR_T_LANGUAGE), SS_NOPREFIX, L, y + 4, 100, 24, 0, app.normal);
    HWND box = add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, L + 104, y, 180, 220, ID_LANGUAGE, app.normal); y += 38;
    for (int i = 0; i < DGR_LANGUAGES; i++) SendMessageW(box, CB_ADDSTRING, 0, (LPARAM)wide(dgr_language_names[i]).c_str());
    SendMessageW(box, CB_SETCURSEL, text_language, 0);
    app.keep = note({T(DGR_T_KEEP_ON), T(DGR_T_KEEP_WINDOW)}, L, W); y += 14;
    app.height = y; refresh();
}
static void fit(const RECT *at) {
    RECT r = {0, 0, S(480), S(app.height)}; DWORD style = (DWORD)GetWindowLongW(app.window, GWL_STYLE);
    AdjustWindowRectEx(&r, style, FALSE, 0);
    SetWindowPos(app.window, NULL, at ? at->left : 0, at ? at->top : 0, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE | (at ? 0 : SWP_NOMOVE));
}
static INT_PTR CALLBACK code_dialog(HWND d, UINT m, WPARAM w, LPARAM) {
    if (m == WM_INITDIALOG) { SetDlgItemTextW(d, 101, T(DGR_T_CODE_OTHER_HELP).c_str()); SetDlgItemTextW(d, IDOK, T(DGR_T_CODE_USE).c_str()); SetDlgItemTextW(d, IDCANCEL, T(DGR_T_CANCEL).c_str()); return TRUE; }
    if (m == WM_COMMAND && LOWORD(w) == IDCANCEL) { EndDialog(d, 0); return TRUE; }
    if (m == WM_COMMAND && LOWORD(w) == IDOK) {
        wchar_t t[100]; GetDlgItemTextW(d, 100, t, 100);
        if (app.folder.use_code(utf8(t))) EndDialog(d, 1); else MessageBoxW(d, T(DGR_T_CODE_BAD).c_str(), L"Shot Client", MB_ICONWARNING);
        return TRUE;
    }
    return FALSE;
}
static void command(int id) {
    if (id == ID_RETRY) { open_all(); PostMessageW(app.window, WM_LANGUAGE, 0, 0); }
    else if (id == ID_SHOW) app.show = !app.show;
    else if (id == ID_NEW || id == ID_OTHER) {
        bool fresh = id == ID_NEW;
        if (app.config.paired && MessageBoxW(app.window, (T(DGR_T_CODE_NEW_WARN) + L"\n\n" + T(DGR_T_CONTINUE)).c_str(), L"Shot Client", MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2) != IDYES) return;
        if (fresh ? !app.folder.new_code() : DialogBoxW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(2), app.window, code_dialog) != 1) return;
        app.folder.set(L"paired", false); app.show = false; open_all();
    } else if (id == ID_LAUNCH) { app.folder.set(L"launch", !app.config.launch); open_all(); }
    else if (id == ID_AWAKE) { app.folder.set(L"keep_awake", !app.config.keep_awake); open_all(); }
    else if (id == ID_ROUTER) { app.folder.set(L"router_port", !app.config.router_port); open_all(); }
    else if (id == ID_ICON) { app.config.quick_icon = !app.config.quick_icon; app.folder.set(L"quick_icon", app.config.quick_icon); tray(app.config.quick_icon); }
    else if (id == ID_START) { if (!start_game(app.config.title)) MessageBoxW(app.window, T(DGR_T_NOT_STARTED).c_str(), L"Shot Client", MB_ICONWARNING | MB_SETFOREGROUND); }
    else if (id == ID_OPEN) { ShowWindow(app.window, SW_RESTORE); SetForegroundWindow(app.window); }
    else if (id == ID_QUIT) { DestroyWindow(app.window); return; }
    else return;
    refresh();
}
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (app.taskbar && m == app.taskbar) { app.tray = false; tray(app.config.quick_icon); return 0; } /* Explorer started again */
    switch (m) {
    case WM_COMMAND:
        if (LOWORD(w) == ID_LANGUAGE) { if (HIWORD(w) == CBN_SELCHANGE) PostMessageW(h, WM_LANGUAGE, 1, SendMessageW((HWND)l, CB_GETCURSEL, 0, 0)); }
        else if (HIWORD(w) == BN_CLICKED) command(LOWORD(w));
        return 0;
    case WM_LANGUAGE: /* 1: chosen now; 0: only lay the window out again. Not inside the list's own message: the list is made anew. */
        if (w && l >= 0 && l < DGR_LANGUAGES) { app.config.language = (int)l; text_language = (int)l; app.folder.set(L"language", std::string(dgr_language_codes[l])); if (!app.error.empty()) open_all(); }
        build(); fit(NULL); return 0;
    case WM_TRAY: if (LOWORD(l) == WM_LBUTTONUP || LOWORD(l) == WM_RBUTTONUP) tray_menu(); return 0;
    case WM_CLOSE: if (app.tray) { ShowWindow(h, SW_HIDE); return 0; } break;
    case WM_CHANGED: {
        std::unique_ptr<Change> c((Change *)l); if ((int)w != app.run) return 0;
        app.connected = c->connected; app.status = c->status; app.text = c->text;
        if (c->connected && !app.config.paired) { app.config.paired = true; app.folder.set(L"paired", true); }
        refresh(); return 0; }
    case WM_REACH: if ((int)w == app.run) { app.reach = (int)l; refresh(); } return 0;
    case WM_ROUTER: if ((int)w == app.run) { app.router_state = (int)l; refresh(); } return 0;
    case WM_CTLCOLORSTATIC: SetBkColor((HDC)w, RGB(255, 255, 255)); SetTextColor((HDC)w, GetDlgCtrlID((HWND)l) == 1 ? RGB(90, 90, 96) : RGB(25, 25, 28)); return (LRESULT)GetStockObject(WHITE_BRUSH);
    case WM_PAINT: {
        PAINTSTRUCT p; HDC d = BeginPaint(h, &p); HBRUSH b = CreateSolidBrush(app.colour); HGDIOBJ o = SelectObject(d, b), n = SelectObject(d, GetStockObject(NULL_PEN));
        Ellipse(d, S(24), S(30), S(24) + S(17), S(30) + S(17)); SelectObject(d, o); SelectObject(d, n); DeleteObject(b); EndPaint(h, &p); return 0; }
    case WM_DPICHANGED: app.dpi = HIWORD(w); build(); fit((RECT *)l); return 0;
    case WM_DESTROY: tray(false); close_all(); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE me, HINSTANCE, PWSTR, int) {
    int n; LPWSTR *a = CommandLineToArgvW(GetCommandLineW(), &n);
    /* For the tests: --dir folder, --synthetic (generated pictures instead of the game), --routers "ip:port". */
    for (int i = 1; i < n; i++) {
        if (!wcscmp(a[i], L"--synthetic")) app.synthetic = true;
        else if (!wcscmp(a[i], L"--dir") && i + 1 < n) app.folder.path = a[++i];
        else if (!wcscmp(a[i], L"--routers") && i + 1 < n) app.routers = utf8(a[++i]);
    }
    if (app.folder.path.empty()) { PWSTR p; if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, NULL, &p))) { app.folder.path = std::wstring(p) + L"\\DGRStream"; CoTaskMemFree(p); } }
    CreateDirectoryW(app.folder.path.c_str(), NULL);
    /* A second copy would only fight for the same port: show the first one. */
    std::wstring name = L"DGRStream" + std::to_wstring(std::hash<std::wstring>()(app.folder.path)); CreateMutexW(NULL, FALSE, name.c_str());
    if (GetLastError() == ERROR_ALREADY_EXISTS) { if (HWND w = FindWindowW(L"DGRStreamWindow", NULL)) { ShowWindow(w, SW_RESTORE); SetForegroundWindow(w); } return 0; }
    log_open(app.folder.file(L"log.txt"));
    WSADATA wsa; if (WSAStartup(MAKEWORD(2, 2), &wsa)) return 1;
    INITCOMMONCONTROLSEX cc = {sizeof cc, ICC_STANDARD_CLASSES}; InitCommonControlsEx(&cc);
    WNDCLASSEXW k = {}; k.cbSize = sizeof k; k.lpfnWndProc = proc; k.hInstance = me; k.lpszClassName = L"DGRStreamWindow"; k.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH); k.hCursor = LoadCursor(NULL, IDC_ARROW);
    k.hIcon = LoadIconW(me, MAKEINTRESOURCEW(1)); k.hIconSm = (HICON)LoadImageW(me, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0); RegisterClassExW(&k);
    app.window = CreateWindowExW(0, k.lpszClassName, L"Shot Client", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, 480, 640, NULL, NULL, me, NULL);
    app.dpi = (int)GetDpiForWindow(app.window); if (!app.dpi) app.dpi = 96;
    open_all(); build(); fit(NULL); ShowWindow(app.window, SW_SHOW);
    app.taskbar = RegisterWindowMessageW(L"TaskbarCreated"); tray(app.config.quick_icon);
    MSG m; while (GetMessageW(&m, NULL, 0, 0) > 0) if (!IsDialogMessageW(app.window, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    WSACleanup(); return 0;
}
