import CoreImage
import DGRCore
import Foundation
import VideoToolbox

// Pretends to be the Vita: decodes the stream and prints measurements.
let args = CommandLine.arguments
func option(_ n: String) -> String? { guard let i = args.firstIndex(of: n), i + 1 < args.count else { return nil }; return args[i + 1] }
let seconds = Double(option("--seconds") ?? "10")!
let dir = HostDirectory(option("--dir"))
let client = try StreamClient(psk: try dir.key(), host: Endpoint(host: option("--host") ?? "127.0.0.1", port: UInt16(option("--port") ?? "47620")!)!)
client.dropRate = Double(option("--loss") ?? "0")!

var format: CMVideoFormatDescription?, decoder: VTDecompressionSession?
let lock = NSLock()
var times: [UInt64] = [], latency: [UInt64] = [], bytes = 0, keys = 0, errors = 0, audio = 0, audioBytes = 0, lastImage: CVPixelBuffer?

func nals(_ d: Data) -> [Data] {
    let b = [UInt8](d); var starts: [Int] = []; var i = 0
    while i + 4 <= b.count { if b[i] == 0, b[i + 1] == 0, b[i + 2] == 0, b[i + 3] == 1 { starts.append(i + 4); i += 4 } else { i += 1 } }
    return starts.enumerated().map { Data(b[$1..<($0 + 1 < starts.count ? starts[$0 + 1] - 4 : b.count)]) }
}
setvbuf(stdout, nil, _IOLBF, 0)
client.onStatus = { print("status:", $0, $1) }
client.onAudio = { audio += 1; audioBytes += $0.count }
client.onFrame = { f in
    let units = nals(f.data)
    if let sps = units.first(where: { $0[0] & 31 == 7 }), let pps = units.first(where: { $0[0] & 31 == 8 }) {
        keys += 1
        var fmt: CMVideoFormatDescription?
        sps.withUnsafeBytes { s in pps.withUnsafeBytes { p in
            let ptrs = [s.bindMemory(to: UInt8.self).baseAddress!, p.bindMemory(to: UInt8.self).baseAddress!]
            CMVideoFormatDescriptionCreateFromH264ParameterSets(allocator: nil, parameterSetCount: 2, parameterSetPointers: ptrs, parameterSetSizes: [s.count, p.count], nalUnitHeaderLength: 4, formatDescriptionOut: &fmt)
        } }
        if let fmt, format == nil || !CMFormatDescriptionEqual(fmt, otherFormatDescription: format!) {
            format = fmt; decoder = nil
            VTDecompressionSessionCreate(allocator: nil, formatDescription: fmt, decoderSpecification: nil, imageBufferAttributes: nil, outputCallback: nil, decompressionSessionOut: &decoder)
        }
    }
    guard let format, let decoder else { errors += 1; return }
    var avcc = Data()
    for u in units where ![7, 8].contains(u[0] & 31) { withUnsafeBytes(of: UInt32(u.count).bigEndian) { avcc.append(contentsOf: $0) }; avcc += u }
    var block: CMBlockBuffer?, sample: CMSampleBuffer?
    CMBlockBufferCreateWithMemoryBlock(allocator: nil, memoryBlock: nil, blockLength: avcc.count, blockAllocator: nil, customBlockSource: nil, offsetToData: 0, dataLength: avcc.count, flags: 0, blockBufferOut: &block)
    _ = avcc.withUnsafeBytes { CMBlockBufferReplaceDataBytes(with: $0.baseAddress!, blockBuffer: block!, offsetIntoDestination: 0, dataLength: avcc.count) }
    var size = avcc.count
    CMSampleBufferCreateReady(allocator: nil, dataBuffer: block, formatDescription: format, sampleCount: 1, sampleTimingEntryCount: 0, sampleTimingArray: nil, sampleSizeEntryCount: 1, sampleSizeArray: &size, sampleBufferOut: &sample)
    VTDecompressionSessionDecodeFrame(decoder, sampleBuffer: sample!, flags: [], infoFlagsOut: nil) { st, _, image, _, _ in
        lock.withLock {
            guard st == noErr, let image else { errors += 1; return }
            let t = nowMicros(); times.append(t); latency.append(t - f.captureMicros); bytes += f.data.count; lastImage = image
        }
    }
}
/// Call with the lock held.
func savePicture(_ path: String) {
    guard let lastImage else { return print("no picture") }
    try? CIContext().writePNGRepresentation(of: CIImage(cvPixelBuffer: lastImage), to: URL(fileURLWithPath: path), format: .RGBA8, colorSpace: CGColorSpace(name: CGColorSpace.sRGB)!)
}
client.onConnected = { print("connected") }
client.start()
if args.contains("--press") {
    Thread.sleep(forTimeInterval: 2)
    for s in [PadState(buttons: .init(rawValue: 16)), PadState(), PadState(leftX: 100), PadState()] { client.send(s); Thread.sleep(forTimeInterval: 0.15) }
}
// --commands: one per line from standard input, until it ends: "tap cross", "hold up 0.5", "stick 0 100 0.5", "right 100 0 0.5", "wait 1", "shot file.png".
if args.contains("--commands") {
    func hold(_ p: PadState, _ s: Double) { client.send(p); Thread.sleep(forTimeInterval: s); client.send(PadState()); Thread.sleep(forTimeInterval: 0.1) }
    while let line = readLine() {
        let w = line.split(separator: " ").map(String.init)
        switch w.first {
        case "tap", "hold":
            guard w.count > 1, let b = VitaButtons.named.first(where: { $0.0 == w[1] }) else { print("unknown button: \(line)"); continue }
            hold(PadState(buttons: b.1), w.count > 2 ? Double(w[2]) ?? 0.08 : 0.08)
        case "stick" where w.count == 4: hold(PadState(leftX: Int8(w[1]) ?? 0, leftY: Int8(w[2]) ?? 0), Double(w[3]) ?? 0)
        case "right" where w.count == 4: hold(PadState(rightX: Int8(w[1]) ?? 0, rightY: Int8(w[2]) ?? 0), Double(w[3]) ?? 0)
        case "wait" where w.count == 2: Thread.sleep(forTimeInterval: Double(w[1]) ?? 0)
        case "shot" where w.count == 2: lock.withLock { savePicture(w[1]) }
        default: print("unknown command: \(line)")
        }
    }
} else { Thread.sleep(forTimeInterval: seconds) }
client.stop(goodbye: !args.contains("--vanish"))
lock.withLock {
    func pct(_ a: [UInt64], _ p: Double) -> String { let s = a.sorted(); return s.isEmpty ? "-" : String(format: "%.1f", Double(s[min(s.count - 1, Int(Double(s.count) * p))]) / 1000) }
    let gaps = zip(times.dropFirst(), times).map { $0 - $1 }
    let span = Double((times.last ?? 0) - (times.first ?? 0)) / 1e6
    print(String(format: "frames %d  fps %.2f  video %.0f kbps  keyframes %d  decode errors %d  keyframe requests %d", times.count, span > 0 ? Double(times.count - 1) / span : 0, span > 0 ? Double(bytes) * 8 / 1000 / span : 0, keys, errors, client.keyframeRequests))
    let steady = Array(latency.dropFirst(60))
    print("startup latency ms (first 60 frames) max \(pct(Array(latency.prefix(60)), 1))")
    print("steady latency ms capture->decoded p50 \(pct(steady, 0.5)) p95 \(pct(steady, 0.95)) p99 \(pct(steady, 0.99)) max \(pct(steady, 1))")
    print("frame gap ms p50 \(pct(gaps, 0.5)) p95 \(pct(gaps, 0.95)) p99 \(pct(gaps, 0.99)) max \(pct(gaps, 1))")
    print("audio packets \(audio) (\(audioBytes) bytes)")
    if let p = option("--png") { savePicture(p) }
}
