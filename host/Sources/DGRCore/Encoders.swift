import AVFoundation
import Foundation
import VideoToolbox

/// Low latency H.264 (Main, no B-frames) producing Annex B access units.
public final class VideoEncoder {
    private var session: VTCompressionSession?
    private let lock = NSLock()
    private var forceKey = true
    private var lastPTS: Int64 = 0
    private var inFlight = 0
    public var onOutput: (_ data: Data, _ isKey: Bool, _ captureMicros: UInt64) -> Void = { _, _, _ in }

    public init(width: Int, height: Int, fps: Int, bitrateKbps: Int) throws {
        let spec = [kVTVideoEncoderSpecification_EnableLowLatencyRateControl: true] as CFDictionary
        let r = VTCompressionSessionCreate(allocator: nil, width: Int32(width), height: Int32(height), codecType: kCMVideoCodecType_H264,
                                           encoderSpecification: spec, imageBufferAttributes: nil, compressedDataAllocator: nil,
                                           outputCallback: nil, refcon: nil, compressionSessionOut: &session)
        guard r == noErr, let s = session else { throw NSError(domain: "VideoToolbox", code: Int(r)) }
        let props: [(CFString, Any)] = [
            (kVTCompressionPropertyKey_RealTime, true), (kVTCompressionPropertyKey_AllowFrameReordering, false),
            (kVTCompressionPropertyKey_ProfileLevel, kVTProfileLevel_H264_Main_AutoLevel),
            (kVTCompressionPropertyKey_AverageBitRate, bitrateKbps * 1000), (kVTCompressionPropertyKey_ExpectedFrameRate, fps),
            (kVTCompressionPropertyKey_MaxKeyFrameInterval, fps * 10),
        ]
        for (k, v) in props {
            let e = VTSessionSetProperty(s, key: k, value: v as CFTypeRef)
            if e != noErr { log("encoder property \(k) not accepted (\(e))") }
        }
        VTCompressionSessionPrepareToEncodeFrames(s)
    }
    deinit { if let session { VTCompressionSessionInvalidate(session) } }

    public func requestKeyframe() { lock.withLock { forceKey = true } }

    public func encode(_ buffer: CVPixelBuffer, captureMicros: UInt64) {
        guard let session else { return }
        // Skip rather than queue: an old frame is worth less than a late one.
        guard lock.withLock({ if inFlight >= 2 { return false }; inFlight += 1; return true }) else { return }
        let (key, pts): (Bool, Int64) = lock.withLock {
            let k = forceKey; forceKey = false
            lastPTS = max(lastPTS + 1, Int64(captureMicros))
            return (k, lastPTS)
        }
        let opts = key ? [kVTEncodeFrameOptionKey_ForceKeyFrame: true] as CFDictionary : nil
        let r = VTCompressionSessionEncodeFrame(session, imageBuffer: buffer, presentationTimeStamp: CMTime(value: pts, timescale: 1_000_000),
                                        duration: .invalid, frameProperties: opts, infoFlagsOut: nil) { [weak self] status, _, sample in
            if let self { self.lock.withLock { self.inFlight -= 1 } }
            guard status == noErr, let sample, let (d, k) = Self.annexB(sample) else { return }
            self?.onOutput(d, k, captureMicros)
        }
        if r != noErr { lock.withLock { inFlight -= 1; forceKey = forceKey || key } }
    }

