import Foundation

/// One thing that was copied, on any device.
public struct Clip: Identifiable, Equatable, Sendable {
    public enum Body: Equatable, Sendable {
        case text(String)
        case image(Data)
        case file(String, Data)  // its name, and what is in it
    }
    public enum Look: Equatable, Sendable {
        case text, link, code, image, file
        /// A key or a card number: shown as dots, and only sent by hand.
        case secret
        case color(UInt32)
    }

    public let id: Data
    public let body: Body
    public let from: String?  // the device it came from, nil for this computer
    public var date: Date
    /// It waited at another computer for so long that nobody expects it on the clipboard any more.
    public internal(set) var late = false
    /// Worked out once, so a long list never has to look at a long text.
    public let look: Look
    public let title: String

    public init(id: Data = randomBytes(16), _ body: Body, from: String? = nil, date: Date = .now) {
        (self.id, self.from, self.date) = (id, from, date)
        switch body {
        case .image(let data):
            self.body = .image(data.offMemory)
            (look, title) = (.image, "Photo")
        case .file(let name, let data):
            (look, title) = (.file, name.asFileName)
            self.body = .file(title, data.offMemory)
        case .text(let text):
            self.body = body
            if let hidden = Smart.hidden(text) {
                (look, title) = (.secret, hidden)
                return
            }
            let start = text.prefix(400)
            look = Self.look(start.trimmingCharacters(in: .whitespacesAndNewlines))
            title = start.split(whereSeparator: \.isWhitespace).joined(separator: " ")
                .replacing(/^https?:\/\/(www\.)?/, with: "")
        }
    }

    public var size: Int {
        switch body {
        case .text(let t): t.utf8.count
        case .image(let d), .file(_, let d): d.count
        }
    }

    private static func look(_ s: String) -> Look {
        if s.wholeMatch(of: /#[0-9a-fA-F]{6}/) != nil, let n = UInt32(s.dropFirst(), radix: 16) {
            return .color(n)
        }
        if s.wholeMatch(of: /(https?:\/\/\S+|([a-z0-9-]+\.)+[a-z]{2,}\/\S*)/) != nil {
            return .link
        }
        if s.firstMatch(
            of: #/=>|&&|\|\||<\/|\{\s*$|;\s*$|\(\)|^(npm|git|cd|sudo|const|let|func|def|import) /#)
            != nil
        {
            return .code
        }
        return .text
    }

    // MARK: on the wire: id, age, type, bytes
    var wire: Data {
        let age = UInt32(clamping: Int(max(0, Date.now.timeIntervalSince(date)) * 1000))
        let head = id + withUnsafeBytes(of: age.bigEndian) { Data($0) }
        return switch body {
        case .text(let t): head + [1] + Data(t.utf8)
        case .image(let d): head + [2] + d
        case .file(let name, let d): head + [3, UInt8(name.utf8.count)] + Data(name.utf8) + d
        }
    }

    /// `began`: when its first byte came in. A photo can take seconds, and what was copied
    /// meanwhile is newer.
    init(wire: Data, from: String, began: Date = .now) throws {
        guard wire.count > 21 else { throw WireError.badMessage }
        let bytes = Data(wire.dropFirst(21))
        let id = Data(wire.prefix(16))
        let date =
            began - TimeInterval(wire.dropFirst(16).prefix(4).reduce(0) { $0 << 8 | Int($1) })
            / 1000
        switch wire[wire.startIndex + 20] {
        case 1:
            guard let text = String(data: bytes, encoding: .utf8) else {
                throw WireError.badMessage
            }
            self.init(id: id, .text(text), from: from, date: date)
        case 2: self.init(id: id, .image(bytes), from: from, date: date)
        case 3:
            let end = 1 + Int(bytes[0])
            guard bytes.count > end, let name = String(data: bytes[1..<end], encoding: .utf8)
            else { throw WireError.badMessage }
            self.init(id: id, .file(name, Data(bytes[end...])), from: from, date: date)
        default: throw WireError.badMessage
        }
    }
}

extension String {
    /// Safe as the name of a file on every system, because it can come from another device.
    var asFileName: String {
        var name = ""
        for u in unicodeScalars {
            switch u {
            // letters that change direction can make "gpj.exe" look like "exe.jpg"
            case "\u{200E}", "\u{200F}", "\u{202A}"..."\u{202E}", "\u{2066}"..."\u{2069}": break
            case "\0"..<" ", "\u{7F}", "/", "\\", ":", "*", "?", "\"", "<", ">", "|": name += "_"
            default: name.unicodeScalars.append(u)
            }
        }
        name = name.trimmingCharacters(in: .whitespaces)
        while let last = name.last, last == "." || last == " " { name.removeLast() }
        let dot = name.lastIndex(of: ".") ?? name.endIndex
        let kind = name[dot...].utf8.count <= 20 ? name[dot...] : ""
        var stem = name.dropLast(kind.count)
        while stem.utf8.count + kind.utf8.count > 180 { stem.removeLast() }
        return name.isEmpty ? "File" : String(stem + kind)
    }
}

extension Data {
    /// A photo in a file that is deleted at once and only this app still has open: it takes no
    /// memory while it waits in the history, and nothing is left behind, not even after a crash.
    fileprivate var offMemory: Data {
        guard count > 256 << 10 else { return self }
        let file = FileManager.default.temporaryDirectory.appending(
            path: "shlorp-\(UUID().uuidString)")
        defer { try? FileManager.default.removeItem(at: file) }
        guard
            FileManager.default.createFile(
                atPath: file.path, contents: self, attributes: [.posixPermissions: 0o600])
        else { return self }
        return (try? Data(contentsOf: file, options: .alwaysMapped)) ?? self
    }
}

/// The list both people see. It is gone when the app quits.
public struct History {
    public private(set) var clips: [Clip] = []
    let maxCount: Int, maxBytes: Int
    public init(maxCount: Int = 100, maxBytes: Int = 128 << 20) {
        (self.maxCount, self.maxBytes) = (maxCount, maxBytes)
    }

    /// Newest first. Copying the same thing again moves it to the top; one that arrives late takes
    /// its place in time.
    public mutating func add(_ clip: Clip) {
        clips.removeAll { $0.id == clip.id || $0.body == clip.body }
        clips.insert(clip, at: clips.firstIndex { $0.date <= clip.date } ?? clips.count)
        var bytes = 0
        let keep = clips.prefix(maxCount).prefix {
            bytes += $0.size
            return bytes <= maxBytes
        }.count
        clips.removeLast(clips.count - max(1, keep))
    }
    public mutating func clear() { clips = [] }
    public mutating func remove(_ id: Data) { clips.removeAll { $0.id == id } }

    /// `inside`: the words that were read in pictures.
    public func search(_ words: String, inside: [Data: String] = [:]) -> [Clip] {
        let q = words.trimmingCharacters(in: .whitespaces)
        if q.isEmpty { return clips }
        return clips.filter {
            if case .text(let t) = $0.body, $0.look != .secret {
                return t.localizedCaseInsensitiveContains(q)
            }
            return $0.title.localizedCaseInsensitiveContains(q)
                || inside[$0.id]?.localizedCaseInsensitiveContains(q) == true
        }
    }
}
