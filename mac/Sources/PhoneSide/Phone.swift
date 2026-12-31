import Core
import CryptoKit
import Foundation
import Network

/// The calling side, written a second time and by hand, so the tests can also misbehave.
@MainActor public final class Phone {
    public let id = randomBytes(16)
    let identity = P256.KeyAgreement.PrivateKey()
    /// The computer's id and identity key.
    public var them: (id: Data, key: Data)?
    public private(set) var computer = "", got: [(Data, UInt8, Data)] = [], acked: [Data] = [],
        roster = Data()
    public var answers = true
    public private(set) var pings = 0, smallTalk = 0
    public var pipe: Wire?
    private var channel: Channel?
    let name: String
    public init(_ name: String) { self.name = name }

    private func open(_ to: NWEndpoint) -> Wire {
        let p = Wire(NWConnection(to: to, using: Wire.calling))
        pipe = p
        return p
    }
    public func post(_ kind: Kind, _ body: Data = Data()) throws {
        pipe?.write(try channel!.seal(kind, body))
    }
    public func next() async throws -> (Kind, Data) { try channel!.open(try await pipe!.read()) }
    private func greet() async throws -> Data {
        try post(.hello, Data([3, 0, 0]) + identity.publicKey.x963Representation + Data(name.utf8))
        let (kind, hello) = try await next()
        guard kind == .hello else { throw WireError.badMessage }
        computer = String(decoding: hello.dropFirst(68), as: UTF8.self)
        return Data(hello[3..<68])
    }

    /// Returns the code; `finish` waits for the computer and says yes itself.
    public func pair(_ to: NWEndpoint) async throws -> (
        code: String, finish: @MainActor () async throws -> Void
    ) {
        let p = open(to)
        let key = P256.KeyAgreement.PrivateKey()
        let mine = key.publicKey.x963Representation + randomBytes(16)
        p.write(Data([0x11]) + id)
        let commit = try await p.read()
        guard commit.count == 32 else { throw WireError.refused }
        p.write(mine)
        let theirs = try await p.read()
        guard sha256(Data(theirs.dropFirst(16))) == commit else { throw WireError.badMessage }
        let shared = try ecdh(key, Data(theirs[16..<81]))
        let t = sha256(id + commit + mine + theirs)
        channel = Channel(
            shared: shared, pairSecret: hkdf(shared, salt: t, info: "shlorp2 pair"), transcript: t,
            called: false)
        let theirKey = try await greet()
        return (
            pairingCode(shared, transcript: t),
            { [self] in
                try post(.confirm)
                while try await next().0 != .confirm {}
                try post(.roster)
                while true {
                    let (k, body) = try await next()
                    if k == .roster {
                        roster = body
                        break
                    }
                }
                them = (Data(theirs.prefix(16)), theirKey)
                try await Task.sleep(for: .milliseconds(100))
                p.close()
            }
        )
    }

    public func connect(_ to: NWEndpoint) async throws { try await connect(over: open(to)) }
    package func connect(over p: Wire) async throws {
        guard let them else { throw WireError.refused }
        pipe = p
        let key = P256.KeyAgreement.PrivateKey()
        let pub = key.publicKey.x963Representation
        p.write(Data([0x12]) + id + pub)
        let theirs = try await p.read()
        guard theirs.count == 65 else { throw WireError.refused }
        let secret = hkdf(try ecdh(identity, them.key), salt: id + them.id, info: "shlorp2 pair")
        channel = Channel(
            shared: try ecdh(key, theirs), pairSecret: secret,
            transcript: sha256(id + pub + them.id + theirs), called: false)
        _ = try await greet()
        p.limit = maxFrame
    }

    public private(set) var listening = false
    public func listen() async {
        listening = true
        defer { listening = false }
        while let (kind, body) = try? await next() {
            switch kind {
            case .clip:
                got.append(
                    (Data(body.prefix(16)), body[body.startIndex + 20], Data(body.dropFirst(21))))
                if answers { try? post(.ack, Data(body.prefix(16))) }
            case .ack: acked.append(body)
            case .ping:
                if body.isEmpty { pings += 1 }
                if body.first == 5 { smallTalk += 1 }
                if answers { try? post(.pong) }
            case .roster: roster = body
            default: break
            }
        }
    }
    public func send(_ type: UInt8, _ data: Data, id: Data = randomBytes(16)) throws {
        try post(.clip, id + Data(count: 4) + [type] + data)
    }
    /// A photo over a bad network. Whatever we say meanwhile waits behind it.
    public func sendSlowly(_ photo: Data, over time: Duration) async throws {
        let all = frame(
            try channel!.seal(.clip, randomBytes(16) + Data(count: 4) + [2] + photo))
        let parts = 40
        for i in 0..<parts {
            pipe?.push(Data(all[all.count * i / parts..<all.count * (i + 1) / parts]))
            try await Task.sleep(for: time / parts)
        }
    }
}