    static func annexB(_ s: CMSampleBuffer) -> (Data, Bool)? {
        guard let block = CMSampleBufferGetDataBuffer(s), let fmt = CMSampleBufferGetFormatDescription(s) else { return nil }
        let att = CMSampleBufferGetSampleAttachmentsArray(s, createIfNecessary: false) as? [[CFString: Any]]
        let isKey = !((att?.first?[kCMSampleAttachmentKey_NotSync] as? Bool) ?? false)
        let start = Data([0, 0, 0, 1])
        var out = Data()
        if isKey {
            var n = 0
            CMVideoFormatDescriptionGetH264ParameterSetAtIndex(fmt, parameterSetIndex: 0, parameterSetPointerOut: nil, parameterSetSizeOut: nil, parameterSetCountOut: &n, nalUnitHeaderLengthOut: nil)
            for i in 0..<n {
                var p: UnsafePointer<UInt8>?; var size = 0
                CMVideoFormatDescriptionGetH264ParameterSetAtIndex(fmt, parameterSetIndex: i, parameterSetPointerOut: &p, parameterSetSizeOut: &size, parameterSetCountOut: nil, nalUnitHeaderLengthOut: nil)
                if let p { out += start; out.append(p, count: size) }
            }
        }
        let len = CMBlockBufferGetDataLength(block)
        var avcc = Data(count: len)
        guard avcc.withUnsafeMutableBytes({ CMBlockBufferCopyDataBytes(block, atOffset: 0, dataLength: len, destination: $0.baseAddress!) }) == noErr else { return nil }
        var i = 0
        while let n = avcc.read(UInt32.self, at: i) {
            i += 4
            guard i + Int(n) <= len else { return nil }
            out += start; out += avcc[i..<i + Int(n)]; i += Int(n)
        }
        return (out, isKey)
    }
}

/// 48 kHz stereo float -> Opus, one 20 ms packet at a time.
public final class AudioEncoder {
    public static let frames = 960
    private let converter: AVAudioConverter
    private let input: AVAudioFormat
    private var left: [Float] = [], right: [Float] = []
    public var onPacket: (Data) -> Void = { _ in }

    public init(bitrate: Int = 96_000) throws {
        input = AVAudioFormat(standardFormatWithSampleRate: 48_000, channels: 2)!
        var d = AudioStreamBasicDescription(mSampleRate: 48_000, mFormatID: kAudioFormatOpus, mFormatFlags: 0, mBytesPerPacket: 0,
                                            mFramesPerPacket: UInt32(Self.frames), mBytesPerFrame: 0, mChannelsPerFrame: 2, mBitsPerChannel: 0, mReserved: 0)
        guard let out = AVAudioFormat(streamDescription: &d), let c = AVAudioConverter(from: input, to: out) else {
            throw NSError(domain: "DGR", code: 2, userInfo: [NSLocalizedDescriptionKey: "Opus encoder unavailable"])
        }
        converter = c; converter.bitRate = bitrate
    }

    public func append(left l: UnsafeBufferPointer<Float>, right r: UnsafeBufferPointer<Float>) {
        left += l; right += r
        while left.count >= Self.frames {
            let pcm = AVAudioPCMBuffer(pcmFormat: input, frameCapacity: UInt32(Self.frames))!
            pcm.frameLength = UInt32(Self.frames)
            for i in 0..<Self.frames { pcm.floatChannelData![0][i] = left[i]; pcm.floatChannelData![1][i] = right[i] }
            left.removeFirst(Self.frames); right.removeFirst(Self.frames)
            let out = AVAudioCompressedBuffer(format: converter.outputFormat, packetCapacity: 1, maximumPacketSize: max(1500, converter.maximumOutputPacketSize))
            var given = false
            var err: NSError?
            let st = converter.convert(to: out, error: &err) { _, s in
                if given { s.pointee = .noDataNow; return nil }
                given = true; s.pointee = .haveData; return pcm
            }
            if st == .error { log("opus: \(err?.localizedDescription ?? "error")"); continue }
            if out.packetCount > 0 {
                let p = out.packetDescriptions![0]
                onPacket(Data(bytes: out.data + Int(p.mStartOffset), count: Int(p.mDataByteSize)))
            }
        }
    }
}

public func log(_ s: String) {
    let f = DateFormatter(); f.dateFormat = "HH:mm:ss.SSS"
    let line = Data("\(f.string(from: Date())) \(s)\n".utf8)
    FileHandle.standardError.write(line); logQueue.async { try? logFile?.write(contentsOf: line) }
}
private let logQueue = DispatchQueue(label: "dgr.log", qos: .utility)
nonisolated(unsafe) private var logFile: FileHandle?
/// Keeps the log in a file too, from now on. The previous one is kept with ".old".
public func logToFile(_ url: URL) {
    logQueue.sync {
        let old = url.appendingPathExtension("old")
        try? FileManager.default.removeItem(at: old); try? FileManager.default.moveItem(at: url, to: old)
        FileManager.default.createFile(atPath: url.path, contents: nil, attributes: [.posixPermissions: 0o600]); logFile = try? FileHandle(forWritingTo: url)
    }
}
