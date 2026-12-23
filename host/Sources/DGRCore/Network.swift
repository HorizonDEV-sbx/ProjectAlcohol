import CryptoKit
import Foundation

public struct Endpoint: Equatable {
    var addr: sockaddr_in
    public init(_ a: sockaddr_in) { addr = a }
    public init?(host: String, port: UInt16) {
        var a = sockaddr_in(); a.sin_len = UInt8(MemoryLayout<sockaddr_in>.size); a.sin_family = sa_family_t(AF_INET); a.sin_port = port.bigEndian
        guard inet_pton(AF_INET, host, &a.sin_addr) == 1 else { return nil }
        addr = a
    }
    public static func == (l: Endpoint, r: Endpoint) -> Bool { l.addr.sin_port == r.addr.sin_port && l.addr.sin_addr.s_addr == r.addr.sin_addr.s_addr }
}

public final class UDPSocket {
    private let fd: Int32
    private var source: DispatchSourceRead?

    public init(bind endpoint: Endpoint?) throws {
        fd = socket(AF_INET, SOCK_DGRAM, 0)
        guard fd >= 0 else { throw POSIXError(.init(rawValue: errno) ?? .EIO) }
        var size: Int32 = 2 << 20
        setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &size, 4); setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &size, 4)
        _ = fcntl(fd, F_SETFL, O_NONBLOCK)
        if var a = endpoint?.addr {
            let r = withUnsafePointer(to: &a) { $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { Darwin.bind(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) } }
            guard r == 0 else { let e = errno; close(fd); throw POSIXError(.init(rawValue: e) ?? .EIO) }
        }
    }

    public func receive(on queue: DispatchQueue, _ handler: @escaping (Data, Endpoint) -> Void) {
        let s = DispatchSource.makeReadSource(fileDescriptor: fd, queue: queue)
        let fd = self.fd
        var buf = [UInt8](repeating: 0, count: 2048)
        s.setEventHandler {
            while true {
                var a = sockaddr_in(); var len = socklen_t(MemoryLayout<sockaddr_in>.size)
                let n = withUnsafeMutablePointer(to: &a) { $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { recvfrom(fd, &buf, 2048, 0, $0, &len) } }
                guard n > 0 else { return }
                handler(Data(buf[0..<n]), Endpoint(a))
            }
        }
        s.setCancelHandler { close(fd) }
        s.resume(); source = s
    }

    public func send(_ d: Data, to e: Endpoint) {
        var a = e.addr
        _ = d.withUnsafeBytes { p in withUnsafePointer(to: &a) { $0.withMemoryRebound(to: sockaddr.self, capacity: 1) { sendto(fd, p.baseAddress, p.count, 0, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) } } }
    }
    public func stop() { source?.cancel(); source = nil }
}

/// One authenticated client at a time. Every callback runs on `queue`.
public final class StreamServer {
    private struct Session { let id: UInt32; let keys: SessionKeys; let clientSalt: Data; let ack: Data; var peer: Endpoint; var replay = ReplayWindow(); var seq: UInt64 = 0; var lastSeen = nowMicros() }
    private let psk: SymmetricKey
    private let socket: UDPSocket
    public let queue = DispatchQueue(label: "dgr.net", qos: .userInteractive)
    private var pending: [Session] = []
    private var active: Session?
    private var timer: DispatchSourceTimer?
    private var frameID: UInt32 = 0
    private var lastStatus: (HostStatus, String)?
    private let timeout: UInt64
    private var finder: Finder?

    public var onConnect: () -> Void = {}
    /// true when the client said goodbye, false when it timed out.
    public var onDisconnect: (Bool) -> Void = { _ in }
    public var onInput: (PadState) -> Void = { _ in }
    public var onKeyframeRequest: () -> Void = {}
    /// How this Mac can be reached from outside. Runs on `queue`.
    public var onReach: (InternetReach) -> Void = { _ in }

    public init(psk: SymmetricKey, bind: Endpoint, timeoutSeconds: Double = 3) throws {
        self.psk = psk; socket = try UDPSocket(bind: bind); timeout = UInt64(timeoutSeconds * 1e6)
    }

    public func start() {
        socket.receive(on: queue) { [weak self] in self?.handle($0, $1) }
        let t = DispatchSource.makeTimerSource(queue: queue)
        t.schedule(deadline: .now() + 0.25, repeating: 0.25)
        t.setEventHandler { [weak self] in
            guard let self else { return }
            self.finder?.tick(look: self.active == nil)
            guard let a = self.active, nowMicros() - a.lastSeen > self.timeout else { return }
            self.active = nil; self.onDisconnect(false)
        }
        t.resume(); timer = t
    }
    public func stop() { queue.sync { timer?.cancel(); finder = nil; socket.stop(); active = nil } }

