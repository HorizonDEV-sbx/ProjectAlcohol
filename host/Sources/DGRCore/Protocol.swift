import CryptoKit
import Foundation

/// Wire format shared with the Vita client. See docs/protocol.md. All integers are big endian.
public enum PacketType: UInt8 {
    case hello = 1, helloAck = 2, ping = 3, input = 4, requestKeyframe = 5, bye = 6
    case video = 16, audio = 17, status = 18, pong = 19, trophies = 20
}

public enum HostStatus: UInt8 {
    case launching = 1, waitingForWindow = 2, streaming = 3, launchDisabled = 4
    case missingPermission = 5, failed = 6
}

public enum Wire {
    public static let magic: UInt16 = 0x4447 // "DG"
    public static let version: UInt8 = 1
    public static let headerSize = 16
    public static let saltSize = 16
    public static let tagSize = 16
    public static let maxFragment = 1150
    public static let defaultPort: UInt16 = 47620
}

public extension Data {
    mutating func put<T: FixedWidthInteger>(_ v: T) {
        Swift.withUnsafeBytes(of: v.bigEndian) { append(contentsOf: $0) }
    }

    /// Bounds-checked big endian read at an offset relative to the start of the slice.
    func read<T: FixedWidthInteger>(_ type: T.Type, at offset: Int) -> T? {
        let size = MemoryLayout<T>.size
        guard offset >= 0, offset + size <= count else { return nil }
        var v: T = 0
        _ = Swift.withUnsafeMutableBytes(of: &v) { copyBytes(to: $0, from: (startIndex + offset)..<(startIndex + offset + size)) }
        return T(bigEndian: v)
    }
}

public struct Header: Equatable {
    public var type: PacketType
    public var session: UInt32
    public var sequence: UInt64

    public init(type: PacketType, session: UInt32, sequence: UInt64) {
        self.type = type; self.session = session; self.sequence = sequence
    }

    public var encoded: Data {
        var d = Data(capacity: Wire.headerSize)
        d.put(Wire.magic); d.put(Wire.version); d.put(type.rawValue); d.put(session); d.put(sequence)
        return d
    }

    public init?(_ d: Data) {
        guard d.read(UInt16.self, at: 0) == Wire.magic, d.read(UInt8.self, at: 2) == Wire.version,
              let raw = d.read(UInt8.self, at: 3), let t = PacketType(rawValue: raw),
              let s = d.read(UInt32.self, at: 4), let q = d.read(UInt64.self, at: 8) else { return nil }
        self.init(type: t, session: s, sequence: q)
    }
}

public enum Crypto {
    public static func key(psk: SymmetricKey, salt: Data, info: String) -> SymmetricKey {
        HKDF<SHA256>.deriveKey(inputKeyMaterial: psk, salt: salt, info: Data(info.utf8), outputByteCount: 32)
    }

    static func nonce(_ sequence: UInt64) -> ChaChaPoly.Nonce {
        var d = Data(count: 4); d.put(sequence)
        return try! ChaChaPoly.Nonce(data: d)
    }

    /// Returns header + prefix + ciphertext + tag. Header and prefix are authenticated.
    public static func seal(_ header: Header, prefix: Data = Data(), payload: Data, key: SymmetricKey) -> Data {
        let clear = header.encoded + prefix
        let box = try! ChaChaPoly.seal(payload, using: key, nonce: nonce(header.sequence), authenticating: clear)
        return clear + box.ciphertext + box.tag
    }

    public static func open(_ packet: Data, prefixSize: Int = 0, key: SymmetricKey) -> Data? {
        guard let h = Header(packet) else { return nil }
        let clearSize = Wire.headerSize + prefixSize
        guard packet.count >= clearSize + Wire.tagSize else { return nil }
        let clear = packet.prefix(clearSize)
        let body = packet.dropFirst(clearSize)
        guard let box = try? ChaChaPoly.SealedBox(nonce: nonce(h.sequence), ciphertext: body.dropLast(Wire.tagSize),
                                                  tag: body.suffix(Wire.tagSize)) else { return nil }
        return try? ChaChaPoly.open(box, using: key, authenticating: clear)
    }

