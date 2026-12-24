import AppKit
import CDGR
import CoreVideo
import Foundation

public protocol InputSink: AnyObject {
    func perform(_ a: InputAction)
    func moveMouse(dx: Double, dy: Double)
}

/// Sends keys only while the target application is in front, so nothing is ever typed into another app.
public final class SystemInputSink: InputSink {
    private let pid: pid_t
    private let source = CGEventSource(stateID: .hidSystemState)
    public init(pid: pid_t) { self.pid = pid }
    private var allowed: Bool { NSWorkspace.shared.frontmostApplication?.processIdentifier == pid }

    public func perform(_ a: InputAction) {
        switch a {
        case let .key(name, down):
            // Releases always go through, otherwise a key could stay stuck after a focus change.
            guard let code = KeyCodes.table[name], allowed || !down else { return }
            CGEvent(keyboardEventSource: source, virtualKey: code, keyDown: down)?.post(tap: .cghidEventTap)
        case let .mouseButton(down):
            guard allowed || !down, let p = CGEvent(source: nil)?.location else { return }
            CGEvent(mouseEventSource: source, mouseType: down ? .leftMouseDown : .leftMouseUp, mouseCursorPosition: p, mouseButton: .left)?.post(tap: .cghidEventTap)
        }
    }
    public func moveMouse(dx: Double, dy: Double) {
        guard allowed, let p = CGEvent(source: nil)?.location else { return }
        let b = CGDisplayBounds(CGMainDisplayID())
        let q = CGPoint(x: min(max(p.x + dx, b.minX), b.maxX - 1), y: min(max(p.y + dy, b.minY), b.maxY - 1))
        let e = CGEvent(mouseEventSource: source, mouseType: .mouseMoved, mouseCursorPosition: q, mouseButton: .left)
        e?.setIntegerValueField(.mouseEventDeltaX, value: Int64(dx.rounded())); e?.setIntegerValueField(.mouseEventDeltaY, value: Int64(dy.rounded()))
        e?.post(tap: .cghidEventTap)
    }
}

/// Brings a program to the front. macOS ignores the plain request when another program is in use; with the Accessibility permission it obeys.
@MainActor func bringToFront(_ pid: pid_t) {
    guard let a = NSRunningApplication(processIdentifier: pid), !a.isActive else { return }
    if NSApp?.isActive == true { NSApp.yieldActivation(to: a) }
    a.activate()
    if AXIsProcessTrusted() { AXUIElementSetAttributeValue(AXUIElementCreateApplication(pid), kAXFrontmostAttribute as CFString, kCFBooleanTrue) }
}

/// With the Mac locked there is neither a picture nor a way to press keys.
func screenIsLocked() -> Bool { (CGSessionCopyCurrentDictionary() as? [String: Any])?["CGSSessionScreenIsLocked"] as? Bool ?? false }

/// Under Wine the game's own launcher asks at every start whether to install Visual C++, although it is there already: with nobody
/// at the Mac the game would never open. Presses the button already selected (Yes), once per start and only in that window.
enum LauncherQuestion {
    static let launcher = "PUKEY_GODDESS_SHOT_TRICK.exe"
    static func matches(command: String, width: Double, height: Double) -> Bool {
        command.contains("\\" + launcher) && width < 600 && height < 400
    }
    static func find() -> pid_t? {
        for w in CGWindowListCopyWindowInfo([.optionOnScreenOnly], kCGNullWindowID) as? [[String: Any]] ?? [] {
            guard w[kCGWindowOwnerName as String] as? String == "wine", w[kCGWindowLayer as String] as? Int == 0, let pid = w[kCGWindowOwnerPID as String] as? pid_t,
                  let b = w[kCGWindowBounds as String] as? [String: Double], let width = b["Width"], let height = b["Height"] else { continue }
            if matches(command: command(pid), width: width, height: height) { return pid }
        }
        return nil
    }
    @MainActor static func confirm(_ pid: pid_t) async -> Bool {
        bringToFront(pid)
        try? await Task.sleep(nanoseconds: 700_000_000)
        guard NSWorkspace.shared.frontmostApplication?.processIdentifier == pid else { return false }
        let k = SystemInputSink(pid: pid)
        k.perform(.key("return", down: true)); try? await Task.sleep(nanoseconds: 60_000_000); k.perform(.key("return", down: false))
        log("answered the launcher's question"); return true
    }
    private static func command(_ pid: pid_t) -> String {
        let p = Process(), out = Pipe()
        p.executableURL = URL(fileURLWithPath: "/bin/ps"); p.arguments = ["-ww", "-o", "command=", "-p", "\(pid)"]; p.standardOutput = out
        guard (try? p.run()) != nil else { return "" }
        return String(decoding: out.fileHandleForReading.readDataToEndOfFile(), as: UTF8.self)
    }
}

