import AppKit
import CDGR
import DGRCore
import SwiftUI

final class Delegate: NSObject, NSApplicationDelegate {
    static weak var model: Model?
    /// With the icon in the menu bar the program goes on without its window.
    func applicationShouldTerminateAfterLastWindowClosed(_: NSApplication) -> Bool { !MainActor.assumeIsolated { Self.model?.quickIcon ?? false } }
    func applicationShouldTerminate(_: NSApplication) -> NSApplication.TerminateReply {
        guard MainActor.assumeIsolated({ Self.model?.connected ?? false }) else { return .terminateNow }
        let a = NSAlert()
        a.messageText = tr(DGR_T_STOP_ASK)
        a.informativeText = tr(DGR_T_STOP_HELP)
        a.addButton(withTitle: tr(DGR_T_STOP)); a.addButton(withTitle: tr(DGR_T_CANCEL))
        return a.runModal() == .alertFirstButtonReturn ? .terminateNow : .terminateCancel
    }
    func applicationWillTerminate(_: Notification) { MainActor.assumeIsolated { Self.model?.stop() } }
}

struct QuickMenu: View {
    @ObservedObject var model: Model
    @Environment(\.openWindow) private var openWindow
    var body: some View {
        Button(tr(DGR_T_START_GAME)) { model.startGame() }.disabled(model.starting || model.config.launch.isEmpty)
        if model.connected { Text(tr(DGR_T_S_CONNECTED)) }
        Divider()
        Button(tr(DGR_T_OPEN_APP)) { openWindow(id: "main"); NSApp.activate(ignoringOtherApps: true) }
        Button(tr(DGR_T_QUIT_APP)) { NSApp.terminate(nil) }
    }
}

struct StreamApp: App {
    @NSApplicationDelegateAdaptor(Delegate.self) var delegate
    @StateObject private var model = Model()
    var body: some Scene {
        Window("Shot Client", id: "main") {
            MainView(model: model).onAppear { Delegate.model = model }
        }
        .windowResizability(.contentSize)
        MenuBarExtra(isInserted: Binding(get: { model.quickIcon }, set: { v in if v != model.quickIcon { model.changeLook { $0.quickIcon = v } } })) {
            QuickMenu(model: model)
        } label: { Image(systemName: model.connected ? "gamecontroller.fill" : "gamecontroller").accessibilityLabel("Shot Client") }
    }
}
StreamApp.main()
