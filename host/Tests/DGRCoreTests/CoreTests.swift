import CryptoKit
import CDGR
import XCTest
@testable import DGRCore

final class CoreTests: XCTestCase {
    let psk = SymmetricKey(data: Data(repeating: 7, count: 32))

    func testHeaderRoundTripAndRejection() {
        let h = Header(type: .video, session: 0xDEADBEEF, sequence: 1 << 40)
        XCTAssertEqual(h.encoded.count, Wire.headerSize)
        XCTAssertEqual(Header(h.encoded), h)
        XCTAssertNil(Header(h.encoded.prefix(15)))
        var bad = h.encoded; bad[0] = 0
        XCTAssertNil(Header(bad))
        bad = h.encoded; bad[3] = 99
        XCTAssertNil(Header(bad))
    }

    func testSealDetectsTampering() {
        let h = Header(type: .input, session: 1, sequence: 5)
        let p = Crypto.seal(h, payload: Data("ciao".utf8), key: psk)
        XCTAssertEqual(Crypto.open(p, key: psk), Data("ciao".utf8))
        for i in 4..<p.count { var q = p; q[i] ^= 1; XCTAssertNil(Crypto.open(q, key: psk), "byte \(i)") }
        XCTAssertNil(Crypto.open(p, key: SymmetricKey(size: .bits256)))
        XCTAssertNil(Crypto.open(p.prefix(20), key: psk))
    }

    func testReplayWindow() {
        var w = ReplayWindow()
        XCTAssertTrue(w.accept(1)); XCTAssertFalse(w.accept(1)); XCTAssertTrue(w.accept(10)); XCTAssertTrue(w.accept(9))
        XCTAssertFalse(w.accept(9)); XCTAssertTrue(w.accept(500)); XCTAssertFalse(w.accept(10))
    }

    func frame(_ id: UInt32, key: Bool, size: Int = 3000) -> VideoFrame {
        VideoFrame(id: id, isKey: key, captureMicros: UInt64(id) * 10, data: Data((0..<size).map { UInt8(truncatingIfNeeded: $0 &* Int(id)) }))
    }

    func testFragmentsReassembleOutOfOrder() {
        let a = FrameAssembler(), f = frame(1, key: true)
        let parts = VideoFragments.split(f)
        XCTAssertEqual(parts.count, 3)
        XCTAssertNil(a.add(parts[2])); XCTAssertNil(a.add(parts[2])); XCTAssertNil(a.add(parts[0]))
        let out = a.add(parts[1])
        XCTAssertEqual(out?.data, f.data); XCTAssertEqual(out?.isKey, true); XCTAssertEqual(out?.captureMicros, 10)
    }

    func testLossWaitsForKeyframe() {
        let a = FrameAssembler()
        func feed(_ f: VideoFrame) -> VideoFrame? { VideoFragments.split(f).compactMap(a.add).first }
        XCTAssertNil(feed(frame(1, key: false))); XCTAssertTrue(a.needsKeyframe)
        XCTAssertNotNil(feed(frame(2, key: true))); XCTAssertNotNil(feed(frame(3, key: false)))
        XCTAssertNil(feed(frame(5, key: false))); XCTAssertTrue(a.needsKeyframe)
        XCTAssertNil(feed(frame(6, key: false))); XCTAssertNotNil(feed(frame(7, key: true))); XCTAssertFalse(a.needsKeyframe)
    }

    func testAssemblerIgnoresGarbage() {
        let a = FrameAssembler()
        for n in 0..<60 { XCTAssertNil(a.add(Data(repeating: 0xFF, count: n))) }
        XCTAssertNil(a.add(Data(count: 40)))
    }