/// Runs the configured steps. Refuses to do anything unless launchEnabled is true.
public struct GameLauncher {
    public enum Failure: Error, Equatable { case disabled, notConfigured, missing(String) }
    let config: HostConfig
    var run: (LaunchStep) throws -> Void = GameLauncher.spawn
    public init(_ c: HostConfig) { config = c }
    init(_ c: HostConfig, run: @escaping (LaunchStep) throws -> Void) { config = c; self.run = run }

    public func launch() async throws {
        guard config.launchEnabled else { throw Failure.disabled }
        guard !config.launch.isEmpty else { throw Failure.notConfigured }
        for s in config.launch where !FileManager.default.isExecutableFile(atPath: s.executable) { throw Failure.missing(s.executable) }
        for s in config.launch {
            try Task.checkCancellation()
            try run(s)
            if let title = s.waitForWindow {
                let end = Date().addingTimeInterval(s.waitLimitSeconds ?? 90)
                while Date() < end, !Self.windowExists(title) { try await Task.sleep(nanoseconds: 500_000_000) }
            }
            if let w = s.waitSecondsAfter { try await Task.sleep(nanoseconds: UInt64(w * 1e9)) }
        }
    }
    private static func windowExists(_ title: String) -> Bool {
        let all = CGWindowListCopyWindowInfo([.optionAll], kCGNullWindowID) as? [[String: Any]] ?? []
        return all.contains { ($0[kCGWindowName as String] as? String)?.trimmingCharacters(in: .whitespaces) == title }
    }
    private static func spawn(_ s: LaunchStep) throws {
        let p = Process(); p.executableURL = URL(fileURLWithPath: s.executable); p.arguments = s.arguments
        p.environment = ProcessInfo.processInfo.environment.merging(s.environment ?? [:]) { $1 }
        p.standardOutput = FileHandle.nullDevice; p.standardError = FileHandle.nullDevice
        try p.run()
    }
}

/// Connection -> find or launch the game -> stream -> close. State is confined to the main actor.
@MainActor public final class HostController {
    private let config: HostConfig, server: StreamServer, synthetic: Bool
    private var source: FrameSource?, sink: InputSink?, pid: pid_t?
    private var pipeline: Pipeline?
    private var quick: Task<Void, Never>?
    private var startTask: Task<Void, Never>?, graceTask: Task<Void, Never>?
    private var mapper: InputMapper, pad = PadState(), mouseTimer: Timer?
    private var activity: NSObjectProtocol?
    private let achievements: SteamAchievements, steamQueue = DispatchQueue(label: "dgr.steam", qos: .utility)
    private var trophyTimer: DispatchSourceTimer?
    private var connected = false, launched = false, lastFront: UInt64 = 0
    /// For a window: whether the Vita is connected, and the last thing told to it (nil when nothing is going on).
    public var onChange: (_ connected: Bool, _ status: HostStatus?, _ text: String) -> Void = { _, _, _ in }
    private func report(_ s: HostStatus, _ t: String) { server.sendStatus(s, t); onChange(connected, s, received(t)) }

    public init(config: HostConfig, server: StreamServer, synthetic: Bool) {
        self.config = config; self.server = server; self.synthetic = synthetic; mapper = InputMapper(config.input)
        achievements = SteamAchievements(config: config)
    }

    public func start() {
        // A serial hop to the main queue keeps the order of events.
        server.onConnect = { [weak self] in DispatchQueue.main.async { MainActor.assumeIsolated { self?.connect() } } }
        server.onDisconnect = { [weak self] bye in DispatchQueue.main.async { MainActor.assumeIsolated { self?.disconnect(bye) } } }
        server.onInput = { [weak self] s in DispatchQueue.main.async { MainActor.assumeIsolated { self?.input(s) } } }
        server.onKeyframeRequest = { [weak self] in DispatchQueue.main.async { MainActor.assumeIsolated { self?.pipeline?.keyframe() } } }
        server.start()
        // The whole list every two seconds: a Vita that connects gets the ones already unlocked, then each new one.
        let t = DispatchSource.makeTimerSource(queue: steamQueue)
        t.schedule(deadline: .now() + 2, repeating: 2)
        t.setEventHandler { [achievements, server] in if server.hasClient, let m = achievements.unlocked() { server.sendTrophies(m) } }
        t.resume(); trophyTimer = t
    }
    /// Stops everything and frees the port. The game stays open.
    public func stop() { startTask?.cancel(); quick?.cancel(); graceTask?.cancel(); trophyTimer?.cancel(); trophyTimer = nil; connected = false; release(); finish(closeGame: false); server.stop() }

