import Foundation

/// Reads from Steam's own files which achievements of the game are unlocked. Never writes there.
public final class SteamAchievements {
    static let app = 4150720
    private let folder: URL
    private var order: [(stat: String, bit: Int)] = []
    private var lastFile: (URL, Date)?, lastMask: UInt64?

    public init(folder: URL) { self.folder = folder }
    public convenience init(config: HostConfig) {
        self.init(folder: config.steamStatsFolder.map { URL(fileURLWithPath: $0) } ?? FileManager.default.homeDirectoryForCurrentUser
            .appendingPathComponent("Applications/STranslator/.ambiente/SteamWindows.app/Contents/drive_c/Program Files (x86)/Steam/appcache/stats"))
    }

    /// Bit n = trophy n of the Vita package (tools/make_trophies.py numbers them the same way). Bit 0, the platinum, is never set:
    /// the console gives it by itself. nil if Steam has nothing yet.
    public func unlocked() -> UInt64? {
        if order.isEmpty { order = readOrder() }
        guard !order.isEmpty else { return nil }
        // One file for each Steam account used on this Mac: the last one written is the one playing.
        let files = (try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: nil)) ?? []
        let mine = files.filter { $0.lastPathComponent.hasPrefix("UserGameStats_") && $0.lastPathComponent.hasSuffix("_\(Self.app).bin") }
            .compactMap { u in (try? FileManager.default.attributesOfItem(atPath: u.path)[.modificationDate] as? Date).map { (u, $0) } }.max { $0.1 < $1.1 }
        guard let mine else { return nil }
        if let l = lastFile, l == mine { return lastMask }
        // A file caught while Steam writes it does not parse: keep the last answer and try again.
        guard let d = try? Data(contentsOf: mine.0), let root = KeyValues.parse(d), let cache = root["cache"] as? [String: Any] else { return lastMask }
        var m: UInt64 = 0
        for (i, a) in order.enumerated() where i < 63 {
            if let s = cache[a.stat] as? [String: Any], let v = s["data"] as? UInt32, v >> UInt32(a.bit) & 1 == 1 { m |= 1 << UInt64(i + 1) }
        }
        lastFile = mine; lastMask = m
        return m
    }

    private func readOrder() -> [(stat: String, bit: Int)] {
        guard let d = try? Data(contentsOf: folder.appendingPathComponent("UserGameStatsSchema_\(Self.app).bin")), let root = KeyValues.parse(d),
              let stats = (root["\(Self.app)"] as? [String: Any])?["stats"] as? [String: Any] else { return [] }
        return stats.compactMap { k, v in ((v as? [String: Any])?["bits"] as? [String: Any]).map { (k, $0) } }
            .sorted { (Int($0.0) ?? 0) < (Int($1.0) ?? 0) }
            .flatMap { k, bits in bits.keys.compactMap(Int.init).filter { (0..<32).contains($0) }.sorted().map { (k, $0) } }
    }
}

/// Valve's binary KeyValues. nil for anything damaged.
enum KeyValues {
    static func parse(_ d: Data) -> [String: Any]? { var i = 0; return node([UInt8](d), &i, 0) }
    private static func text(_ d: [UInt8], _ i: inout Int) -> String? {
        guard let e = d[min(i, d.count)...].firstIndex(of: 0) else { return nil }
        defer { i = e + 1 }
        return String(decoding: d[i..<e], as: UTF8.self)
    }
    private static func node(_ d: [UInt8], _ i: inout Int, _ depth: Int) -> [String: Any]? {
        var o: [String: Any] = [:]
        while i < d.count, depth < 16 {
            let t = d[i]; i += 1
            if t == 8 { return o }
            guard let k = text(d, &i) else { return nil }
            switch t {
            case 0: guard let v = node(d, &i, depth + 1) else { return nil }; o[k] = v
            case 1: guard let v = text(d, &i) else { return nil }; o[k] = v
            case 2, 3, 4, 6:
                guard i + 4 <= d.count else { return nil }
                o[k] = (0..<4).reduce(UInt32(0)) { $0 | UInt32(d[i + $1]) << UInt32(8 * $1) }; i += 4
            case 7, 10: guard i + 8 <= d.count else { return nil }; i += 8
            default: return nil
            }
        }
        return nil
    }
}
