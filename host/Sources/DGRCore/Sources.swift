import AppKit
import AVFoundation
import CoreVideo
import ScreenCaptureKit

public protocol FrameSource: AnyObject {
    var onVideo: (CVPixelBuffer, UInt64) -> Void { get set }
    var onAudio: (UnsafeBufferPointer<Float>, UnsafeBufferPointer<Float>) -> Void { get set }
    /// Called when the source ends by itself (window closed, permission revoked).
    var onEnd: (String) -> Void { get set }
    func start() async throws
    func stop()
}

/// Moving bars and a tone generated in memory: exercises the whole pipeline without any window.
public final class SyntheticSource: FrameSource {
    public var onVideo: (CVPixelBuffer, UInt64) -> Void = { _, _ in }
    public var onAudio: (UnsafeBufferPointer<Float>, UnsafeBufferPointer<Float>) -> Void = { _, _ in }
    public var onEnd: (String) -> Void = { _ in }
    private let w: Int, h: Int, fps: Int
    private var timer: DispatchSourceTimer?
    private var pool: CVPixelBufferPool?
    private var n = 0, phase = 0

    public init(width: Int, height: Int, fps: Int) { w = width; h = height; self.fps = fps }
    public func start() async throws {
        let a = [kCVPixelBufferWidthKey: w, kCVPixelBufferHeightKey: h, kCVPixelBufferPixelFormatTypeKey: kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
                 kCVPixelBufferIOSurfacePropertiesKey: [:] as CFDictionary] as CFDictionary
        CVPixelBufferPoolCreate(nil, nil, a, &pool)
        let t = DispatchSource.makeTimerSource(flags: .strict, queue: DispatchQueue(label: "dgr.synthetic", qos: .userInteractive))
        t.schedule(deadline: .now(), repeating: .nanoseconds(1_000_000_000 / fps), leeway: .microseconds(200))
        t.setEventHandler { [weak self] in self?.tick() }
        t.resume(); timer = t
    }
    public func stop() { timer?.cancel(); timer = nil }
    private func tick() {
        var b: CVPixelBuffer?
        guard let pool, CVPixelBufferPoolCreatePixelBuffer(nil, pool, &b) == 0, let b else { return }
        CVPixelBufferLockBaseAddress(b, [])
        let y = CVPixelBufferGetBaseAddressOfPlane(b, 0)!.assumingMemoryBound(to: UInt8.self), ys = CVPixelBufferGetBytesPerRowOfPlane(b, 0)
        let c = CVPixelBufferGetBaseAddressOfPlane(b, 1)!.assumingMemoryBound(to: UInt8.self), cs = CVPixelBufferGetBytesPerRowOfPlane(b, 1)
        for r in 0..<h { for x in 0..<w { y[r * ys + x] = UInt8(40 + ((x + n * 6) / 60 % 8) * 24) } }
        for r in 0..<h / 2 { for x in 0..<w / 2 { c[r * cs + 2 * x] = UInt8(64 + r * 128 / (h / 2)); c[r * cs + 2 * x + 1] = UInt8(64 + x * 128 / (w / 2)) } }
        CVPixelBufferUnlockBaseAddress(b, [])
        n += 1
        onVideo(b, nowMicros())
        let count = 48_000 / fps
        let s = (0..<count).map { i in 0.1 * sin(Float(phase + i) * 2 * .pi * 440 / 48_000) }
        phase = (phase + count) % 48_000
        s.withUnsafeBufferPointer { onAudio($0, $0) }
    }
}

/// Captures one window only (never the desktop) plus the audio of its application.
public final class WindowSource: NSObject, FrameSource, SCStreamOutput, SCStreamDelegate {
    public var onVideo: (CVPixelBuffer, UInt64) -> Void = { _, _ in }
    public var onAudio: (UnsafeBufferPointer<Float>, UnsafeBufferPointer<Float>) -> Void = { _, _ in }
    public var onEnd: (String) -> Void = { _ in }
    private let window: SCWindow, width: Int, height: Int, fps: Int
    private var stream: SCStream?, sizeTimer: DispatchSourceTimer?
    private let queue = DispatchQueue(label: "dgr.capture", qos: .userInteractive)
    public var processID: pid_t? { window.owningApplication?.processID }

    public init(window: SCWindow, width: Int, height: Int, fps: Int) { self.window = window; self.width = width; self.height = height; self.fps = fps }

