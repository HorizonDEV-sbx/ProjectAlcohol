import Foundation

public struct VitaButtons: OptionSet, Hashable {
    public let rawValue: UInt32
    public init(rawValue: UInt32) { self.rawValue = rawValue }
    public static let named: [(String, VitaButtons)] = [
        ("up", .init(rawValue: 1)), ("down", .init(rawValue: 2)), ("left", .init(rawValue: 4)), ("right", .init(rawValue: 8)),
        ("cross", .init(rawValue: 16)), ("circle", .init(rawValue: 32)), ("square", .init(rawValue: 64)),
        ("triangle", .init(rawValue: 128)), ("l", .init(rawValue: 256)), ("r", .init(rawValue: 512)),
        ("start", .init(rawValue: 1024)), ("select", .init(rawValue: 2048)),
    ]
}

/// Full pad snapshot, sent repeatedly so a lost packet never leaves a key stuck.
public struct PadState: Equatable {
    public var buttons: VitaButtons = []
    public var leftX: Int8 = 0, leftY: Int8 = 0, rightX: Int8 = 0, rightY: Int8 = 0
    public init(buttons: VitaButtons = [], leftX: Int8 = 0, leftY: Int8 = 0, rightX: Int8 = 0, rightY: Int8 = 0) {
        self.buttons = buttons; self.leftX = leftX; self.leftY = leftY; self.rightX = rightX; self.rightY = rightY
    }
    public var encoded: Data {
        var d = Data(); d.put(buttons.rawValue); d.put(leftX); d.put(leftY); d.put(rightX); d.put(rightY); return d
    }
    public init?(_ d: Data) {
        guard d.count == 8, let b = d.read(UInt32.self, at: 0) else { return nil }
        self.init(buttons: .init(rawValue: b), leftX: d.read(Int8.self, at: 4)!, leftY: d.read(Int8.self, at: 5)!,
                  rightX: d.read(Int8.self, at: 6)!, rightY: d.read(Int8.self, at: 7)!)
    }
}

public enum InputAction: Equatable { case key(String, down: Bool), mouseButton(down: Bool) }

public struct InputMapping: Codable {
    /// Vita control -> key name (see KeyCodes) or "mouse1".
    public var buttons: [String: String]
    public var leftStick: [String: String]
    public var mouseSpeed: Double
    public static let standard = InputMapping(
        // From the game's own list (Saved/Config/Windows/UINavigation.ini). Its menus have no Up arrow: W, S, A, D work everywhere.
        // Escape opens the settings, Tab only goes back. The mouse (right stick) needs a button too.
        buttons: ["up": "w", "down": "s", "left": "a", "right": "d", "cross": "return", "circle": "tab",
                  "square": "space", "triangle": "mouse1", "l": "q", "r": "e", "start": "escape", "select": "tab"],
        leftStick: ["up": "w", "down": "s", "left": "a", "right": "d"], mouseSpeed: 900)
}

/// Turns pad snapshots into key transitions. Pure logic, no system calls.
public struct InputMapper {
    private let mapping: InputMapping
    private var held: Set<String> = []
    private var stick: Set<String> = []
    public init(_ m: InputMapping) { mapping = m }

    public mutating func update(_ s: PadState) -> [InputAction] {
        // Hysteresis: press beyond 64, release below 40.
        func axis(_ v: Int8, _ neg: String, _ pos: String) {
            for (name, amount) in [(neg, -Int(v)), (pos, Int(v))] {
                if amount > 64 { stick.insert(name) } else if amount < 40 { stick.remove(name) }
            }
        }
        axis(s.leftX, "left", "right"); axis(s.leftY, "up", "down")
        var want = Set(stick.compactMap { mapping.leftStick[$0] })
        for (name, b) in VitaButtons.named where s.buttons.contains(b) { if let k = mapping.buttons[name] { want.insert(k) } }
        let out = held.subtracting(want).sorted().map { Self.action($0, false) } + want.subtracting(held).sorted().map { Self.action($0, true) }
        held = want
        return out
    }

    public mutating func releaseAll() -> [InputAction] { update(PadState()) }

    private static func action(_ k: String, _ down: Bool) -> InputAction { k == "mouse1" ? .mouseButton(down: down) : .key(k, down: down) }

    /// Mouse movement for one tick, with a dead zone.
    public func mouseDelta(_ s: PadState, seconds: Double) -> (Double, Double) {
        func v(_ a: Int8) -> Double { let x = Double(a) / 127; return abs(x) < 0.18 ? 0 : x * abs(x) }
        return (v(s.rightX) * mapping.mouseSpeed * seconds, v(s.rightY) * mapping.mouseSpeed * seconds)
    }
}

public enum KeyCodes {
    public static let table: [String: UInt16] = [
        "a": 0, "s": 1, "d": 2, "f": 3, "h": 4, "g": 5, "z": 6, "x": 7, "c": 8, "v": 9, "b": 11, "q": 12, "w": 13, "e": 14, "r": 15,
        "y": 16, "t": 17, "1": 18, "2": 19, "3": 20, "4": 21, "o": 31, "u": 32, "i": 34, "p": 35, "return": 36, "l": 37, "j": 38,
        "k": 40, "n": 45, "m": 46, "tab": 48, "space": 49, "backspace": 51, "escape": 53, "shift": 56, "control": 59,
        "left": 123, "right": 124, "down": 125, "up": 126,
    ]
}
