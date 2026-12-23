#include "control.h"
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>

/* One window, the same as the Mac app: state, code, settings. */
enum { ID_RETRY = 10, ID_SHOW, ID_NEW, ID_OTHER, ID_LAUNCH, ID_AWAKE, ID_ROUTER, WM_CHANGED = WM_APP + 1, WM_REACH, WM_ROUTER };
struct Change { bool connected; int status; std::string text; };

static struct App {
    HWND window = NULL; Settings folder; Config config; bool synthetic = false, connected = false, show = false;
    int status = 0, reach = REACH_SEARCHING, router_state = -1, run = 0; std::wstring text, error; std::string code, routers;
    std::unique_ptr<Server> server; std::unique_ptr<Controller> controller; std::unique_ptr<RouterPort> router;
    HFONT normal = NULL, bold = NULL, title = NULL, mono = NULL; int dpi = 96, height = 0;
    HWND head = NULL, detail = NULL, code_text = NULL, show_button = NULL, retry = NULL, router_text = NULL; COLORREF colour = 0;
} app;

static void close_all() {
    app.run++;
    if (app.server) app.server->stop();
    if (app.controller) app.controller->stop();
    app.controller.reset(); app.server.reset(); app.router.reset(); app.connected = false; app.status = 0; app.router_state = -1;
}
static void open_all() {
    close_all(); app.error.clear(); app.reach = REACH_SEARCHING;
    if (!app.folder.prepare()) { app.error = L"Non riesco a scrivere nella cartella delle impostazioni."; return; }
    app.config = app.folder.config(); app.code = app.folder.code();
    uint8_t key[32]; if (!app.folder.key(key)) { app.error = L"Il file della chiave è rovinato."; return; }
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
    const std::wstring away = L"Apri la bolla sulla Vita, in casa o fuori.";
    if (!app.error.empty()) { c = orange; t = L"Streaming fermo"; d = app.error; return; }
    if (!app.connected) {
        c = orange; t = L"Pronto in casa";
        switch (app.reach) {
        case REACH_SEARCHING: c = pink; d = L"Sto rendendo il PC raggiungibile anche da internet…"; return;
        case REACH_READY: c = green; t = L"Pronto"; d = away; return;
        case REACH_NEEDS_PORT: if (app.router_state == 1) { c = green; t = L"Pronto"; d = away; } else d = L"Fuori casa questa rete può bloccare la Vita: se succede, attiva la porta del router qui sotto."; return;
        default: d = L"Il PC non è collegato a internet: fuori casa la Vita non può trovarlo."; return;
        }
    }
    c = green; t = L"Vita collegata";
    switch (app.status) {
    case ST_STREAMING: d = app.synthetic ? L"Trasmetto immagini di prova." : L"Il gioco è in streaming."; break;
    case ST_LAUNCHING: c = pink; t = L"Avvio il gioco"; d = L"Steam può metterci fino a un minuto."; break;
    case ST_WAITING: c = pink; t = L"Avvio il gioco"; d = app.text + L"."; break;
    case ST_LAUNCH_OFF: c = orange; d = L"Apri il gioco sul PC: lo streaming parte da solo."; break;
    case ST_FAILED: c = orange; d = app.text; break;
    default: d = L"Cerco il gioco…";
    }
}
static int S(int v) { return MulDiv(v, app.dpi, 96); }
static void refresh() {
    std::wstring t, d; look(app.colour, t, d);
    SetWindowTextW(app.head, t.c_str()); SetWindowTextW(app.detail, d.c_str());
    ShowWindow(app.retry, app.error.empty() ? SW_HIDE : SW_SHOW);
    bool visible = app.show || !app.config.paired;
    SetWindowTextW(app.code_text, app.code.empty() ? L"nessun codice" : visible ? wide(pretty_code(app.code)).c_str() : L"••••-••••-••••-••••");
    ShowWindow(app.show_button, app.config.paired && !app.code.empty() ? SW_SHOW : SW_HIDE); SetWindowTextW(app.show_button, app.show ? L"Nascondi" : L"Mostra");
    SetWindowTextW(app.router_text, !app.config.router_port ? L"Solo se fuori casa non si collega: rende questa porta del PC raggiungibile da internet." : app.router_state < 0 ? L"Chiedo al router…" : app.router_state ? L"Porta aperta. Si richiude quando chiudi il programma." : L"Il router non ha accettato la richiesta.");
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
    app.head = add(L"STATIC", L"", SS_NOPREFIX, L + 28, y, W - 28, 34, 0, app.title); y += 36;
    app.detail = add(L"STATIC", L"", SS_NOPREFIX, L + 28, y, W - 28, 40, 1, app.normal); y += 44;
    app.retry = add(L"BUTTON", L"Riprova", WS_TABSTOP, L + 28, y, 100, 30, ID_RETRY, app.normal); y += 44;
    add(L"STATIC", L"Codice per la Vita", SS_NOPREFIX, L, y, W, 22, 0, app.bold); y += 26;
    app.code_text = add(L"STATIC", L"", SS_NOPREFIX, L, y, 300, 34, 0, app.mono);
    app.show_button = add(L"BUTTON", L"Mostra", WS_TABSTOP, L + W - 100, y, 100, 30, ID_SHOW, app.normal); y += 40;
    add(L"STATIC", L"Si scrive sulla Vita solo la prima volta. Non darlo a nessuno: chi lo ha può vedere e comandare il gioco.", SS_NOPREFIX, L, y, W, 40, 1, app.normal); y += 46;
    add(L"BUTTON", L"Crea un nuovo codice…", WS_TABSTOP, L, y, 190, 30, ID_NEW, app.normal); add(L"BUTTON", L"Usa un codice che ho già…", WS_TABSTOP, L + 200, y, 210, 30, ID_OTHER, app.normal); y += 52;
    std::wstring steam = steam_folder().empty() ? L"Steam non trovato su questo PC: apri il gioco a mano." : L"Apre il gioco con Steam.";
    add(L"BUTTON", L"Avvia il gioco quando apro la bolla", BS_AUTOCHECKBOX | WS_TABSTOP, L, y, W, 24, ID_LAUNCH, app.normal); y += 24; add(L"STATIC", steam, SS_NOPREFIX, L + 20, y, W - 20, 22, 1, app.normal); y += 32;
    add(L"BUTTON", L"Non far bloccare il PC mentre aspetto la Vita", BS_AUTOCHECKBOX | WS_TABSTOP, L, y, W, 24, ID_AWAKE, app.normal); y += 24;
    add(L"STATIC", L"Serve per giocare fuori casa: a PC bloccato il gioco non si vede. Lo schermo resta acceso e il PC utilizzabile da chi è lì.", SS_NOPREFIX, L + 20, y, W - 20, 40, 1, app.normal); y += 50;
    add(L"BUTTON", L"Apri una porta sul router", BS_AUTOCHECKBOX | WS_TABSTOP, L, y, W, 24, ID_ROUTER, app.normal); y += 24; app.router_text = add(L"STATIC", L"", SS_NOPREFIX, L + 20, y, W - 20, 40, 1, app.normal); y += 54;
    add(L"STATIC", L"Tieni il PC acceso e questa finestra aperta. Se la chiudi, lo streaming si ferma.", SS_NOPREFIX, L, y, W, 40, 1, app.normal); y += 48;
    app.height = y; refresh();
}
static void fit(const RECT *at) {
    RECT r = {0, 0, S(480), S(app.height)}; DWORD style = (DWORD)GetWindowLongW(app.window, GWL_STYLE);
    AdjustWindowRectEx(&r, style, FALSE, 0);
    SetWindowPos(app.window, NULL, at ? at->left : 0, at ? at->top : 0, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE | (at ? 0 : SWP_NOMOVE));
}
static INT_PTR CALLBACK code_dialog(HWND d, UINT m, WPARAM w, LPARAM) {
    if (m == WM_INITDIALOG) return TRUE;
    if (m == WM_COMMAND && LOWORD(w) == IDCANCEL) { EndDialog(d, 0); return TRUE; }
    if (m == WM_COMMAND && LOWORD(w) == IDOK) {
        wchar_t t[100]; GetDlgItemTextW(d, 100, t, 100);
        if (app.folder.use_code(utf8(t))) EndDialog(d, 1); else MessageBoxW(d, L"Il codice non è giusto: controlla di averlo scritto tutto, sono 16 caratteri.", L"DGR Stream", MB_ICONWARNING);
        return TRUE;
    }
    return FALSE;
}
static void command(int id) {
    if (id == ID_RETRY) open_all();
    else if (id == ID_SHOW) app.show = !app.show;
    else if (id == ID_NEW || id == ID_OTHER) {
        bool fresh = id == ID_NEW;
        if (app.config.paired && MessageBoxW(app.window, L"La Vita abbinata a questo PC non potrà più collegarsi finché non scrivi il nuovo codice.\n\nContinuare?", L"DGR Stream", MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2) != IDYES) return;
        if (fresh ? !app.folder.new_code() : DialogBoxW(GetModuleHandleW(NULL), MAKEINTRESOURCEW(2), app.window, code_dialog) != 1) return;
        app.folder.set(L"paired", false); app.show = false; open_all();
    } else if (id == ID_LAUNCH) { app.folder.set(L"launch", !app.config.launch); open_all(); }
    else if (id == ID_AWAKE) { app.folder.set(L"keep_awake", !app.config.keep_awake); open_all(); }
    else if (id == ID_ROUTER) { app.folder.set(L"router_port", !app.config.router_port); open_all(); }
    else return;
    refresh();
}
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_COMMAND: if (HIWORD(w) == BN_CLICKED) command(LOWORD(w)); return 0;
    case WM_CHANGED: {
        std::unique_ptr<Change> c((Change *)l); if ((int)w != app.run) return 0;
        app.connected = c->connected; app.status = c->status; app.text = wide(c->text);
        if (c->connected && !app.config.paired) { app.config.paired = true; app.folder.set(L"paired", true); }
        refresh(); return 0; }
    case WM_REACH: if ((int)w == app.run) { app.reach = (int)l; refresh(); } return 0;
    case WM_ROUTER: if ((int)w == app.run) { app.router_state = (int)l; refresh(); } return 0;
    case WM_CTLCOLORSTATIC: SetBkColor((HDC)w, RGB(255, 255, 255)); SetTextColor((HDC)w, GetDlgCtrlID((HWND)l) == 1 ? RGB(90, 90, 96) : RGB(25, 25, 28)); return (LRESULT)GetStockObject(WHITE_BRUSH);
    case WM_PAINT: {
        PAINTSTRUCT p; HDC d = BeginPaint(h, &p); HBRUSH b = CreateSolidBrush(app.colour); HGDIOBJ o = SelectObject(d, b), n = SelectObject(d, GetStockObject(NULL_PEN));
        Ellipse(d, S(24), S(30), S(24) + S(17), S(30) + S(17)); SelectObject(d, o); SelectObject(d, n); DeleteObject(b); EndPaint(h, &p); return 0; }
    case WM_DPICHANGED: app.dpi = HIWORD(w); build(); fit((RECT *)l); return 0;
    case WM_DESTROY: close_all(); PostQuitMessage(0); return 0;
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
    app.window = CreateWindowExW(0, k.lpszClassName, L"DGR Stream", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, 480, 640, NULL, NULL, me, NULL);
    app.dpi = (int)GetDpiForWindow(app.window); if (!app.dpi) app.dpi = 96;
    open_all(); build(); fit(NULL); ShowWindow(app.window, SW_SHOW);
    MSG m; while (GetMessageW(&m, NULL, 0, 0) > 0) if (!IsDialogMessageW(app.window, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    WSACleanup(); return 0;
}