    /// Lets the paired Vita find this host on the internet. routers: other first DHT nodes, for the tests.
    public func enableInternet(routers: [String]? = nil) { queue.async { [self] in finder = Finder(psk: psk, socket: socket, queue: queue, routers: routers) { [weak self] in self?.onReach($0) } } }
    /// Port opened on the router, 0 if none.
    public func setRouterPort(_ p: UInt16) { queue.async { self.finder?.setPort(p) } }

    private func handle(_ d: Data, _ from: Endpoint) {
        if let finder, finder.packet(d, from) { return }
        guard let h = Header(d) else { return }
        if h.type == .hello { return hello(d, from) }
        if active?.id == h.session, let key = active?.keys.clientToServer, let body = Crypto.open(d, key: key) {
            guard active!.replay.accept(h.sequence) else { return }
            active!.peer = from; active!.lastSeen = nowMicros()
            return dispatch(h, body)
        }
        // A session becomes active only after the client proves it derived the keys, so replayed hellos do nothing.
        if let i = pending.firstIndex(where: { $0.id == h.session }), let body = Crypto.open(d, key: pending[i].keys.clientToServer) {
            var s = pending.remove(at: i)
            _ = s.replay.accept(h.sequence); s.peer = from; s.lastSeen = nowMicros()
            let replacing = active != nil
            active = s; pending.removeAll()
            if replacing { onInput(PadState()) }
            onConnect()
            if let (c, t) = lastStatus { transmitStatus(c, t) }
            dispatch(h, body)
        }
    }

    private func hello(_ d: Data, _ from: Endpoint) {
        guard d.count >= Wire.headerSize + Wire.saltSize + Wire.tagSize else { return }
        let salt = Data(d.dropFirst(Wire.headerSize).prefix(Wire.saltSize))
        guard Crypto.open(d, prefixSize: Wire.saltSize, key: Crypto.key(psk: psk, salt: salt, info: "dgr hello")) != nil else { return }
        if let a = active, a.clientSalt == salt { return }
        if let p = pending.first(where: { $0.clientSalt == salt }) { return socket.send(p.ack, to: from) }
        let serverSalt = Crypto.randomBytes(Wire.saltSize)
        let id = UInt32.random(in: 1...UInt32.max)
        let ack = Crypto.seal(Header(type: .helloAck, session: id, sequence: 0), prefix: serverSalt, payload: Data([Wire.version]),
                              key: Crypto.key(psk: psk, salt: salt + serverSalt, info: "dgr ack"))
        if pending.count >= 8 { pending.removeFirst() }
        pending.append(Session(id: id, keys: SessionKeys(psk: psk, clientSalt: salt, serverSalt: serverSalt), clientSalt: salt, ack: ack, peer: from))
        socket.send(ack, to: from)
    }

    private func dispatch(_ h: Header, _ body: Data) {
        switch h.type {
        case .ping: transmit(.pong, body)
        case .input:
            // Snapshots can arrive out of order: only the newest one counts.
            if let s = PadState(body), h.sequence >= lastInput || lastInputSession != h.session { lastInput = h.sequence; lastInputSession = h.session; onInput(s) }
        case .requestKeyframe: onKeyframeRequest()
        case .bye: active = nil; onDisconnect(true)
        default: break
        }
    }
    private var lastInput: UInt64 = 0
    private var lastInputSession: UInt32 = 0

    private func transmit(_ t: PacketType, _ payload: Data) {
        guard active != nil else { return }
        active!.seq += 1
        let a = active!
        socket.send(Crypto.seal(Header(type: t, session: a.id, sequence: a.seq), payload: payload, key: a.keys.serverToClient), to: a.peer)
    }
    private func transmitStatus(_ c: HostStatus, _ t: String) { transmit(.status, Data([c.rawValue]) + Data(t.utf8.prefix(512))) }

