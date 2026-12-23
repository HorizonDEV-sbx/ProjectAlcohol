import AppKit

// Harmless stand-in for the game: an animated window that shows the keys it receives.
final class PatternView: NSView {
    var n = 0, keys: [String] = []
    override var acceptsFirstResponder: Bool { true }
    override func keyDown(with e: NSEvent) { keys.append("down \(e.keyCode)"); print("down", e.keyCode); fflush(stdout) }
    override func keyUp(with e: NSEvent) { keys.append("up \(e.keyCode)"); print("up", e.keyCode); fflush(stdout) }
    override func draw(_ r: NSRect) {
        for i in 0..<16 { NSColor(hue: CGFloat(i) / 16, saturation: 0.7, brightness: 0.8, alpha: 1).setFill(); NSRect(x: CGFloat((i * 80 + n * 4) % 1280) - 80, y: 0, width: 80, height: bounds.height).fill() }
        ("frame \(n)\n" + keys.suffix(6).joined(separator: "\n") as NSString).draw(at: NSPoint(x: 20, y: 20), withAttributes: [.font: NSFont.monospacedSystemFont(ofSize: 28, weight: .bold), .foregroundColor: NSColor.black])
    }
}
let app = NSApplication.shared
app.setActivationPolicy(.regular)
let w = NSWindow(contentRect: NSRect(x: 100, y: 100, width: 960, height: 544), styleMask: [.titled, .closable], backing: .buffered, defer: false)
let v = PatternView()
w.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
w.title = "DGR Test Pattern"; w.contentView = v; w.makeFirstResponder(v); w.makeKeyAndOrderFront(nil); w.orderFrontRegardless()
Timer.scheduledTimer(withTimeInterval: 1 / 60, repeats: true) { _ in v.n += 1; v.needsDisplay = true }
app.run()