    func testCaptureLeavesOutTheBlackBands() {
        XCTAssertEqual(WindowSource.visible(CGSize(width: 1710, height: 1112), width: 960, height: 544), CGRect(x: 0, y: 71, width: 1710, height: 969))
        XCTAssertEqual(WindowSource.visible(CGSize(width: 1920, height: 1080), width: 960, height: 544), CGRect(x: 0, y: 0, width: 1920, height: 1080))
    }
    func testPadRoundTrip() {
        let s = PadState(buttons: .init(rawValue: 0x811), leftX: -128, leftY: 127, rightX: 1, rightY: -1)
        XCTAssertEqual(PadState(s.encoded), s); XCTAssertNil(PadState(Data(count: 7)))
    }

    func testMapperTransitionsAndHysteresis() {
        var m = InputMapper(.standard)
        XCTAssertEqual(m.update(PadState(buttons: .init(rawValue: 16))), [.key("return", down: true)])
        XCTAssertEqual(m.update(PadState(buttons: .init(rawValue: 16))), [])
        XCTAssertEqual(m.update(PadState(leftX: 100)), [.key("return", down: false), .key("d", down: true)])
        XCTAssertEqual(m.update(PadState(leftX: 50)), [])
        XCTAssertEqual(m.update(PadState(leftX: -128)), [.key("d", down: false), .key("a", down: true)])
        XCTAssertEqual(m.releaseAll(), [.key("a", down: false)])
        XCTAssertEqual(m.mouseDelta(PadState(rightX: 10), seconds: 1).0, 0)
    }