    public var hasClient: Bool { queue.sync { active != nil } }
    public func sendVideo(_ data: Data, isKey: Bool, captureMicros: UInt64) {
        queue.async { [self] in
            guard active != nil else { return }
            frameID += 1
            for f in VideoFragments.split(VideoFrame(id: frameID, isKey: isKey, captureMicros: captureMicros, data: data)) { transmit(.video, f) }
        }
    }
    public func sendAudio(_ d: Data) { queue.async { self.transmit(.audio, d) } }
    /// Bit n: trophy n unlocked. Repeated by the caller, so a lost packet does not matter.
    public func sendTrophies(_ mask: UInt64) { queue.async { var d = Data(); d.put(mask); self.transmit(.trophies, d) } }
    public func sendStatus(_ c: HostStatus, _ t: String) { queue.async { self.lastStatus = (c, t); self.transmitStatus(c, t) } }
}

/// Reference client, used by tests and by dgr-testclient. The Vita client mirrors this logic in C.
public final class StreamClient {
    private let psk: SymmetricKey, host: Endpoint, socket: UDPSocket
    public let queue = DispatchQueue(label: "dgr.client", qos: .userInteractive)
    private let salt = Crypto.randomBytes(Wire.saltSize)
    private var id: UInt32 = 0, seq: UInt64 = 0, keys: SessionKeys?
    private var timer: DispatchSourceTimer?
    private let assembler = FrameAssembler()
    private var lastRequest: UInt64 = 0
    public var dropRate = 0.0
    public var onFrame: (VideoFrame) -> Void = { _ in }
    public var onAudio: (Data) -> Void = { _ in }
    public var onStatus: (HostStatus, String) -> Void = { _, _ in }
    public var onTrophies: (UInt64) -> Void = { _ in }
    public var onConnected: () -> Void = {}
    public private(set) var keyframeRequests = 0

    public init(psk: SymmetricKey, host: Endpoint) throws { self.psk = psk; self.host = host; socket = try UDPSocket(bind: nil) }

    public func start() {
        socket.send(helloPacket(), to: host) // binds an ephemeral port before we listen
        socket.receive(on: queue) { [weak self] d, _ in self?.handle(d) }
        let t = DispatchSource.makeTimerSource(queue: queue)
        t.schedule(deadline: .now() + 0.2, repeating: 0.2)
        t.setEventHandler { [weak self] in
            guard let self else { return }
            if self.keys == nil { self.socket.send(self.helloPacket(), to: self.host) } else { self.transmit(.ping, Data()) }
        }
        t.resume(); timer = t
    }
    private func helloPacket() -> Data {
        Crypto.seal(Header(type: .hello, session: 0, sequence: 0), prefix: salt, payload: Data([Wire.version]),
                    key: Crypto.key(psk: psk, salt: salt, info: "dgr hello"))
    }
    private func transmit(_ t: PacketType, _ p: Data) {
        guard let keys else { return }
        seq += 1
        socket.send(Crypto.seal(Header(type: t, session: id, sequence: seq), payload: p, key: keys.clientToServer), to: host)
    }
    private func handle(_ d: Data) {
        guard let h = Header(d) else { return }
        if h.type == .helloAck, keys == nil, d.count >= Wire.headerSize + Wire.saltSize + Wire.tagSize {
            let s = Data(d.dropFirst(Wire.headerSize).prefix(Wire.saltSize))
            guard Crypto.open(d, prefixSize: Wire.saltSize, key: Crypto.key(psk: psk, salt: salt + s, info: "dgr ack")) != nil else { return }
            keys = SessionKeys(psk: psk, clientSalt: salt, serverSalt: s); id = h.session
            transmit(.ping, Data()); onConnected()
            return
        }
        if h.type == .video, dropRate > 0, Double.random(in: 0..<1) < dropRate { return }
        guard let keys, h.session == id, let body = Crypto.open(d, key: keys.serverToClient) else { return }
        switch h.type {
        case .video:
            if let f = assembler.add(body) { onFrame(f) }
            if assembler.needsKeyframe, nowMicros() - lastRequest > 100_000 { lastRequest = nowMicros(); keyframeRequests += 1; transmit(.requestKeyframe, Data()) }
        case .audio: onAudio(body)
        case .trophies: if let m = body.read(UInt64.self, at: 0) { onTrophies(m) }
        case .status: if let c = body.first.flatMap(HostStatus.init) { onStatus(c, String(decoding: body.dropFirst(), as: UTF8.self)) }
        default: break
        }
    }
    public func send(_ s: PadState) { queue.async { self.transmit(.input, s.encoded) } }
    public func stop(goodbye: Bool = true) { queue.sync { if goodbye { transmit(.bye, Data()) }; timer?.cancel(); socket.stop() } }
}