    private func connect() {
        log("client connected"); connected = true; graceTask?.cancel()
        onChange(true, pipeline == nil ? nil : .streaming, "")
        if activity == nil { activity = ProcessInfo.processInfo.beginActivity(options: [.idleSystemSleepDisabled, .idleDisplaySleepDisabled, .latencyCritical], reason: "Streaming") }
        if pipeline != nil { pipeline?.keyframe(); return }
        guard startTask == nil else { return }
        startTask = Task { await self.begin(); self.startTask = nil }
    }

    private func begin() async {
        do {
            if synthetic { return try await stream(SyntheticSource(width: config.width, height: config.height, fps: config.fps), pid: nil) }
            guard CGPreflightScreenCaptureAccess() else { return report(.missingPermission, tag(DGR_T_NO_RECORDING)) }
            if screenIsLocked() {
                log("the Mac is locked"); report(.waitingForWindow, tag(DGR_T_LOCKED))
                while screenIsLocked(), connected { try await Task.sleep(nanoseconds: 1_000_000_000) }
                guard connected else { return }
            }
            var window = try await WindowSource.find(titleContains: config.windowTitleContains)
            if window == nil {
                if config.launchEnabled { report(.launching, "") }
                if let quick { await quick.value } // already starting from the icon
                do { if try await WindowSource.find(titleContains: config.windowTitleContains) == nil { try await GameLauncher(config).launch(); launched = true } } catch GameLauncher.Failure.disabled {
                    log("game window not found and launch is disabled"); report(.launchDisabled, tag(DGR_T_OPEN_IT))
                }
                // Started from here: it must appear in time. Opened by hand: wait as long as the Vita does.
                if launched { report(.waitingForWindow, "") }
                let end = launched ? Date().addingTimeInterval(config.launchTimeoutSeconds) : .distantFuture
                var asked = false, answered = false
                while window == nil, Date() < end, connected {
                    try await Task.sleep(nanoseconds: 500_000_000)
                    if launched, !answered, let q = LauncherQuestion.find() {
                        if AXIsProcessTrusted() { answered = await LauncherQuestion.confirm(q) }
                        else if !asked { asked = true; report(.waitingForWindow, tag(DGR_T_QUESTION)) }
                    }
                    window = try await WindowSource.find(titleContains: config.windowTitleContains)
                }
            }
            guard connected else { return }
            guard let window else { return report(.failed, tag(DGR_T_TIMEOUT)) }
            let s = WindowSource(window: window, width: config.width, height: config.height, fps: config.fps)
            try await stream(s, pid: s.processID)
        } catch is CancellationError {
        } catch { log("start failed: \(error)"); report(.failed, error.localizedDescription) }
    }

    /// The icon in the menu bar: brings the game to the front, or starts it. It stays open when the Vita leaves. false if it did not work.
    public func startGame() async -> Bool {
        if let pid { bringToFront(pid); return true }
        if let quick { await quick.value; return true }
        if startTask != nil { return true } // the Vita is already starting it
        if let w = try? await WindowSource.find(titleContains: config.windowTitleContains), let p = w.owningApplication?.processID { bringToFront(p); return true }
        var c = config; c.launchEnabled = true
        var ok = true
        let task = Task { [c] in
            do {
                log("starting the game from the icon"); try await GameLauncher(c).launch()
                // The launcher may ask its question here too.
                let end = Date().addingTimeInterval(60)
                while Date() < end, (try? await WindowSource.find(titleContains: c.windowTitleContains)) ?? nil == nil {
                    if let q = LauncherQuestion.find(), AXIsProcessTrusted(), await LauncherQuestion.confirm(q) { break }
                    try await Task.sleep(nanoseconds: 500_000_000)
                }
            } catch { log("not started: \(error)"); ok = false }
        }
        quick = task; await task.value; quick = nil
        return ok
    }

    private func stream(_ s: FrameSource, pid: pid_t?) async throws {
        let p = try Pipeline(config: config, server: server)
        s.onVideo = { p.video($0, $1) }
        s.onAudio = { p.audio($0, $1) }
        s.onEnd = { [weak self] why in DispatchQueue.main.async { MainActor.assumeIsolated { self?.sourceEnded(why) } } }
        try await s.start()
        source = s; pipeline = p; self.pid = pid
        if let pid {
            bringToFront(pid)
            if AXIsProcessTrusted() { sink = SystemInputSink(pid: pid) } else { log("Accessibility permission missing: input disabled") }
        } else { sink = LoggingSink() }
        report(.streaming, "")
        mouseTimer = Timer.scheduledTimer(withTimeInterval: 1 / 120, repeats: true) { [weak self] _ in MainActor.assumeIsolated { self?.mouseTick() } }
        if !connected { disconnect(false) }
        log("streaming")
    }

