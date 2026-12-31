import CryptoKit
import Foundation

/// The history on the disk, so that it is still there after a restart. Every copy is one file that
/// is sealed with a key made from the one of this device, and gone as soon as the copy leaves the
/// list. Works in the background, one thing after the other.
public final class Shelf: @unchecked Sendable {
    private let folder: URL
    private let queue = DispatchQueue(label: "app.shlorp.shelf", qos: .utility)
    // only used in the queue
    private var key: SymmetricKey
    private var owner: Data
    private var kept: Set<Data> = []

    public init(_ folder: URL, _ me: Identity) {
        (self.folder, key, owner) = (folder, me.shelfKey, me.id)
    }

    /// Newest first. What cannot be read any more is deleted.
    public func load() async -> [Clip] {
        await withCheckedContinuation { go in queue.async { go.resume(returning: self.read()) } }
    }
    private func read() -> [Clip] {
        var clips: [Clip] = []
        let all = try? FileManager.default.contentsOfDirectory(
            at: folder, includingPropertiesForKeys: nil)
        for file in all ?? [] {
            autoreleasepool {
                if let id = Data(hex: file.lastPathComponent),
                    let sealed = try? Data(contentsOf: file),
                    let box = try? AES.GCM.SealedBox(combined: sealed),
                    let plain = try? AES.GCM.open(box, using: key, authenticating: id),
                    let clip = try? Clip(id: id, saved: plain)
                {
                    kept.insert(id)
                    clips.append(clip)
                } else {
                    try? FileManager.default.removeItem(at: file)
                }
            }
        }
        return clips.sorted { $0.date > $1.date }
    }

    /// Makes the disk the same as this. `me` is somebody new after another device removed us.
    public func keep(_ clips: [Clip], _ me: Identity) {
        queue.async { [self] in
            if owner != me.id { (key, owner, kept) = (me.shelfKey, me.id, []) }
            let ids = Set(clips.map(\.id))
            for id in kept where !ids.contains(id) {
                try? FileManager.default.removeItem(at: file(id))
            }
            kept.formIntersection(ids)
            for clip in clips where !kept.contains(clip.id) {
                autoreleasepool {
                    if (try? write(clip)) != nil { kept.insert(clip.id) }  // a full disk: next time
                }
            }
        }
    }
    private func file(_ id: Data) -> URL { folder.appending(path: id.hex) }
    private func write(_ clip: Clip) throws {
        if !FileManager.default.fileExists(atPath: folder.path) {
            try FileManager.default.createDirectory(
                at: folder, withIntermediateDirectories: true,
                attributes: [.posixPermissions: 0o700])
            var values = URLResourceValues()
            values.isExcludedFromBackup = true  // deleted has to be deleted everywhere
            var folder = folder
            try? folder.setResourceValues(values)
        }
        let box = try AES.GCM.seal(clip.saved, using: key, authenticating: clip.id)
        try box.combined!.write(to: file(clip.id), options: .atomic)
    }

    /// Quitting: what was copied last has to be there too.
    public func finish() { queue.sync {} }
}

extension Identity {
    fileprivate var shelfKey: SymmetricKey {
        let secret = (try? key.rawRepresentation) ?? Data()
        return SymmetricKey(data: hkdf(secret, salt: id, info: "shlorp2 history"))
    }
}

extension Clip {
    /// When, from whom, type, bytes.
    fileprivate var saved: Data {
        let from = Data((from ?? "").utf8.prefix(255))
        return UInt64(date.timeIntervalSince1970 * 1000).bytes + [UInt8(from.count)] + from
            + body.bytes
    }
    fileprivate init(id: Data, saved: Data) throws {
        var r = Reader(saved)
        let date = try r.take(8).reduce(UInt64(0)) { $0 << 8 | UInt64($1) }
        let from = String(decoding: try r.take(Int(try r.take(1).first!)), as: UTF8.self)
        self.init(
            id: id, try Body(bytes: r.rest), from: from.isEmpty ? nil : from,
            date: Date(timeIntervalSince1970: Double(date) / 1000))
    }
}
