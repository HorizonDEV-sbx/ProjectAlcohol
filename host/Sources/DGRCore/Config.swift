import CryptoKit
import Foundation

public struct LaunchStep: Codable {
    public var executable: String
    public var arguments: [String]
    public var environment: [String: String]?
    public var waitSecondsAfter: Double?
    /// Wait until a window with exactly this title is open (at most waitLimitSeconds, 90 when missing) before waitSecondsAfter.
    public var waitForWindow: String?
    public var waitLimitSeconds: Double?

    /// Opens Steam as installed by STranslator, then asks it for the game. nil if STranslator is not there.
    public static func sTranslator(home: URL = FileManager.default.homeDirectoryForCurrentUser) -> [LaunchStep]? {
        let app = home.appendingPathComponent("Applications/STranslator/.ambiente/SteamWindows.app").path, shared = app + "/Contents/SharedSupport"
        guard FileManager.default.isExecutableFile(atPath: shared + "/wine/bin/wine") else { return nil }
        // The synchronisation settings must match those of the Wine server that STranslator starts.
        return [LaunchStep(executable: "/usr/bin/open", arguments: ["-g", app], waitSecondsAfter: 6, waitForWindow: "Steam"),
                LaunchStep(executable: shared + "/wine/bin/wine", arguments: ["C:\\Program Files (x86)\\Steam\\steam.exe", "-applaunch", "4150720"],
                           environment: ["WINEPREFIX": shared + "/prefix", "WINEMSYNC": "1", "WINEESYNC": "1", "WINEDEBUG": "-all"])]
    }
}

public struct HostConfig: Codable {
    public var bind = "0.0.0.0"
    public var port = Wire.defaultPort
    public var width = 960
    public var height = 544
    public var fps = 60
    public var bitrateKbps = 5000
    public var windowTitleContains = "Drunken Goddess Reflux"
    /// Safety switch: the host never starts the game while this is false.
    public var launchEnabled = false
    public var launch: [LaunchStep] = []
    public var launchTimeoutSeconds = 180.0
    public var reconnectGraceSeconds = 300.0
    public var input = InputMapping.standard
    /// Optional, off when missing. internet: the paired Vita can find this Mac from anywhere, through the public BitTorrent DHT.
    public var internet: Bool?
    /// openRouterPort: also asks the router (UPnP) for the port, for networks where a direct connection fails otherwise.
    public var openRouterPort: Bool?
    /// keepUnlocked: the app keeps the screen on, so the Mac does not lock itself while it waits for the Vita.
    public var keepUnlocked: Bool?
    /// steamStatsFolder: where Steam keeps the achievements (appcache/stats), when not in STranslator.
    public var steamStatsFolder: String?
    /// language: en, it, es, fr, de, pt. English when missing.
    public var language: String?
    /// quickIcon: an icon in the menu bar that starts the game. On when missing.
    public var quickIcon: Bool?
    public init() {}
}

public struct HostDirectory {
    public let url: URL
    public init(_ path: String?) {
        url = path.map { URL(fileURLWithPath: $0) } ?? FileManager.default.homeDirectoryForCurrentUser
            .appendingPathComponent("Library/Application Support/DGRStream")
    }
    public var configURL: URL { url.appendingPathComponent("config.json") }
    public var keyURL: URL { url.appendingPathComponent("pairing.key") }
    public var codeURL: URL { url.appendingPathComponent("pairing.code") }

    public func prepare() throws {
        try FileManager.default.createDirectory(at: url, withIntermediateDirectories: true, attributes: [.posixPermissions: 0o700])
        if !FileManager.default.fileExists(atPath: configURL.path) {
            try save(HostConfig())
        }
        if !FileManager.default.fileExists(atPath: keyURL.path) {
            try newCode()
        }
    }
    /// Makes a new code and its key. A Vita paired with the old one can no longer connect.
    @discardableResult public func newCode() throws -> String {
        let code = PairingCode.make()
        for (u, d) in [(codeURL, Data((code + "\n").utf8)), (keyURL, PairingCode.key(code))] {
            try d.write(to: u, options: .atomic)
            try FileManager.default.setAttributes([.posixPermissions: 0o600], ofItemAtPath: u.path)
        }
        return code
    }
    /// nil if the key was made without a code (older versions).
    public func code() -> String? {
        guard let t = try? String(contentsOf: codeURL, encoding: .utf8), let c = PairingCode.parse(t), PairingCode.key(c) == (try? Data(contentsOf: keyURL)) else { return nil }
        return c
    }
    public func save(_ c: HostConfig) throws {
        let e = JSONEncoder(); e.outputFormatting = [.prettyPrinted, .sortedKeys, .withoutEscapingSlashes]
        try e.encode(c).write(to: configURL, options: .atomic)
    }
    public func config() throws -> HostConfig { try JSONDecoder().decode(HostConfig.self, from: Data(contentsOf: configURL)) }
    public func key() throws -> SymmetricKey {
        let d = try Data(contentsOf: keyURL)
        guard d.count == 32 else { throw NSError(domain: "DGR", code: 1, userInfo: [NSLocalizedDescriptionKey: "pairing.key must be 32 bytes"]) }
        return SymmetricKey(data: d)
    }
}
