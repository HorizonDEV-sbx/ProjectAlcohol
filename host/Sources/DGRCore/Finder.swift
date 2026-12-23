import CDGR
import CryptoKit
import Foundation

public enum InternetReach { case searching, ready, needsRouterPort, offline }

/// Makes the host findable on the internet by the paired Vita only: see vita/src/core/finder.h. Runs on the server's queue.
final class Finder {
    private var core = dgr_finder()
    private let socket: UDPSocket
    private let queue: DispatchQueue
    private let routers: [String]
    private let onReach: (InternetReach) -> Void
    private var resolving = false, lastResolve: UInt64 = 0
    private var knocked: [String: UInt64] = [:]
    private var announced = false, warned = false

    init(psk: SymmetricKey, socket: UDPSocket, queue: DispatchQueue, routers: [String]?, onReach: @escaping (InternetReach) -> Void) {
        self.onReach = onReach; self.socket = socket; self.queue = queue
        self.routers = routers ?? String(cString: dgr_default_routers).split(separator: " ").map(String.init)
        let callbacks = dgr_find_callbacks(user: Unmanaged.passUnretained(self).toOpaque(), send: { user, to, data, len in
            Unmanaged<Finder>.fromOpaque(user!).takeUnretainedValue().socket.send(Data(bytes: data!, count: len), to: Endpoint(to))
        }, found: { user, peer in Unmanaged<Finder>.fromOpaque(user!).takeUnretainedValue().knock(peer) })
        let key = psk.withUnsafeBytes { [UInt8]($0) }
        dgr_finder_init(&core, key, Int32(DGR_ROLE_HOST), [UInt8](Crypto.randomBytes(20)), routers == nil ? 0 : 1, callbacks)
    }

    /// An empty packet towards the address where the Vita says it is, so that our router lets its packets in.
    private func knock(_ peer: dgr_addr) {
        let now = nowMicros(), name = "\(peer.ip):\(peer.port)"
        knocked = knocked.filter { now - $0.value < 60_000_000 }
        // Anybody can write addresses in the DHT: a few small packets at most, never a flood.
        guard knocked[name].map({ now - $0 > 3_000_000 }) ?? (knocked.count < 16) else { return }
        knocked[name] = now
        socket.send(Data([0x44, 0x47, Wire.version, 0] + [UInt8](repeating: 0, count: 12)), to: Endpoint(peer))
    }

    func setPort(_ p: UInt16) { dgr_finder_set_port(&core, p) }

    func tick(look: Bool) {
        let now = nowMicros()
        if dgr_finder_needs_bootstrap(&core) == 1, !resolving, lastResolve == 0 || now - lastResolve > 10_000_000 { resolve() }
        dgr_finder_tick(&core, now, look ? 1 : 0)
        if !announced, core.announced >= 3 { announced = true; onReach(warned ? .needsRouterPort : .ready); log("internet: ready, the paired Vita can find this Mac") }
        if !warned, dgr_finder_symmetric(&core) == 1 {
            warned = true; onReach(.needsRouterPort); log("internet: this router changes port for every destination; the router port must be open (openRouterPort)")
        }
    }

    func packet(_ d: Data, _ from: Endpoint) -> Bool {
        let bytes = [UInt8](d)
        return dgr_finder_packet(&core, from.core, bytes, bytes.count, nowMicros()) == 1
    }

    private func resolve() {
        resolving = true; lastResolve = nowMicros()
        let routers = self.routers
        DispatchQueue.global().async { [weak self] in
            let found: [dgr_addr] = routers.compactMap {
                let p = $0.split(separator: ":")
                guard p.count == 2, let port = UInt16(p[1]), let h = gethostbyname(String(p[0])), h.pointee.h_addrtype == AF_INET, let a = h.pointee.h_addr_list[0] else { return nil }
                var ip: UInt32 = 0; memcpy(&ip, a, 4)
                return dgr_addr(ip: ip, port: port)
            }
            self?.queue.async {
                guard let self else { return }
                self.resolving = false
                if found.isEmpty { self.onReach(.offline); log("internet: no connection, trying again") }
                for a in found { dgr_finder_bootstrap(&self.core, a) }
            }
        }
    }
}

extension Endpoint {
    init(_ a: dgr_addr) {
        var s = sockaddr_in(); s.sin_len = UInt8(MemoryLayout<sockaddr_in>.size); s.sin_family = sa_family_t(AF_INET)
        s.sin_port = a.port.bigEndian; s.sin_addr.s_addr = a.ip
        self.init(s)
    }
    var core: dgr_addr { dgr_addr(ip: addr.sin_addr.s_addr, port: UInt16(bigEndian: addr.sin_port)) }
}

/// The code typed once on the Vita.
public enum PairingCode {
    public static func make() -> String {
        var c = [CChar](repeating: 0, count: Int(DGR_CODE_LEN) + 1)
        dgr_code_make([UInt8](Crypto.randomBytes(15)), &c)
        return String(cString: c)
    }
    /// The code in its plain form, or nil if it is wrong.
    public static func parse(_ text: String) -> String? {
        var c = [CChar](repeating: 0, count: Int(DGR_CODE_LEN) + 1)
        return dgr_code_parse(text, &c) == 0 ? String(cString: c) : nil
    }
    public static func key(_ code: String) -> Data {
        var k = [UInt8](repeating: 0, count: 32)
        dgr_code_key(code, &k)
        return Data(k)
    }
    public static func pretty(_ code: String) -> String {
        stride(from: 0, to: code.count, by: 4).map { String(code.dropFirst($0).prefix(4)) }.joined(separator: "-")
    }
}
