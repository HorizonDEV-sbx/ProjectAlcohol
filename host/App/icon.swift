// icon.swift <out.iconset> [picture]: the app's icon. Without a picture it draws an original one; with one it uses its top square.
import AppKit

let out = CommandLine.arguments[1], picture = CommandLine.arguments.count > 2 ? NSImage(contentsOfFile: CommandLine.arguments[2]) : nil
try FileManager.default.createDirectory(atPath: out, withIntermediateDirectories: true)

func draw() {
    let box = NSRect(x: 100, y: 100, width: 824, height: 824)
    NSBezierPath(roundedRect: box, xRadius: 185, yRadius: 185).addClip()
    if let p = picture {
        let side = min(p.size.width, p.size.height)
        p.draw(in: box, from: NSRect(x: (p.size.width - side) / 2, y: p.size.height - side, width: side, height: side), operation: .copy, fraction: 1)
        return
    }
    NSGradient(starting: NSColor(red: 0.45, green: 0.05, blue: 0.27, alpha: 1), ending: NSColor(red: 0.12, green: 0.03, blue: 0.16, alpha: 1))!.draw(in: box, angle: -90)
    let pink = NSColor(red: 1, green: 0.45, blue: 0.66, alpha: 1)
    pink.setStroke(); pink.setFill()
    // A glass, and the waves of a signal above it.
    let glass = NSBezierPath()
    glass.move(to: NSPoint(x: 352, y: 540)); glass.line(to: NSPoint(x: 672, y: 540)); glass.line(to: NSPoint(x: 632, y: 240)); glass.line(to: NSPoint(x: 392, y: 240)); glass.close()
    glass.lineWidth = 34; glass.lineJoinStyle = .round; glass.stroke()
    let drink = NSBezierPath()
    drink.move(to: NSPoint(x: 392, y: 440)); drink.line(to: NSPoint(x: 632, y: 440)); drink.line(to: NSPoint(x: 610, y: 270)); drink.line(to: NSPoint(x: 414, y: 270)); drink.close(); drink.fill()
    for r in [90.0, 175, 260] {
        let a = NSBezierPath(); a.appendArc(withCenter: NSPoint(x: 512, y: 570), radius: r, startAngle: 45, endAngle: 135)
        a.lineWidth = 34; a.lineCapStyle = .round; a.stroke()
    }
}
for (name, px) in [("16x16", 16), ("16x16@2x", 32), ("32x32", 32), ("32x32@2x", 64), ("128x128", 128), ("128x128@2x", 256), ("256x256", 256), ("256x256@2x", 512), ("512x512", 512), ("512x512@2x", 1024)] {
    let rep = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: px, pixelsHigh: px, bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
    let c = NSGraphicsContext(bitmapImageRep: rep)!; c.imageInterpolation = .high
    NSGraphicsContext.current = c
    c.cgContext.scaleBy(x: CGFloat(px) / 1024, y: CGFloat(px) / 1024)
    draw()
    try rep.representation(using: .png, properties: [:])!.write(to: URL(fileURLWithPath: "\(out)/icon_\(name).png"))
}
