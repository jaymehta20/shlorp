import CryptoKit
import Foundation

public enum DeviceKind: UInt8, Codable, Sendable {
    case mac = 1
    case windows, phone
    public var isPhone: Bool { self == .phone }
}

/// Who we are. Made once; made again when another device removes us.
public struct Identity: Codable, Sendable {
    public let id: Data
    private let secret: Data
    public init() {
        (id, secret) = (randomBytes(16), P256.KeyAgreement.PrivateKey().rawRepresentation)
    }
    var key: P256.KeyAgreement.PrivateKey { get throws { try .init(rawRepresentation: secret) } }
    var publicKey: Data { (try? key.publicKey.x963Representation) ?? Data() }
}

/// Another device of yours.
public struct Device: Codable, Identifiable, Equatable, Sendable {
    public let id: Data
    let key: Data
    public let kind: DeviceKind
    public internal(set) var name: String
    var host: String, port: UInt16
    /// Our copies do not go there by themselves. Only this device knows.
    public internal(set) var muted = false
}

/// Everything that has to survive a restart.
public struct Circle: Codable, Sendable {
    public var me = Identity()
    public internal(set) var devices: [Device] = []
    var removed: Set<Data> = []
    /// Nobody removes that many. A device that says so must not make the roster too big to send.
    static let maxRemoved = 1000
    var port: UInt16 = 0
    public init() {}

    /// kind, port, identity key, name
    func hello(_ kind: DeviceKind, _ name: String) -> Data {
        [kind.rawValue] + port.bytes + me.publicKey + Data(name.utf8.prefix(120))
    }

    var roster: Data {
        var out = Data()
        for d in devices {
            let host = Data(d.host.utf8.prefix(255))
            let name = Data(d.name.utf8.prefix(255))
            out += [1] + d.id
            out += [d.kind.rawValue] + d.key + d.port.bytes
            out += [UInt8(host.count)] + host
            out += [UInt8(name.count)] + name
        }
        for id in removed { out += [0] + id }
        return out
    }

    /// What another device knows. Returns the new ones, the removed ones, and if we were removed
    /// ourselves.
    mutating func merge(_ roster: Data) throws -> (new: [Device], gone: [Data], me: Bool) {
        guard roster.count <= maxRoster else { throw WireError.badMessage }
        var r = Reader(roster)
        var new: [Device] = []
        var gone: [Data] = []
        var out = false
        while !r.done {
            if try r.take(1).first == 0 {
                let id = try r.take(16)
                if id == me.id {
                    out = true
                    continue
                }
                let known = devices.contains { $0.id == id }
                if known || removed.count < Self.maxRemoved { removed.insert(id) }
                if known {
                    gone.append(id)
                    devices.removeAll { $0.id == id }
                }
                new.removeAll { $0.id == id }
            } else {
                let id = try r.take(16)
                let kind = DeviceKind(rawValue: try r.take(1).first!)
                let key = try r.take(65)
                let port = UInt16(try r.take(2))
                let host = String(decoding: try r.take(Int(r.take(1).first!)), as: UTF8.self)
                let name = String(decoding: try r.take(Int(r.take(1).first!)), as: UTF8.self)
                guard let kind, id != me.id, !removed.contains(id),
                    !devices.contains(where: { $0.id == id }), devices.count < 32,
                    removed.count < Self.maxRemoved
                else { continue }
                let d = Device(
                    id: id, key: key, kind: kind, name: name.tidy, host: host, port: port)
                devices.append(d)
                new.append(d)
            }
        }
        return (new, gone, out)
    }
}

struct Reader {
    private var data: Data
    init(_ data: Data) { self.data = data }
    var done: Bool { data.isEmpty }
    var rest: Data { Data(data) }
    mutating func take(_ n: Int) throws -> Data {
        guard data.count >= n else { throw WireError.badMessage }
        defer { data = data.dropFirst(n) }
        return Data(data.prefix(n))
    }
    mutating func number(_ n: Int) throws -> UInt64 {
        try take(n).reduce(0) { $0 << 8 | UInt64($1) }
    }
}

struct Hello {
    let kind: DeviceKind, port: UInt16, key: Data, name: String
    init(_ data: Data) throws {
        var r = Reader(data)
        guard let k = DeviceKind(rawValue: try r.take(1).first!) else { throw WireError.badMessage }
        (kind, port, key) = (k, UInt16(try r.take(2)), try r.take(65))
        name = String(decoding: r.rest, as: UTF8.self).tidy
    }
}

extension FixedWidthInteger {
    var bytes: Data { withUnsafeBytes(of: bigEndian) { Data($0) } }
}
extension UInt16 {
    init(_ two: Data) { self = two.reduce(0) { $0 << 8 | UInt16($1) } }
}
extension String {
    /// A device name, by the same rule in every app. It goes into notifications and logs: nothing
    /// that breaks a line or turns the writing around.
    var tidy: String {
        var all = unicodeScalars[...]
        while all.last == "\u{FFFD}" { all.removeLast() }  // cut in the middle of a letter
        all.removeAll {
            switch $0.value {
            case 0...0x1F, 0x7F...0x9F, 0x2028...0x202E, 0x2066...0x2069, 0x200E, 0x200F, 0x061C:
                true
            default: false
            }
        }
        var s = "".unicodeScalars
        var bytes = 0
        for c in String(all).trimmingCharacters(in: .whitespaces).unicodeScalars.prefix(40) {
            bytes += c.utf8.count
            if bytes > 120 { break }
            s.append(c)
        }
        return s.isEmpty ? "Device" : String(s)
    }
}
extension Data {
    public var hex: String { map { String(format: "%02x", $0) }.joined() }
    init?(hex: String) {
        guard hex.count % 2 == 0 else { return nil }
        self.init()
        var i = hex.startIndex
        while i < hex.endIndex {
            let j = hex.index(i, offsetBy: 2)
            guard let b = UInt8(hex[i..<j], radix: 16) else { return nil }
            append(b)
            i = j
        }
    }
}
