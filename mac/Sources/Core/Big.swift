import CryptoKit
import Foundation

/// Too big to be sent by itself. Only its name and size go there, until somebody gets it.
public struct Big: Equatable, Sendable {
    /// Of the first thing that was copied.
    public let name: String
    public let size: Int
    /// Files and folders that were copied together.
    public let count: Int
    public let isFolder: Bool
    /// Where it is on this computer. Empty while it is only on the other one.
    public var urls: [URL] = []

    public init(name: String, size: Int, count: Int = 1, isFolder: Bool = false, urls: [URL] = []) {
        (self.name, self.size, self.count) = (name.asFileName, size, count)
        (self.isFolder, self.urls) = (isFolder, urls)
    }
    /// Looks through the folders, so never on the main thread. nil: nothing to send, or too many.
    public init?(_ urls: [URL]) {
        guard let first = urls.first, let tree = try? Tree(urls), !tree.entries.isEmpty
        else { return nil }
        self.init(
            name: first.lastPathComponent, size: tree.size, count: urls.count,
            isFolder: tree.entries[0].path.contains("/"), urls: urls)
    }

    var bytes: Data {
        let name = Data(name.utf8)
        return UInt64(size).bytes + UInt16(clamping: count).bytes + [isFolder ? 1 : 0]
            + [UInt8(name.count)] + name
    }
    init(bytes: Data) throws {
        var r = Reader(bytes)
        guard let size = Int(exactly: try r.number(8)) else { throw WireError.badMessage }
        let count = Int(try r.number(2))
        let isFolder = try r.number(1) == 1
        guard count > 0, let name = String(data: try r.take(Int(try r.number(1))), encoding: .utf8)
        else { throw WireError.badMessage }
        self.init(name: name, size: size, count: count, isFolder: isFolder)
    }
}

/// Everything that goes over, as one long line of bytes: the files one after the other. It is cut in
/// pieces of the same size, and a small file is only a part of one.
struct Tree: Equatable, Sendable {
    struct Entry: Equatable, Sendable {
        /// With `/` between folders, and also at the end when it is a folder.
        var path: String
        let size: Int
        /// In milliseconds since 1970.
        let changed: Int64
        /// The folder it is in on this computer.
        var parent = ""
        var isFolder: Bool { path.hasSuffix("/") }
    }
    enum Trouble: Error {
        case tooMany, changed
        case disk(Int32)
    }

    static let piece = 512 << 10
    static let most = 200_000

    private(set) var entries: [Entry] = []
    /// Where each one begins in the line.
    private(set) var starts: [Int] = []
    private(set) var size = 0
    var pieces: Int { (size + Self.piece - 1) / Self.piece }
    func length(_ piece: Int) -> Int { min(Self.piece, size - piece * Self.piece) }

    private mutating func add(_ e: Entry) throws {
        guard entries.count < Self.most else { throw Trouble.tooMany }
        let (sum, over) = size.addingReportingOverflow(e.size)
        // the number of a piece has 4 bytes
        guard e.size >= 0, !over, sum / Self.piece < Int(UInt32.max) else {
            throw WireError.badMessage
        }
        entries.append(e)
        starts.append(size)
        size = sum
    }

    /// What is on the disk. Links are left out: they could lead out of the folder.
    init(_ urls: [URL]) throws {
        for url in urls {
            let parent = url.deletingLastPathComponent().path
            let cut = parent == "/" ? 1 : parent.utf8.count + 1
            var root: [UnsafeMutablePointer<CChar>?] = [strdup(url.path), nil]
            defer { free(root[0]) }
            guard let walk = fts_open(&root, FTS_PHYSICAL | FTS_NOCHDIR, nil) else {
                throw Trouble.disk(errno)
            }
            defer { fts_close(walk) }
            while let at = fts_read(walk) {
                try Task.checkCancellation()
                let kind = Int32(at.pointee.fts_info)
                guard kind == FTS_F || kind == FTS_D else { continue }
                var path = String(cString: at.pointee.fts_path + cut)
                if path.hasSuffix("/.DS_Store") { continue }
                let info = at.pointee.fts_statp.pointee
                if kind == FTS_D { path += "/" }
                try add(
                    Entry(
                        path: path, size: kind == FTS_D ? 0 : Int(info.st_size),
                        changed: info.changed, parent: parent))
            }
        }
    }

