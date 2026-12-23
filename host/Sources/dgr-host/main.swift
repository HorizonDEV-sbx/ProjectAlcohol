import AppKit
import DGRCore

var args = Array(CommandLine.arguments.dropFirst())
func option(_ n: String) -> String? { guard let i = args.firstIndex(of: n), i + 1 < args.count else { return nil }; return args[i + 1] }
if args.contains("--help") {
    print("dgr-host [--dir folder] [--synthetic] [--bind ip] [--port n] [--title text] [--launch] [--internet] [--open-router-port] | --code | --new-code | --permissions | --request-permissions"); exit(0)
}
if args.contains("--permissions") || args.contains("--request-permissions") {
    if args.contains("--request-permissions") {
        CGRequestScreenCaptureAccess()
        _ = AXIsProcessTrustedWithOptions(["AXTrustedCheckOptionPrompt": true] as CFDictionary)
    }
    print("screen recording: \(CGPreflightScreenCaptureAccess())\naccessibility: \(AXIsProcessTrusted())"); exit(0)
}
if args.contains("--check-window") {
    // Exit code only: reports whether a capturable window with that title exists.
    let title = option("--title") ?? HostConfig().windowTitleContains
    Task { exit(((try? await WindowSource.find(titleContains: title)) ?? nil) == nil ? 1 : 0) }
    dispatchMain()
}
do {
    let dir = HostDirectory(option("--dir"))
    if args.contains("--new-code") { try dir.prepare(); try dir.newCode() } else { try dir.prepare() }
    if args.contains("--code") || args.contains("--new-code") {
        guard let code = dir.code() else { print("Questa chiave non ha un codice: creane uno con --new-code"); exit(1) }
        print("Codice da inserire sulla Vita: \(PairingCode.pretty(code))"); exit(0)
    }
    var c = try dir.config()
    if let b = option("--bind") { c.bind = b }
    if let p = option("--port").flatMap(UInt16.init) { c.port = p }
    if let t = option("--title") { c.windowTitleContains = t }
    if args.contains("--launch") { c.launchEnabled = true }
    if c.launch.isEmpty { c.launch = LaunchStep.sTranslator() ?? [] }
    guard let e = Endpoint(host: c.bind, port: c.port) else { throw NSError(domain: "DGR", code: 3, userInfo: [NSLocalizedDescriptionKey: "bad bind address"]) }
    let server = try StreamServer(psk: try dir.key(), bind: e)
    let synthetic = args.contains("--synthetic")
    // Top-level code runs on the main thread.
    let controller = MainActor.assumeIsolated {
        let k = HostController(config: c, server: server, synthetic: synthetic)
        k.start()
        return k
    }
    var routerPort: RouterPort?
    var awake: NSObjectProtocol?
    if args.contains("--internet") || c.internet == true {
        server.enableInternet(routers: ProcessInfo.processInfo.environment["DGR_ROUTERS"].map { $0.split(separator: " ").map(String.init) })
        log("internet: on")
        awake = ProcessInfo.processInfo.beginActivity(options: .idleSystemSleepDisabled, reason: "Waiting for the Vita")
        if args.contains("--open-router-port") || c.openRouterPort == true {
            // DGR_SSDP: a pretend router, for the tests.
            let test = ProcessInfo.processInfo.environment["DGR_SSDP"]?.split(separator: ":").map(String.init)
            let discovery = test.flatMap { $0.count == 2 ? Endpoint(host: $0[0], port: UInt16($0[1]) ?? 0) : nil }
            routerPort = RouterPort(port: c.port, discovery: discovery ?? RouterPort.multicast) { server.setRouterPort($0) }
            routerPort?.start()
        }
    }
    // Leaving with Ctrl+C or kill also closes the router's port.
    let signals = [SIGINT, SIGTERM].map { n in
        signal(n, SIG_IGN)
        let s = DispatchSource.makeSignalSource(signal: n, queue: .main)
        s.setEventHandler { routerPort?.stop(); exit(0) }
        s.resume(); return s
    }
    log("listening on \(c.bind):\(c.port), launch \(c.launchEnabled ? "enabled" : "disabled")")
    let app = NSApplication.shared
    app.setActivationPolicy(.accessory)
    withExtendedLifetime((controller, signals, awake)) { app.run() }
} catch { log("fatal: \(error.localizedDescription)"); exit(1) }
