import CDGR
import Foundation

/// The texts, shared with the Vita and Windows: see vita/src/core/text.inc. English unless another language is chosen.
public enum Language {
    nonisolated(unsafe) public static var current: Int32 = 0
    public static let all: [(code: String, name: String)] = (0..<Int(DGR_LANGUAGES)).map { i in
        withUnsafePointer(to: dgr_language_codes) { c in withUnsafePointer(to: dgr_language_names) { n in
            (text(c, i), text(n, i))
        } }
    }
    private static func text<T>(_ table: UnsafePointer<T>, _ i: Int) -> String {
        table.withMemoryRebound(to: UnsafePointer<CChar>.self, capacity: Int(DGR_LANGUAGES)) { String(cString: $0[i]) }
    }
    public static func choose(_ code: String?) { current = dgr_language(code) }
}
public func tr(_ id: dgr_text_id) -> String { String(cString: dgr_text(Language.current, id)) }
/// A text for the Vita, as a number that it shows in its own language.
func tag(_ id: dgr_text_id) -> String { "#\(id.rawValue)" }
/// The same text, in the language of this computer.
public func received(_ text: String) -> String { text.withCString { String(cString: dgr_text_received(Language.current, $0)) } } // the answer may be the argument itself