    // MARK: on the wire: for each, the length of its path (2), path, size (8), changed (8)

    var wire: Data {
        var out = Data(capacity: entries.count * 64)
        for e in entries {
            let path = Data(e.path.utf8)
            out += UInt16(path.count).bytes + path + UInt64(e.size).bytes + e.changed.bytes
        }
        return out
    }
    /// From another device, so no name is trusted: none leads out of the folder, and no two are the
    /// same, whatever the capitals.
    init(wire: Data) throws {
        var r = Reader(wire)
        var folders = ["": ""]
        var taken: Set<String> = []
        func own(_ path: String, _ name: String) -> String {
            let dot = name.lastIndex(of: ".") ?? name.endIndex
            var all = path + name
            var turn = 2
            while !taken.insert(all.lowercased()).inserted {
                all = "\(path)\(name[..<dot]) \(turn)\(name[dot...])"
                turn += 1
            }
            return all
        }
        while !r.done {
            guard let raw = String(data: try r.take(Int(try r.number(2))), encoding: .utf8),
                let size = Int(exactly: try r.number(8))
            else { throw WireError.badMessage }
            let changed = Int64(bitPattern: try r.number(8))
            var names = raw.split(separator: "/").map(String.init)
            let file = raw.hasSuffix("/") ? nil : names.popLast()
            guard file != nil || !names.isEmpty, file != nil || size == 0, names.count < 200
            else { throw WireError.badMessage }
            var at = ""
            var key = ""
            for name in names {
                let safe = name.asFileName
                key += safe.lowercased() + "/"
                if let known = folders[key] {
                    at = known
                } else {
                    at = own(at, safe) + "/"
                    folders[key] = at
                }
            }
            try add(
                Entry(path: file.map { own(at, $0.asFileName) } ?? at, size: size, changed: changed)
            )
        }
        guard !entries.isEmpty else { throw WireError.badMessage }
    }

    /// Which files a piece touches: the file, where in that file, where in the piece, how much.
    func parts(_ piece: Int) -> [(entry: Int, at: Int, from: Int, count: Int)] {
        let begin = piece * Self.piece
        let end = begin + length(piece)
        var low = 0
        var high = starts.count
        while low < high {  // the first one that begins after `begin`
            let middle = (low + high) / 2
            if starts[middle] <= begin { low = middle + 1 } else { high = middle }
        }
        var out: [(Int, Int, Int, Int)] = []
        var i = low - 1
        while i < entries.count, starts[i] < end {
            let from = max(begin, starts[i])
            let count = min(end, starts[i] + entries[i].size) - from
            if count > 0 { out.append((i, from - starts[i], from - begin, count)) }
            i += 1
        }
        return out
    }
}

extension stat {
    fileprivate var changed: Int64 {
        Int64(st_mtimespec.tv_sec) * 1000 + Int64(st_mtimespec.tv_nsec) / 1_000_000
    }
}

/// An open file. It closes when nobody works in it any more.
private final class Handle: Sendable {
    let fd: Int32
    init(_ path: String, _ flags: Int32) throws {
        fd = open(path, flags | O_CLOEXEC | O_NOFOLLOW, 0o644)
        if fd < 0 { throw Tree.Trouble.disk(errno) }
    }
    deinit { close(fd) }
}

