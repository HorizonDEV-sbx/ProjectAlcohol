import Foundation

/// Asks the home router (UPnP) to pass one UDP port to this Mac. Only used when openRouterPort is true.
/// The opening lasts one hour and is renewed while the host runs, so it closes by itself.
public final class RouterPort {
    public static let multicast = Endpoint(host: "239.255.255.250", port: 1900)!
    private let port: UInt16, discovery: Endpoint, onOpen: (UInt16) -> Void
    private var control: (url: URL, service: String)?
    private var timer: DispatchSourceTimer?
    private let queue = DispatchQueue(label: "dgr.router")

    public init(port: UInt16, discovery: Endpoint = RouterPort.multicast, onOpen: @escaping (UInt16) -> Void) {
        self.port = port; self.discovery = discovery; self.onOpen = onOpen
    }

    public func start() {
        let t = DispatchSource.makeTimerSource(queue: queue)
        t.schedule(deadline: .now(), repeating: 1500)
        t.setEventHandler { [weak self] in self?.open() }
        t.resume(); timer = t
    }
    /// Closes the port. Waits for the router, at most a few seconds.
    public func stop() {
        timer?.cancel(); timer = nil
        queue.sync {
            guard let control else { return }
            _ = Self.call(control, "DeletePortMapping", [("NewRemoteHost", ""), ("NewExternalPort", "\(port)"), ("NewProtocol", "UDP")])
            self.control = nil
        }
    }

    private func open() {
        if control == nil { control = find() }
        guard let control, let me = Self.localAddress(towards: control.url.host ?? "") else { log("router: no UPnP router answered, port not opened"); return onOpen(0) }
        let ok = Self.call(control, "AddPortMapping", [("NewRemoteHost", ""), ("NewExternalPort", "\(port)"), ("NewProtocol", "UDP"), ("NewInternalPort", "\(port)"),
            ("NewInternalClient", me), ("NewEnabled", "1"), ("NewPortMappingDescription", "Shot Client"), ("NewLeaseDuration", "3600")])
        log(ok ? "router: UDP port \(port) open for one hour, renewed while this runs" : "router: it refused to open the port")
        if !ok { self.control = nil }
        onOpen(ok ? port : 0)
    }

    private func find() -> (url: URL, service: String)? {
        let fd = socket(AF_INET, SOCK_DGRAM, 0); guard fd >= 0 else { return nil }
        defer { close(fd) }
        var wait = timeval(tv_sec: 0, tv_usec: 500_000); setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, socklen_t(MemoryLayout<timeval>.size))
        let ask = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\nST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n\r\n"
        var to = discovery.addr
        for _ in 0..<2 { _ = withUnsafePointer(to: &to) { $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { sendto(fd, ask, ask.utf8.count, 0, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) } } }
        var buf = [UInt8](repeating: 0, count: 2048)
        for _ in 0..<6 {
            var a = sockaddr_in(), len = socklen_t(MemoryLayout<sockaddr_in>.size)
            let n = withUnsafeMutablePointer(to: &a) { $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { recvfrom(fd, &buf, buf.count, 0, $0, &len) } }
            guard n > 0 else { continue }
            let from = String(cString: inet_ntoa(a.sin_addr))
            // Only a page on the very device that answered.
            guard let line = String(decoding: buf[0..<n], as: UTF8.self).components(separatedBy: "\r\n").first(where: { $0.lowercased().hasPrefix("location:") }),
                  let page = URL(string: line.dropFirst(9).trimmingCharacters(in: .whitespaces)), page.scheme == "http", page.host == from,
                  let xml = Self.fetch(URLRequest(url: page)), let found = Self.service(in: xml, page: page) else { continue }
            return found
        }
        return nil
    }

    static func service(in xml: String, page: URL) -> (url: URL, service: String)? {
        func value(_ tag: String, _ s: String) -> String? {
            guard let a = s.range(of: "<\(tag)>"), let b = s.range(of: "</\(tag)>", range: a.upperBound..<s.endIndex) else { return nil }
            return s[a.upperBound..<b.lowerBound].trimmingCharacters(in: .whitespacesAndNewlines)
        }
        for part in xml.components(separatedBy: "<service>").dropFirst() {
            guard let type = value("serviceType", part), type.contains(":WANIPConnection:") || type.contains(":WANPPPConnection:"), !type.contains("<"), !type.contains("\""),
                  let path = value("controlURL", part), let url = URL(string: path, relativeTo: page)?.absoluteURL, url.host == page.host else { continue }
            return (url, type)
        }
        return nil
    }

    private static func call(_ c: (url: URL, service: String), _ action: String, _ args: [(String, String)]) -> Bool {
        var r = URLRequest(url: c.url); r.httpMethod = "POST"
        r.setValue("text/xml; charset=\"utf-8\"", forHTTPHeaderField: "Content-Type")
        r.setValue("\"\(c.service)#\(action)\"", forHTTPHeaderField: "SOAPAction")
        r.httpBody = Data(("<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body>"
            + "<u:\(action) xmlns:u=\"\(c.service)\">" + args.map { "<\($0.0)>\($0.1)</\($0.0)>" }.joined() + "</u:\(action)></s:Body></s:Envelope>").utf8)
        return fetch(r) != nil
    }
    private static func fetch(_ request: URLRequest) -> String? {
        var r = request; r.timeoutInterval = 4
        let done = DispatchSemaphore(value: 0); var out: String?
        URLSession(configuration: .ephemeral).dataTask(with: r) { d, resp, _ in
            if (resp as? HTTPURLResponse)?.statusCode == 200 { out = String(decoding: d ?? Data(), as: UTF8.self) }
            done.signal()
        }.resume()
        done.wait()
        return out
    }
    private static func localAddress(towards host: String) -> String? {
        guard var a = Endpoint(host: host, port: 9)?.addr else { return nil }
        let fd = socket(AF_INET, SOCK_DGRAM, 0); guard fd >= 0 else { return nil }
        defer { close(fd) }
        var len = socklen_t(MemoryLayout<sockaddr_in>.size)
        guard withUnsafePointer(to: &a, { $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { connect(fd, $0, len) } }) == 0,
              withUnsafeMutablePointer(to: &a, { $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { getsockname(fd, $0, &len) } }) == 0 else { return nil }
        return String(cString: inet_ntoa(a.sin_addr))
    }
}
