import Foundation

/// One thing that was copied, on any device.
public struct Clip: Identifiable, Equatable, Sendable {
    public enum Body: Equatable, Sendable {
        case text(String)
        case image(Data)
        case file(String, Data)  // its name, and what is in it
        case files([File])  // two or more, copied at once
        case big(Big)  // over the limit, or a folder
    }
    public struct File: Equatable, Sendable {
        public let name: String, data: Data
        public init(name: String, data: Data) { (self.name, self.data) = (name, data) }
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
    /// Where the files are that were copied here. Then only their name and size go to the others, until
    /// somebody gets them or presses Send.
    public var source: Big?
    /// Somebody pressed Send, so something big comes by itself.
    public var isSent = false
    /// It waited at another computer for so long that nobody expects it on the clipboard any more.
    public internal(set) var late = false
    /// It came from a phone: there somebody meant it.
    public internal(set) var byPhone = false
    public var isMeant: Bool { byPhone || isSent }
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
        case .files(let files):
            // together in one piece off the memory, and each file is a part of that
            let packed = files.packed.offMemory
            let named = (try? [File](packed: packed)) ?? files
            self.body = .files(named)
            look = .file
            title =
                "\(named.count) files: " + named.prefix(20).map(\.name).joined(separator: ", ")
        case .big(let big):
            self.body = body
            look = .file
            title = big.count == 1 ? big.name : "\(big.count) files: \(big.name), …"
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

    public var files: [File] {
        switch body {
        case .text, .image, .big: []
        case .file(let name, let data): [File(name: name, data: data)]
        case .files(let all): all
        }
    }
    /// The same once more, for when somebody presses Send. A picture that was a file is still one.
    public var again: Clip {
        var body = body
        if let source, case .image(let data) = body { body = .file(source.name, data) }
        var clip = Clip(body)
        clip.isSent = true
        return clip
    }
    /// Is that this one, on its way? Also when a picture left as a file.
    func isSame(as o: Clip) -> Bool {
        if id == o.id { return true }  // without reading all of a big one
        if case .image(let data) = body, case .file(_, let sent) = o.body {
            return source != nil && data == sent
        }
        return body == o.body
    }
    /// The offer of a file that is here now, because somebody pressed Send after copying it.
    fileprivate func isOffer(of o: Clip) -> Bool {
        guard case .big(let big) = body, big.urls.isEmpty, from == o.from, let first = o.files.first
        else { return false }
        return big.name == first.name && big.count == o.files.count && big.size == o.size
    }
    /// What it takes in the history.
    public var size: Int {
        switch body {
        case .text(let t): t.utf8.count
        case .image(let d), .file(_, let d): d.count
        case .files(let all): all.reduce(0) { $0 + $1.data.count }
        case .big: 1  // it is not in the history itself
        }
    }