/// The key of one try. Every piece goes at most once with it, so its number is a good nonce.
struct Seal: Sendable {
    let key: SymmetricKey
    private func nonce(_ piece: Int) throws -> AES.GCM.Nonce {
        try .init(data: Data(count: 4) + UInt64(piece).bytes)
    }
    /// Its number (4), and then the sealed piece.
    func close(_ piece: Int, _ plain: Data) throws -> Data {
        let box = try AES.GCM.seal(plain, using: key, nonce: nonce(piece))
        var out = Data(capacity: plain.count + 20)
        out += UInt32(piece).bytes
        out += box.ciphertext
        out += box.tag
        return out
    }
    func open(_ piece: Int, _ sealed: Data) throws -> Data {
        try AES.GCM.open(
            .init(
                nonce: nonce(piece), ciphertext: sealed.dropLast(16), tag: sealed.suffix(16)),
            using: key)
    }
}

/// Reads the pieces from the disk, for whoever is free to send the next one.
final class Source: @unchecked Sendable {
    let tree: Tree
    private let lock = NSLock()
    // under the lock
    private var next: Int
    private var open: [Int: Handle] = [:]
    private var gone = 0

    init(_ tree: Tree, from: Int) {
        (self.tree, next) = (tree, from)
        gone = min(tree.size, from * Tree.piece)
    }

    /// How much has left, with what the other side had already.
    var sent: Int { lock.withLock { gone } }
    func left(_ piece: Int) { lock.withLock { gone += tree.length(piece) } }

    func take() -> Int? {
        lock.withLock {
            guard next < tree.pieces else { return nil }
            defer { next += 1 }
            return next
        }
    }

    /// Nobody takes another one.
    func stop() { lock.withLock { next = tree.pieces } }

    func read(_ piece: Int) throws -> Data {
        var out = Data(count: tree.length(piece))
        for (i, at, from, count) in tree.parts(piece) {
            let entry = tree.entries[i]
            let file = try handle(i, entry, last: at + count == entry.size)
            try out.withUnsafeMutableBytes { all in
                var done = 0
                while done < count {
                    let n = pread(
                        file.fd, all.baseAddress! + from + done, count - done, off_t(at + done))
                    if n < 0, errno == EINTR { continue }
                    guard n >= 0 else { throw Tree.Trouble.disk(errno) }
                    guard n > 0 else { throw Tree.Trouble.changed }
                    done += n
                }
            }
            // after reading: somebody can be saving it right now
            var info = stat()
            guard fstat(file.fd, &info) == 0, info.changed == entry.changed,
                Int(info.st_size) == entry.size
            else { throw Tree.Trouble.changed }
        }
        return out
    }
    private func handle(_ i: Int, _ entry: Tree.Entry, last: Bool) throws -> Handle {
        if let there = lock.withLock({ last ? open.removeValue(forKey: i) : open[i] }) {
            return there
        }
        let path = entry.parent + "/" + entry.path
        let file = try Handle(path, O_RDONLY)
        if !last { lock.withLock { open[i] = file } }
        return file
    }
}

/// Writes the pieces where they belong, in whatever order they come.
final class Sink: @unchecked Sendable {
    let tree: Tree
    private let folder: URL, hidden: URL
    private let lock = NSLock()
    // under the lock
    private var have: [Bool]
    private var open: [Int: Handle] = [:]
    private var left: [Int: Int] = [:]
    private var got = 0
    private var finished = false

    static let prefix = ".shlorp-"
    /// The same care as with a download, when somebody opens an app.
    private static let quarantine =
        "0081;\(String(Int(Date.now.timeIntervalSince1970), radix: 16));Shlorp;"

    /// Unfinished things sit next to where they will be, in a folder that Finder does not show.
    init(_ tree: Tree, in folder: URL) throws {
        (self.tree, self.folder) = (tree, folder)
        hidden = folder.appending(path: Self.prefix + randomBytes(8).hex)
        have = Array(repeating: false, count: tree.pieces)
        let files = FileManager.default
        try files.createDirectory(at: hidden, withIntermediateDirectories: true)
        var made: Set<Substring> = []
        for e in tree.entries {
            if let end = e.path.lastIndex(of: "/"), made.insert(e.path[..<end]).inserted {
                try files.createDirectory(
                    at: hidden.appending(path: e.path[..<end]), withIntermediateDirectories: true)
            }
            if e.size == 0, !e.isFolder {
                finish(try Handle(path(e), O_WRONLY | O_CREAT | O_EXCL), e)
            }
        }
    }
    deinit { if !finished { try? FileManager.default.removeItem(at: hidden) } }

