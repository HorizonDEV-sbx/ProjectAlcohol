import AppKit
import CDGR
import DGRCore

/// Runs the host while the app is open and tells the window what is going on.
@MainActor final class Model: ObservableObject {
    @Published var connected = false
    @Published var status: HostStatus?
    @Published var statusText = ""
    @Published var reach = InternetReach.searching
    @Published var routerOpen: Bool?
    @Published var error: String?
    @Published var code: String?
    @Published var canRecord = false
    @Published var canControl = false
    @Published var starting = false
    @Published var askedRecording = false
    @Published var config = HostConfig()
    @Published var paired = UserDefaults.standard.bool(forKey: "paired")

    let synthetic: Bool
    private let directory: HostDirectory
    private var server: StreamServer?, controller: HostController?, router: RouterPort?
    private var awake: NSObjectProtocol?, timer: Timer?

    init() {
        // For the tests: --dir folder, --synthetic (generated pictures instead of the game).
        let a = CommandLine.arguments
        directory = HostDirectory(a.firstIndex(of: "--dir").flatMap { $0 + 1 < a.count ? a[$0 + 1] : nil })
        synthetic = a.contains("--synthetic")
        try? directory.prepare(); logToFile(directory.url.appendingPathComponent("log.txt"))
        checkPermissions()
        timer = Timer.scheduledTimer(withTimeInterval: 2, repeats: true) { [weak self] _ in MainActor.assumeIsolated { self?.checkPermissions() } }
        start()
        askLocalNetwork()
    }

    func start() {
        stop(); error = nil; reach = .searching; routerOpen = nil
        do {
            try directory.prepare()
            code = directory.code()
            var c = try directory.config()
            if c.launch.isEmpty, let steps = LaunchStep.sTranslator() { c.launch = steps }
            config = c; Language.choose(c.language)
            if let awake { ProcessInfo.processInfo.endActivity(awake) }
            awake = ProcessInfo.processInfo.beginActivity(options: c.keepUnlocked == true ? [.idleSystemSleepDisabled, .idleDisplaySleepDisabled] : .idleSystemSleepDisabled, reason: "Waiting for the Vita")
            guard let e = Endpoint(host: c.bind, port: c.port) else { throw NSError(domain: "DGR", code: 3, userInfo: [NSLocalizedDescriptionKey: tr(DGR_T_E_ADDRESS)]) }
            let s = try StreamServer(psk: try directory.key(), bind: e)
            let k = HostController(config: c, server: s, synthetic: synthetic)
            k.onChange = { [weak self] in self?.changed($0, $1, $2) }
            // A late answer from a server already replaced must not count.
            s.onReach = { [weak self, weak s] r in DispatchQueue.main.async { MainActor.assumeIsolated { if let self, let s, self.server === s { self.reach = r } } } }
            server = s; controller = k
            k.start()
            s.enableInternet(routers: ProcessInfo.processInfo.environment["DGR_ROUTERS"].map { $0.split(separator: " ").map(String.init) })
            if c.openRouterPort == true {
                let r = RouterPort(port: c.port) { [weak self, weak s] p in
                    s?.setRouterPort(p)
                    DispatchQueue.main.async { MainActor.assumeIsolated { if let self, let s, self.server === s { self.routerOpen = p != 0 } } }
                }
                router = r; r.start()
            }
            log("app: listening on \(c.port), launch \(c.launchEnabled ? "enabled" : "disabled")")
        } catch let e as POSIXError where e.code == .EADDRINUSE {
            error = tr(DGR_T_E_BUSY)
        } catch { self.error = error.localizedDescription }
        if let error { log("app: \(error)") }
    }

    func stop() {
        controller?.stop(); controller = nil; server = nil
        router?.stop(); router = nil
        connected = false; status = nil
    }

    private func changed(_ c: Bool, _ s: HostStatus?, _ t: String) {
        connected = c; status = s; statusText = t
        if c, !paired { paired = true; UserDefaults.standard.set(true, forKey: "paired") }
    }

    /// Saves one setting and starts again with it.
    func change(_ edit: (inout HostConfig) -> Void) {
        do { var c = config; edit(&c); try directory.save(c); start() } catch { self.error = error.localizedDescription }
    }

    /// The same, for what the streaming does not depend on.
    func changeLook(_ edit: (inout HostConfig) -> Void) {
        do { var c = config; edit(&c); try directory.save(c); Language.choose(c.language); config = c } catch { self.error = error.localizedDescription }
    }
    var quickIcon: Bool { config.quickIcon ?? true }

    func startGame() {
        guard let controller, !starting else { return }
        starting = true
        Task { let ok = await controller.startGame(); starting = false; if !ok { alert(tr(DGR_T_NOT_STARTED)) } }
    }
    private func alert(_ text: String) { NSApp.activate(ignoringOtherApps: true); let a = NSAlert(); a.messageText = text; a.runModal() }

    func newCode() {
        do {
            stop(); try directory.newCode()
            paired = false; UserDefaults.standard.set(false, forKey: "paired")
            start()
        } catch { self.error = error.localizedDescription }
    }

    private func checkPermissions() {
        let r = CGPreflightScreenCaptureAccess(), a = AXIsProcessTrusted()
        if r != canRecord { canRecord = r }
        if a != canControl { canControl = a }
    }
    func askRecording() { askedRecording = true; if !CGRequestScreenCaptureAccess() { open("Privacy_ScreenCapture") } }
    func askControl() { _ = AXIsProcessTrustedWithOptions(["AXTrustedCheckOptionPrompt": true] as CFDictionary) }
    private func open(_ pane: String) { NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.preference.security?\(pane)")!) }

    func reopen() {
        let p = Process(); p.executableURL = URL(fileURLWithPath: "/bin/sh")
        p.arguments = ["-c", "while kill -0 \"$1\" 2>/dev/null; do sleep 0.2; done; exec open \"$2\"", "sh", "\(getpid())", Bundle.main.bundlePath]
        try? p.run(); NSApp.terminate(nil)
    }

    /// One empty packet to the local network, so that macOS asks for its permission now and not when the Vita calls.
    private func askLocalNetwork() {
        guard let s = try? UDPSocket(bind: nil), let e = Endpoint(host: "239.255.255.250", port: 9) else { return }
        s.send(Data([0]), to: e)
        s.receive(on: .main) { _, _ in }
        DispatchQueue.main.asyncAfter(deadline: .now() + 1) { s.stop() }
    }
}