    /// How long `wire` is with all of it in there, without making it.
    var wireSize: Int {
        let head = 21  // id, age, type
        return switch body {
        case .text, .image: head + size
        case .file(let name, _): head + 1 + name.utf8.count + size
        case .files(let all): head + all.reduce(0) { $0 + 5 + $1.name.utf8.count } + size
        case .big: head  // only the offer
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
    /// `offered`: only the name and the size of the files.
    func wire(offered: Bool = false) -> Data {
        let age = UInt32(clamping: Int(max(0, Date.now.timeIntervalSince(date)) * 1000))
        var bytes = (offered ? source.map(Body.big) ?? body : body).bytes
        if isSent, bytes[0] == 5 { bytes[Self.flags] |= 2 }
        return id + age.bytes + bytes
    }
    /// After the type, the size and the count of something big.
    private static let flags = 11

    /// `began`: when its first byte came in. A photo can take seconds, and what was copied
    /// meanwhile is newer.
    init(wire: Data, from: String, began: Date = .now) throws {
        guard wire.count > 21 else { throw WireError.badMessage }
        let age = Double(wire.dropFirst(16).prefix(4).number) / 1000
        self.init(
            id: Data(wire.prefix(16)), try Body(bytes: wire.dropFirst(20)), from: from,
            date: began - age)
        if case .big = body { isSent = wire.dropFirst(20 + Self.flags).first! & 2 != 0 }
    }
}

extension Clip.Body {
    /// Its type and what is in it: on the wire, and on the disk.
    var bytes: Data {
        switch self {
        case .text(let t): [1] + Data(t.utf8)
        case .image(let d): [2] + d
        case .file(let name, let d): [3, UInt8(name.utf8.count)] + Data(name.utf8) + d
        case .files(let all): [4] + all.packed
        case .big(let big): [5] + big.bytes
        }
    }
    init(bytes all: Data) throws {
        guard let type = all.first, all.count > 1 else { throw WireError.badMessage }
        let bytes = Data(all.dropFirst())
        switch type {
        case 1:
            guard let text = String(data: bytes, encoding: .utf8) else {
                throw WireError.badMessage
            }
            self = .text(text)
        case 2: self = .image(bytes)
        case 3:
            let end = 1 + Int(bytes[0])
            guard end > 1, bytes.count > end,
                let name = String(data: bytes[1..<end], encoding: .utf8)
            else { throw WireError.badMessage }
            self = .file(name, Data(bytes[end...]))
        case 4: self = .files(try [Clip.File](packed: bytes))
        case 5: self = .big(try Big(bytes: bytes))
        default: throw WireError.badMessage
        }
    }
}

/// At most this many files in one copy.
public let maxFiles = 500

extension [Clip.File] {
    var packed: Data {
        reduce(into: Data()) { all, file in
            let name = Data(file.name.asFileName.utf8)
            all += [UInt8(name.count)] + name + UInt32(file.data.count).bytes + file.data
        }
    }
    /// Every file is a part of `packed`, not a copy of it. All names are safe, and different.
    init(packed: Data) throws {
        self = []
        var rest = packed[...]
        func take(_ count: Int) throws -> Data {
            guard rest.count >= count else { throw WireError.badMessage }
            defer { rest = rest.dropFirst(count) }
            return rest.prefix(count)
        }
        var names: Set<String> = []
        while !rest.isEmpty {
            guard count < maxFiles,
                let raw = String(data: try take(try take(1).number), encoding: .utf8),
                !raw.isEmpty
            else { throw WireError.badMessage }
            let name = raw.asFileName.numbered { names.insert($0.lowercased()).inserted }
            append(Clip.File(name: name, data: try take(try take(4).number)))
        }
        guard count > 1, contains(where: { !$0.data.isEmpty }) else {
            throw WireError.badMessage
        }
    }
}

extension Data { fileprivate var number: Int { reduce(0) { $0 << 8 | Int($1) } } }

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
        func trim(_ s: inout String) {
            while let last = s.last, last == "." || last == " " { s.removeLast() }
        }
        name = name.trimmingCharacters(in: .whitespaces)
        trim(&name)
        let dot = name.lastIndex(of: ".") ?? name.endIndex
        let kind = name[dot...].utf8.count <= 20 ? name[dot...] : ""
        var stem = String(name.dropLast(kind.count))
        while stem.utf8.count + kind.utf8.count > 180 { stem.removeLast() }
        if kind.isEmpty { trim(&stem) }  // Windows drops them, and it would be another name
        return stem.isEmpty && kind.isEmpty ? "File" : stem + kind
    }
    /// With a number when it is taken: "Film 2.mkv", and ".env 2".
    func numbered(until isFree: (String) throws -> Bool) rethrows -> String {
        var dot = lastIndex(of: ".") ?? endIndex
        if dot == startIndex || self[dot...].contains(" ") { dot = endIndex }
        var name = self
        var turn = 2
        while try !isFree(name) {
            name = "\(self[..<dot]) \(turn)\(self[dot...])"
            turn += 1
        }
        return name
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

/// The list both people see.
public struct History {
    public private(set) var clips: [Clip] = []
    let maxCount: Int, maxBytes: Int
    public init(maxCount: Int = 100, maxBytes: Int = 128 << 20) {
        (self.maxCount, self.maxBytes) = (maxCount, maxBytes)
    }

    /// Newest first. Copying the same thing again moves it to the top; one that arrives late takes
    /// its place in time.
    public mutating func add(_ clip: Clip) {
        clips.removeAll { $0.id == clip.id || $0.body == clip.body || $0.isOffer(of: clip) }
        clips.insert(clip, at: clips.firstIndex { $0.date <= clip.date } ?? clips.count)
        // what does not fit leaves, and what is older and smaller stays; the newest always does
        var (bytes, count) = (0, 0)
        clips = clips.filter {
            guard count == 0 || count < maxCount && bytes + $0.size <= maxBytes else {
                return false
            }
            (bytes, count) = (bytes + $0.size, count + 1)
            return true
        }
    }
    /// What was there before a restart. Something copied since then is newer.
    public mutating func add(old: [Clip]) {
        for c in old where !clips.contains(where: { $0.id == c.id || $0.body == c.body }) { add(c) }
    }
    /// What was far away is here now.
    public mutating func replace(_ id: Data, _ body: Clip.Body) {
        guard let at = clips.firstIndex(where: { $0.id == id }) else { return }
        clips[at] = Clip(id: id, body, from: clips[at].from, date: clips[at].date)
    }
    /// It was sent once more, and its progress is known by the new id.
    public mutating func rename(_ id: Data, to new: Data) {
        guard let at = clips.firstIndex(where: { $0.id == id }) else { return }
        clips[at] = Clip(id: new, clips[at].body, from: clips[at].from, date: clips[at].date)
    }
    public mutating func clear() { clips = [] }
    public mutating func remove(_ id: Data) { clips.removeAll { $0.id == id } }

    /// `inside`: the words that were read in pictures.
    public func search(_ words: String, inside: [Data: String] = [:]) -> [Clip] {
        let q = words.trimmingCharacters(in: .whitespaces)
        if q.isEmpty { return clips }
        return clips.filter {
            if case .text(let t) = $0.body, $0.look != .secret {
                // shortcut: a very long text is only searched at its start, or every key waits
                return t.prefix(100_000).localizedCaseInsensitiveContains(q)
            }
            return $0.title.localizedCaseInsensitiveContains(q)
                || inside[$0.id]?.localizedCaseInsensitiveContains(q) == true
        }
    }
}
