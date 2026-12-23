import AppKit
import DGRCore
import SwiftUI

final class Delegate: NSObject, NSApplicationDelegate {
    static weak var model: Model?
    func applicationShouldTerminateAfterLastWindowClosed(_: NSApplication) -> Bool { true }
    func applicationShouldTerminate(_: NSApplication) -> NSApplication.TerminateReply {
        guard MainActor.assumeIsolated({ Self.model?.connected ?? false }) else { return .terminateNow }
        let a = NSAlert()
        a.messageText = "Interrompere lo streaming?"
        a.informativeText = "La Vita è collegata. Il gioco resta aperto sul Mac."
        a.addButton(withTitle: "Interrompi"); a.addButton(withTitle: "Annulla")
        return a.runModal() == .alertFirstButtonReturn ? .terminateNow : .terminateCancel
    }
    func applicationWillTerminate(_: Notification) { MainActor.assumeIsolated { Self.model?.stop() } }
}

struct StreamApp: App {
    @NSApplicationDelegateAdaptor(Delegate.self) var delegate
    @StateObject private var model = Model()
    var body: some Scene {
        Window("DGR Stream", id: "main") {
            MainView(model: model).onAppear { Delegate.model = model }
        }
        .windowResizability(.contentSize)
    }
}
StreamApp.main()