    public static func randomBytes(_ n: Int) -> Data {
        SymmetricKey(size: .init(bitCount: n * 8)).withUnsafeBytes { Data($0) }
    }
}

public struct SessionKeys {
    public let clientToServer, serverToClient: SymmetricKey
    public init(psk: SymmetricKey, clientSalt: Data, serverSalt: Data) {
        let salt = clientSalt + serverSalt
        clientToServer = Crypto.key(psk: psk, salt: salt, info: "dgr c2s")
        serverToClient = Crypto.key(psk: psk, salt: salt, info: "dgr s2c")
    }
}

/// Rejects repeated or very old packet numbers (call only after authentication).
public struct ReplayWindow {
    private var highest: UInt64 = 0
    private var seen: UInt64 = 0
    public init() {}
    public mutating func accept(_ seq: UInt64) -> Bool {
        if seq > highest {
            let shift = seq - highest
            seen = shift >= 64 ? 1 : (seen << shift) | 1
            highest = seq
            return true
        }
        let age = highest - seq
        guard age < 64, seen & (1 << age) == 0 else { return false }
        seen |= 1 << age
        return true
    }
}

public struct VideoFrame {
    public var id: UInt32
    public var isKey: Bool
    public var captureMicros: UInt64
    public var data: Data
    public init(id: UInt32, isKey: Bool, captureMicros: UInt64, data: Data) {
        self.id = id; self.isKey = isKey; self.captureMicros = captureMicros; self.data = data
    }
}

/// Fragment payload: id u32, index u16, count u16, flags u8, 3 reserved, capture time u64, data.
public enum VideoFragments {
    public static let headerSize = 20

    public static func split(_ f: VideoFrame) -> [Data] {
        let count = max(1, (f.data.count + Wire.maxFragment - 1) / Wire.maxFragment)
        precondition(count <= Int(UInt16.max))
        return (0..<count).map { i in
            var d = Data(capacity: headerSize + Wire.maxFragment)
            d.put(f.id); d.put(UInt16(i)); d.put(UInt16(count)); d.put(UInt8(f.isKey ? 1 : 0))
            d.append(contentsOf: [0, 0, 0]); d.put(f.captureMicros)
            let from = f.data.startIndex + i * Wire.maxFragment
            d.append(f.data[from..<min(from + Wire.maxFragment, f.data.endIndex)])
            return d
        }
    }
}

/// Rebuilds frames. After a loss it discards everything until the next keyframe.
public final class FrameAssembler {
    private struct Partial { var parts: [Data?]; var missing: Int; var isKey: Bool; var time: UInt64 }
    private var partial: [UInt32: Partial] = [:]
    private var last: UInt32?
    public private(set) var needsKeyframe = true
    public init() {}

    public func add(_ d: Data) -> VideoFrame? {
        guard let id = d.read(UInt32.self, at: 0), let index = d.read(UInt16.self, at: 4),
              let count = d.read(UInt16.self, at: 6), let flags = d.read(UInt8.self, at: 8),
              let time = d.read(UInt64.self, at: 12), count > 0, count <= 2048, index < count else { return nil }
        if let last, id <= last { return nil }
        var p = partial[id] ?? Partial(parts: Array(repeating: nil, count: Int(count)), missing: Int(count),
                                       isKey: flags & 1 != 0, time: time)
        guard p.parts.count == Int(count), p.parts[Int(index)] == nil else { return nil }
        p.parts[Int(index)] = Data(d.dropFirst(VideoFragments.headerSize))
        p.missing -= 1
        partial[id] = p
        if partial.count > 8, let oldest = partial.keys.min() { partial[oldest] = nil }
        guard p.missing == 0 else { return nil }
        let contiguous = last.map { id == $0 + 1 } ?? false
        last = id
        partial = partial.filter { $0.key > id }
        if p.isKey { needsKeyframe = false } else if !contiguous { needsKeyframe = true }
        guard !needsKeyframe else { return nil }
        return VideoFrame(id: id, isKey: p.isKey, captureMicros: p.time, data: p.parts.reduce(into: Data()) { $0.append($1!) })
    }
}

public func nowMicros() -> UInt64 { clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000 }