    /// What an app that was killed left behind.
    static func tidy(_ folder: URL) {
        let all = try? FileManager.default.contentsOfDirectory(
            at: folder, includingPropertiesForKeys: nil)
        for old in all ?? [] where old.lastPathComponent.hasPrefix(prefix) {
            try? FileManager.default.removeItem(at: old)
        }
    }

    var received: Int { lock.withLock { got } }
    var isFull: Bool { received == tree.size }
    /// Everything before this piece is here.
    var firstMissing: Int { lock.withLock { have.firstIndex(of: false) ?? have.count } }

    private func path(_ e: Tree.Entry) -> String { hidden.path + "/" + e.path }
    private func finish(_ file: Handle, _ e: Tree.Entry) {
        let at = timespec(
            tv_sec: Int(e.changed / 1000), tv_nsec: max(0, Int(e.changed % 1000)) * 1_000_000)
        var times = [at, at]
        if e.changed > 0 { futimens(file.fd, &times) }
        _ = Self.quarantine.withCString {
            fsetxattr(file.fd, "com.apple.quarantine", $0, strlen($0), 0, 0)
        }
    }

    func write(_ piece: Int, _ data: Data) throws {
        let new = lock.withLock {
            defer { have[piece] = true }
            return !have[piece]
        }
        guard new else { return }
        do {
            for (i, at, from, count) in tree.parts(piece) {
                let entry = tree.entries[i]
                let file = try handle(i, entry, whole: count == entry.size)
                try data.withUnsafeBytes { all in
                    var done = 0
                    while done < count {
                        let n = pwrite(
                            file.fd, all.baseAddress! + from + done, count - done,
                            off_t(at + done))
                        if n < 0, errno == EINTR { continue }
                        guard n > 0 else { throw Tree.Trouble.disk(errno) }
                        done += n
                    }
                }
                let isDone = lock.withLock {
                    let rest = left[i, default: entry.size] - count
                    left[i] = rest == 0 ? nil : rest
                    if rest == 0 { open[i] = nil }
                    return rest == 0
                }
                if isDone { finish(file, entry) }
            }
        } catch {
            lock.withLock { have[piece] = false }
            throw error
        }
        lock.withLock { got += data.count }
    }
    private func handle(_ i: Int, _ entry: Tree.Entry, whole: Bool) throws -> Handle {
        if whole { return try Handle(path(entry), O_WRONLY | O_CREAT) }
        return try lock.withLock {
            if let there = open[i] { return there }
            let file = try Handle(path(entry), O_WRONLY | O_CREAT)
            open[i] = file
            return file
        }
    }

    /// All of it is here: it gets its own name, or one with a number when that is taken.
    func finish() throws -> [URL] {
        var out: [URL] = []
        var tops: Set<String> = []
        for e in tree.entries {
            let top = String(e.path.prefix { $0 != "/" })
            guard tops.insert(top).inserted else { continue }
            let name = top as NSString
            let end = name.pathExtension.isEmpty ? "" : "." + name.pathExtension
            var to = folder.appending(path: top)
            var turn = 2
            // never over something that is there
            while renamex_np(hidden.path + "/" + top, to.path, UInt32(RENAME_EXCL)) != 0 {
                guard errno == EEXIST else { throw Tree.Trouble.disk(errno) }
                to = folder.appending(path: "\(name.deletingPathExtension) \(turn)\(end)")
                turn += 1
            }
            out.append(to)
        }
        finished = true
        try? FileManager.default.removeItem(at: hidden)
        return out
    }
}
