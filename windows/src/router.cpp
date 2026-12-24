#include "control.h"

struct Service { std::string host, path, type; uint16_t port = 80; };
static bool split_url(const std::string &u, Service &s) {
    if (u.compare(0, 7, "http://")) return false;
    size_t p = u.find('/', 7); std::string h = u.substr(7, p == std::string::npos ? p : p - 7); s.path = p == std::string::npos ? "/" : u.substr(p);
    size_t c = h.find(':'); s.port = c == std::string::npos ? 80 : (uint16_t)atoi(h.c_str() + c + 1); s.host = h.substr(0, c); return true;
}
static void limit(SOCKET s, DWORD ms) { setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char *)&ms, 4); setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (char *)&ms, 4); }
/* One small request to the router. Empty unless the answer is 200. */
static std::string http(const Service &s, const std::string &request, std::string *local = NULL) {
    sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_port = htons(s.port); if (inet_pton(AF_INET, s.host.c_str(), &a.sin_addr) != 1) return "";
    SOCKET k = socket(AF_INET, SOCK_STREAM, 0); std::string out; if (k == INVALID_SOCKET) return "";
    limit(k, 4000); u_long on = 1, off = 0; ioctlsocket(k, FIONBIO, &on); connect(k, (sockaddr *)&a, sizeof a);
    fd_set w; FD_ZERO(&w); FD_SET(k, &w); timeval t = {4, 0};
    if (select(0, NULL, &w, NULL, &t) == 1) {
        ioctlsocket(k, FIONBIO, &off);
        if (local) { sockaddr_in m; int n = sizeof m; char b[32] = ""; if (!getsockname(k, (sockaddr *)&m, &n)) inet_ntop(AF_INET, &m.sin_addr, b, sizeof b); *local = b; }
        char b[4096]; int n; uint64_t end = now_us() + 6000000;
        if (send(k, request.data(), (int)request.size(), 0) == (int)request.size()) while (out.size() < 1 << 20 && now_us() < end && (n = recv(k, b, sizeof b, 0)) > 0) out.append(b, n);
    }
    closesocket(k); return out.compare(0, 5, "HTTP/") || out.find(" 200") != 8 ? "" : out;
}
static std::string value(const std::string &tag, const std::string &x) {
    size_t a = x.find("<" + tag + ">"); if (a == std::string::npos) return ""; a += tag.size() + 2;
    size_t b = x.find("</" + tag + ">", a); if (b == std::string::npos) return "";
    std::string v = x.substr(a, b - a); while (!v.empty() && isspace((unsigned char)v.back())) v.pop_back(); size_t i = 0; while (i < v.size() && isspace((unsigned char)v[i])) i++; return v.substr(i);
}
static bool find_router(Service &out) {
    SOCKET k = socket(AF_INET, SOCK_DGRAM, 0); if (k == INVALID_SOCKET) return false;
    limit(k, 500); sockaddr_in to = {}; to.sin_family = AF_INET; to.sin_port = htons(1900); inet_pton(AF_INET, "239.255.255.250", &to.sin_addr);
    const std::string ask = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\nST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n\r\n";
    for (int i = 0; i < 2; i++) sendto(k, ask.data(), (int)ask.size(), 0, (sockaddr *)&to, sizeof to);
    bool ok = false;
    for (int i = 0; i < 6 && !ok; i++) {
        char b[2048], ip[32] = ""; sockaddr_in a; int len = sizeof a, n = recvfrom(k, b, sizeof b, 0, (sockaddr *)&a, &len); if (n <= 0) continue;
        inet_ntop(AF_INET, &a.sin_addr, ip, sizeof ip); std::string t(b, n), low = t; for (auto &c : low) c = (char)tolower((unsigned char)c);
        size_t p = low.find("\r\nlocation:"); if (p == std::string::npos) continue;
        std::string u = t.substr(p + 11, t.find("\r\n", p + 11) - p - 11); u.erase(0, u.find_first_not_of(' ')); Service page;
        /* Only a page on the very device that answered. */
        if (!split_url(u, page) || page.host != ip) continue;
        std::string x = http(page, "GET " + page.path + " HTTP/1.0\r\nHost: " + page.host + ":" + std::to_string(page.port) + "\r\nConnection: close\r\n\r\n");
        for (size_t s = x.find("<service>"); s != std::string::npos && !ok; s = x.find("<service>", s + 9)) {
            std::string part = x.substr(s, x.find("</service>", s) - s), type = value("serviceType", part), control = value("controlURL", part); Service found = page;
            if ((type.find(":WANIPConnection:") == std::string::npos && type.find(":WANPPPConnection:") == std::string::npos) || type.find_first_of("<\"\r\n") != std::string::npos || control.empty() || control.find_first_of(" \r\n") != std::string::npos) continue;
            if (!control.compare(0, 7, "http://")) { if (!split_url(control, found) || found.host != page.host) continue; } else found.path = control[0] == '/' ? control : "/" + control;
            found.type = type; out = found; ok = true;
        }
    }
    closesocket(k); return ok;
}
static bool call(const Service &s, const std::string &action, const std::string &args) {
    std::string body = "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:" + action + " xmlns:u=\"" + s.type + "\">" + args + "</u:" + action + "></s:Body></s:Envelope>";
    return !http(s, "POST " + s.path + " HTTP/1.0\r\nHost: " + s.host + ":" + std::to_string(s.port) + "\r\nContent-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"" + s.type + "#" + action + "\"\r\nContent-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body).empty();
}
void RouterPort::start(uint16_t port, std::function<void(uint16_t)> on_open) {
    stop(); quit = false;
    thread = std::thread([this, port, on_open] {
        Service s; bool have = false; const std::string p = std::to_string(port), base = "<NewRemoteHost></NewRemoteHost><NewExternalPort>" + p + "</NewExternalPort><NewProtocol>UDP</NewProtocol>";
        std::unique_lock<std::mutex> g(lock);
        while (!quit) {
            g.unlock(); std::string me; bool ok = false;
            if (!have) have = find_router(s);
            if (have) {
                http(s, "HEAD / HTTP/1.0\r\n\r\n", &me); /* only to learn this PC's address towards the router */
                ok = !me.empty() && call(s, "AddPortMapping", base + "<NewInternalPort>" + p + "</NewInternalPort><NewInternalClient>" + me + "</NewInternalClient><NewEnabled>1</NewEnabled><NewPortMappingDescription>Shot Client</NewPortMappingDescription><NewLeaseDuration>3600</NewLeaseDuration>");
            }
            logf(ok ? "router: UDP port %d open for one hour, renewed while this runs" : have ? "router: it refused to open port %d" : "router: no UPnP router answered, port %d not opened", port);
            on_open(ok ? port : 0); g.lock();
            wake.wait_for(g, std::chrono::seconds(ok ? 1500 : 300), [this] { return quit; });
        }
        g.unlock(); if (have) call(s, "DeletePortMapping", base);
    });
}
void RouterPort::stop() { { std::lock_guard<std::mutex> g(lock); quit = true; } wake.notify_all(); if (thread.joinable()) thread.join(); }