    private func input(_ s: PadState) {
        // The permission may arrive while the game is already on the Vita.
        if sink == nil, let pid, AXIsProcessTrusted() { sink = SystemInputSink(pid: pid) }
        // Something else came to the front (a notice, another program): the player far away has no other way to get the game back.
        if let pid, sink != nil, s.buttons.rawValue & ~pad.buttons.rawValue != 0, nowMicros() - lastFront > 2_000_000,
           NSWorkspace.shared.frontmostApplication?.processIdentifier != pid { lastFront = nowMicros(); log("bringing the game to the front"); bringToFront(pid) }
        pad = s; for a in mapper.update(s) { sink?.perform(a) }
    }
    private func mouseTick() { let (x, y) = mapper.mouseDelta(pad, seconds: 1 / 120); if x != 0 || y != 0 { sink?.moveMouse(dx: x, dy: y) } }
    private func release() { for a in mapper.releaseAll() { sink?.perform(a) }; pad = PadState() }

    private func disconnect(_ goodbye: Bool) {
        log(goodbye ? "client closed the app" : "client lost"); connected = false; release(); onChange(false, nil, "")
        graceTask?.cancel()
        if goodbye { return finish(closeGame: true) }
        graceTask = Task { [grace = config.reconnectGraceSeconds] in
            try? await Task.sleep(nanoseconds: UInt64(grace * 1e9))
            if !Task.isCancelled { log("no reconnection"); self.finish(closeGame: true) }
        }
    }
    private func sourceEnded(_ why: String) { log("source ended: \(why)"); release(); launched = false; report(.failed, tag(DGR_T_CLOSED)); finish(closeGame: false) }

    private func finish(closeGame: Bool) {
        source?.stop(); pipeline?.stop(); mouseTimer?.invalidate()
        // Only a game started from here is closed: one opened by hand stays open.
        // A polite quit request, never a forced kill: the game keeps the chance to save.
        if closeGame, launched, let pid { NSRunningApplication(processIdentifier: pid)?.terminate() }
        source = nil; pipeline = nil; sink = nil; pid = nil; mouseTimer = nil; if closeGame { launched = false }
        if let activity { ProcessInfo.processInfo.endActivity(activity) }; activity = nil
    }
}

final class LoggingSink: InputSink {
    func perform(_ a: InputAction) { log("input \(a)") }
    func moveMouse(dx: Double, dy: Double) {}
}

/// Encoders plus a repeater: a still screen produces no new captures, but a new client still needs a picture.
final class Pipeline {
    private let encoder: VideoEncoder, audioEncoder: AudioEncoder
    private let queue = DispatchQueue(label: "dgr.encode", qos: .userInteractive)
    private var last: CVPixelBuffer?, lastTime: UInt64 = 0
    private let timer: DispatchSourceTimer

    init(config c: HostConfig, server: StreamServer) throws {
        encoder = try VideoEncoder(width: c.width, height: c.height, fps: c.fps, bitrateKbps: c.bitrateKbps)
        audioEncoder = try AudioEncoder()
        timer = DispatchSource.makeTimerSource(queue: queue)
        encoder.onOutput = { [weak server] in server?.sendVideo($0, isKey: $1, captureMicros: $2) }
        audioEncoder.onPacket = { [weak server] in server?.sendAudio($0) }
        timer.schedule(deadline: .now() + 0.05, repeating: 0.05)
        timer.setEventHandler { [weak self] in self?.repeatIfStill() }
        timer.resume()
    }
    private func repeatIfStill() {
        guard let last, nowMicros() - lastTime > 100_000 else { return }
        lastTime = nowMicros(); encoder.encode(last, captureMicros: lastTime)
    }
    func video(_ b: CVPixelBuffer, _ t: UInt64) { queue.async { self.last = b; self.lastTime = t; self.encoder.encode(b, captureMicros: t) } }
    func audio(_ l: UnsafeBufferPointer<Float>, _ r: UnsafeBufferPointer<Float>) { audioEncoder.append(left: l, right: r) }
    func keyframe() { encoder.requestKeyframe() }
    func stop() { timer.cancel(); queue.sync { last = nil } }
}