    func testAchievementsReadFromSteamFiles() throws {
        func text(_ s: String) -> Data { Data(s.utf8) + [0] }
        func node(_ k: String, _ d: Data) -> Data { [0] + text(k) + d + [8] }
        func number(_ k: String, _ v: UInt32) -> Data { [2] + text(k) + withUnsafeBytes(of: v.littleEndian) { Data($0) } }
        func bits(_ n: Range<Int>) -> Data { node("bits", n.reversed().reduce(Data()) { $0 + node("\($1)", [1] + text("name") + text("A\($1)")) }) }
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true); defer { try? FileManager.default.removeItem(at: dir) }
        let steam = SteamAchievements(folder: dir)
        XCTAssertNil(steam.unlocked())
        // Statistics out of order, and one that is not made of achievements.
        try (node("4150720", node("stats", node("10", bits(0..<2)) + node("3", Data()) + node("1", bits(0..<32)))) + [8]).write(to: dir.appendingPathComponent("UserGameStatsSchema_4150720.bin"))
        let user = dir.appendingPathComponent("UserGameStats_7_4150720.bin")
        let good = node("cache", number("crc", 1) + node("1", number("data", 0x8000_0005)) + node("3", number("data", 9)) + node("10", number("data", 2))) + [8]
        try good.write(to: user)
        XCTAssertEqual(steam.unlocked(), 1 << 1 | 1 << 3 | 1 << 32 | 1 << 34)
        // Caught half written: the last answer stays.
        try good.prefix(30).write(to: user); XCTAssertEqual(steam.unlocked(), 1 << 1 | 1 << 3 | 1 << 32 | 1 << 34)
        for i in 0..<good.count { _ = KeyValues.parse(good.prefix(i)); var x = good; x[i] ^= 0xff; _ = KeyValues.parse(x) }
    }

    func testDefaultMappingUsesKnownKeys() {
        let m = InputMapping.standard
        for k in Array(m.buttons.values) + Array(m.leftStick.values) where k != "mouse1" { XCTAssertNotNil(KeyCodes.table[k], k) }
        XCTAssertEqual(Set(m.buttons.keys), Set(VitaButtons.named.map(\.0)))
    }

    func testOnlyTheLaunchersOwnQuestionIsAnswered() {
        let folder = #"C:\Program Files (x86)\Steam\steamapps\common\PUKEY_GODDESS_SHOT_TRICK\"#
        XCTAssertTrue(LauncherQuestion.matches(command: folder + "PUKEY_GODDESS_SHOT_TRICK.exe ", width: 276, height: 173))
        XCTAssertFalse(LauncherQuestion.matches(command: folder + #"PUKEY_GODDESS_SHOT_TRICK\Binaries\Win64\PUKEY_GODDESS_SHOT_TRICK-Win64-Shipping.exe"#, width: 276, height: 173))
        XCTAssertFalse(LauncherQuestion.matches(command: #"C:\Program Files (x86)\Steam\steam.exe"#, width: 276, height: 173))
        XCTAssertFalse(LauncherQuestion.matches(command: folder + "PUKEY_GODDESS_SHOT_TRICK.exe", width: 1710, height: 1112))
    }
    func testLauncherNeverRunsWhenDisabled() async {
        var c = HostConfig(); var ran = 0
        XCTAssertFalse(c.launchEnabled)
        c.launch = [LaunchStep(executable: "/usr/bin/true", arguments: [])]
        do { try await GameLauncher(c) { _ in ran += 1 }.launch(); XCTFail() } catch { XCTAssertEqual(error as? GameLauncher.Failure, .disabled) }
        XCTAssertEqual(ran, 0)
        c.launchEnabled = true
        try? await GameLauncher(c) { _ in ran += 1 }.launch()
        XCTAssertEqual(ran, 1)
        c.launch.append(LaunchStep(executable: "/no/such", arguments: []))
        do { try await GameLauncher(c) { _ in ran += 1 }.launch(); XCTFail() } catch { XCTAssertEqual(error as? GameLauncher.Failure, .missing("/no/such")) }
        XCTAssertEqual(ran, 1)
    }

    func testKeyFileIsPrivateAndStable() throws {
        let p = NSTemporaryDirectory() + UUID().uuidString
        defer { try? FileManager.default.removeItem(atPath: p) }
        let d = HostDirectory(p); try d.prepare()
        let k = try Data(contentsOf: d.keyURL); try d.prepare()
        XCTAssertEqual(try Data(contentsOf: d.keyURL), k); XCTAssertEqual(k.count, 32)
        XCTAssertEqual(try FileManager.default.attributesOfItem(atPath: d.keyURL.path)[.posixPermissions] as? Int, 0o600)
        XCTAssertFalse(try d.config().launchEnabled)
    }

    func server(_ port: UInt16, timeout: Double = 3) throws -> StreamServer {
        let s = try StreamServer(psk: psk, bind: Endpoint(host: "127.0.0.1", port: port)!, timeoutSeconds: timeout); s.start(); return s
    }

    func testConnectStreamInputGoodbye() throws {
        let s = try server(47701); defer { s.stop() }
        let c = try StreamClient(psk: psk, host: Endpoint(host: "127.0.0.1", port: 47701)!)
        let connected = expectation(description: "connect"), video = expectation(description: "video"), input = expectation(description: "input"), bye = expectation(description: "bye"), status = expectation(description: "status")
        let data = frame(3, key: true, size: 50_000).data
        s.onConnect = { connected.fulfill(); s.sendVideo(data, isKey: true, captureMicros: 1) }
        s.onInput = { if $0 == PadState(buttons: .init(rawValue: 1)) { input.fulfill() } }
        s.onDisconnect = { XCTAssertTrue($0); bye.fulfill() }
        c.onFrame = { XCTAssertEqual($0.data, data); video.fulfill() }
        c.onStatus = { XCTAssertEqual($0, .launching); XCTAssertEqual($1, "x"); status.fulfill() }
        s.sendStatus(.launching, "x") // sent before anyone is connected: must be replayed on connect
        c.start()
        wait(for: [connected, video, status], timeout: 3)
        c.send(PadState(buttons: .init(rawValue: 1)))
        wait(for: [input], timeout: 3)
        c.stop(); wait(for: [bye], timeout: 3)
    }

    func testWrongKeyIsIgnored() throws {
        let s = try server(47702); defer { s.stop() }
        let no = expectation(description: "no connection"); no.isInverted = true
        s.onConnect = { no.fulfill() }
        let c = try StreamClient(psk: SymmetricKey(size: .bits256), host: Endpoint(host: "127.0.0.1", port: 47702)!)
        c.start(); wait(for: [no], timeout: 0.8); c.stop()
    }

    func testReplayedHelloDoesNotConnect() throws {
        let s = try server(47703); defer { s.stop() }
        let no = expectation(description: "no connection"); no.isInverted = true
        s.onConnect = { no.fulfill() }
        let salt = Crypto.randomBytes(16), u = try UDPSocket(bind: nil)
        let hello = Crypto.seal(Header(type: .hello, session: 0, sequence: 0), prefix: salt, payload: Data([1]), key: Crypto.key(psk: psk, salt: salt, info: "dgr hello"))
        for _ in 0..<3 { u.send(hello, to: Endpoint(host: "127.0.0.1", port: 47703)!) }
        wait(for: [no], timeout: 0.6)
    }

    func testTimeoutReportsLostClient() throws {
        let s = try server(47704, timeout: 0.6); defer { s.stop() }
        let lost = expectation(description: "lost")
        s.onDisconnect = { XCTAssertFalse($0); lost.fulfill() }
        let c = try StreamClient(psk: psk, host: Endpoint(host: "127.0.0.1", port: 47704)!)
        c.onConnected = { DispatchQueue.global().async { c.stop(goodbye: false) } }
        c.start(); wait(for: [lost], timeout: 3)
    }

    /// The icon in the menu bar: the first press starts the game, the second only brings it to the front. Needs the test window and screen recording.
    @MainActor func testQuickStartOpensTheGameOnce() async throws {
        let pattern = Bundle(for: Self.self).bundleURL.deletingLastPathComponent().appendingPathComponent("dgr-testpattern").path
        try XCTSkipUnless(FileManager.default.isExecutableFile(atPath: pattern) && CGPreflightScreenCaptureAccess(), "no test window or no screen recording")
        let starts = FileManager.default.temporaryDirectory.appendingPathComponent("dgr-starts-\(UUID().uuidString)")
        var c = HostConfig(); c.windowTitleContains = "DGR Test Pattern"; c.launchEnabled = false // the icon works with automatic start off
        var step = LaunchStep(executable: "/bin/sh", arguments: ["-c", "echo $$ >> \"$0\"; exec \"$1\"", starts.path, pattern]); step.waitForWindow = "DGR Test Pattern"; c.launch = [step]
        func pids() -> [Int32] { ((try? String(contentsOf: starts, encoding: .utf8)) ?? "").split(separator: "\n").compactMap { Int32($0) } }
        defer { pids().forEach { kill($0, SIGTERM) }; try? FileManager.default.removeItem(at: starts) }
        let k = try HostController(config: c, server: StreamServer(psk: SymmetricKey(data: Data(count: 32)), bind: Endpoint(host: "127.0.0.1", port: 0)!), synthetic: false)
        let first = await k.startGame(), second = await k.startGame()
        XCTAssertTrue(first); XCTAssertTrue(second); XCTAssertEqual(pids().count, 1)
        c.launch = [LaunchStep(executable: "/nonexistent", arguments: [])]; c.windowTitleContains = "no such window \(UUID())"
        let missing = try await HostController(config: c, server: StreamServer(psk: SymmetricKey(data: Data(count: 32)), bind: Endpoint(host: "127.0.0.1", port: 0)!), synthetic: false).startGame()
        XCTAssertFalse(missing)
    }

    func testTextsForTheVitaFollowTheLanguage() {
        XCTAssertEqual(Language.all.map(\.code), ["en", "it", "es", "fr", "de", "pt"])
        defer { Language.choose(nil) }
        Language.choose("it"); XCTAssertEqual(received(tag(DGR_T_CLOSED)), "Il gioco è stato chiuso")
        Language.choose("xx"); XCTAssertEqual(received(tag(DGR_T_CLOSED)), "The game was closed")
        XCTAssertEqual(received("plain"), "plain"); XCTAssertEqual(received("#99999"), "")
    }
}