    public static func find(titleContains: String) async throws -> SCWindow? {
        // Include windows on other Spaces: the game may open behind a full screen app.
        let c = try await SCShareableContent.excludingDesktopWindows(true, onScreenWindowsOnly: false)
        // The Vita emulator shows the same name in its title: never mistake it for the game.
        let named = c.windows.filter { ($0.title ?? "").localizedCaseInsensitiveContains(titleContains) && $0.frame.width >= 300 && $0.frame.height >= 200
            && !($0.owningApplication?.applicationName.contains("Vita3K") ?? false) }
        let exact = named.filter { $0.title!.trimmingCharacters(in: .whitespaces).caseInsensitiveCompare(titleContains) == .orderedSame }
        return (exact.isEmpty ? named : exact)
            .max { ($0.isOnScreen ? 1 : 0, $0.frame.width * $0.frame.height) < ($1.isOnScreen ? 1 : 0, $1.frame.width * $1.frame.height) }
    }

    /// The part of the window to send. The game draws in 16:9 with black bands above and below on taller screens
    /// (every Mac laptop): without them the picture fills the Vita.
    static func visible(_ window: CGSize, width: Int, height: Int) -> CGRect {
        let h = min(window.height, (window.width * CGFloat(height) / CGFloat(width)).rounded())
        return CGRect(x: 0, y: ((window.height - h) / 2).rounded(.down), width: window.width, height: h)
    }

    public func start() async throws {
        let c = SCStreamConfiguration()
        c.width = width; c.height = height; c.scalesToFit = true; c.preservesAspectRatio = true
        c.sourceRect = Self.visible(window.frame.size, width: width, height: height)
        c.minimumFrameInterval = CMTime(value: 1, timescale: CMTimeScale(fps)); c.queueDepth = 5
        c.pixelFormat = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange; c.colorMatrix = CGDisplayStream.yCbCrMatrix_ITU_R_709_2; c.showsCursor = false
        c.capturesAudio = true; c.sampleRate = 48_000; c.channelCount = 2; c.excludesCurrentProcessAudio = true
        let s = SCStream(filter: SCContentFilter(desktopIndependentWindow: window), configuration: c, delegate: self)
        try s.addStreamOutput(self, type: .screen, sampleHandlerQueue: queue)
        try s.addStreamOutput(self, type: .audio, sampleHandlerQueue: queue)
        try await s.startCapture()
        stream = s
        // The game's window changes size while it starts: follow it, or a strip of the picture is lost.
        var size = window.frame.size
        let id = window.windowID, t = DispatchSource.makeTimerSource(queue: queue)
        t.schedule(deadline: .now() + 0.5, repeating: 1)
        t.setEventHandler { [weak self] in
            guard let self, let w = (CGWindowListCopyWindowInfo([.optionIncludingWindow], id) as? [[String: Any]])?.first,
                  let b = w[kCGWindowBounds as String] as? [String: Double], let width = b["Width"], let height = b["Height"],
                  width >= 300, height >= 200, CGSize(width: width, height: height) != size else { return }
            log("the game's window changed from \(size) to \(width) x \(height)")
            size = CGSize(width: width, height: height)
            c.sourceRect = Self.visible(size, width: self.width, height: self.height)
            self.stream?.updateConfiguration(c) { if let e = $0 { log("capture: \(e.localizedDescription)") } }
        }
        t.resume(); sizeTimer = t
    }
    public func stop() { sizeTimer?.cancel(); sizeTimer = nil; let s = stream; stream = nil; Task { try? await s?.stopCapture() } }
    public func stream(_ stream: SCStream, didStopWithError error: Error) { if self.stream != nil { onEnd(error.localizedDescription) } }

    public func stream(_ stream: SCStream, didOutputSampleBuffer s: CMSampleBuffer, of type: SCStreamOutputType) {
        if type == .screen {
            guard let a = (CMSampleBufferGetSampleAttachmentsArray(s, createIfNecessary: false) as? [[SCStreamFrameInfo: Any]])?.first,
                  (a[.status] as? Int) == SCFrameStatus.complete.rawValue, let b = s.imageBuffer else { return }
            onVideo(b, nowMicros())
        } else if type == .audio {
            try? s.withAudioBufferList { list, _ in
                guard list.count >= 2 else { return }
                onAudio(UnsafeBufferPointer<Float>(list[0]), UnsafeBufferPointer<Float>(list[1]))
            }
        }
    }
}
